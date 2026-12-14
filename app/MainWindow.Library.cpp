#include "pch.h"
#include "MainWindow.xaml.h"
#include <ctime>
#include <shlobj.h>
#ifdef ALBUM_DESKTOP_TESTS
#include "../tests/DesktopEnvironment.h"
#endif
#pragma comment(lib,"shell32.lib")

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using namespace Windows::Storage::Streams;

namespace winrt::HandsFreeAlbum::implementation
{
    namespace
    {
        constexpr int tileMargin=4;
        constexpr int titleSpacing=3;

        hstring errorText()
        {
            try { throw; }
            catch (hresult_error const& e) { return e.message(); }
            catch (std::exception const& e) { return to_hstring(e.what()); }
            catch (...) { return L"無法完成相冊操作。"; }
        }
        hstring updateTime(album::Id seconds)
        {
            if (!seconds) return {};
            auto t = static_cast<std::time_t>(seconds);
            std::tm local{};
            if (localtime_s(&local,&t)) return {};
            wchar_t text[32]{};
            std::wcsftime(text,32,L"%Y-%m-%d %H:%M",&local);
            return hstring(text);
        }
    }

    void MainWindow::SetupLibrary()
    {
        Shell().Loaded([this](auto&&,auto&&){ if (!m_catalog) InitializeLibrary(); });
        LibraryButton().Click([this](auto&&,auto&&){ ShowLibrary(true); });
        ViewerButton().Click([this](auto&&,auto&&){ if (!m_albumBusy) { ShowLibrary(false); PrepareNextPhoto(); } });
        AddButton().Click([this](auto&&,auto&&){ EditRoots(true); });
        RemoveButton().Click([this](auto&&,auto&&){ EditRoots(false); });
        RefreshButton().Click([this](auto&&,auto&&){ if (m_root) Scan(*m_root); });
        Breadcrumb().ItemsSource(m_breadcrumbs);
        auto jump=[this](int32_t index){
            if (!m_inLibrary || !m_root || index<0 || static_cast<size_t>(index)>=m_ancestors.size()) return;
            if (index==0) { Navigate(std::nullopt); return; }
            Navigate(m_root,m_ancestors[index-1]);
        };
        Breadcrumb().ItemClicked([jump](auto&&,BreadcrumbBarItemClickedEventArgs const& args){ jump(args.Index()); });
        AncestorList().ItemClick([jump](auto&&,ItemClickEventArgs const& args){
            jump(unbox_value<int32_t>(args.ClickedItem().as<TextBlock>().Tag()));
        });
        LocationFlyout().Opening([this](auto&&,auto&&){ LoadLocations(); });
        LocationFlyout().Closed([this](auto&&,auto&&){
            m_childStop.request_stop();
            ChildList().ItemsSource(nullptr);
            m_children.clear();
        });
        ChildList().ItemClick([this](auto&&,ItemClickEventArgs const& args){
            uint32_t index{};
            if (!ChildList().Items().IndexOf(args.ClickedItem(),index)) return;
            if (!m_root && index<m_settings.roots.size()) Navigate(m_settings.roots[index]);
            else if (m_root && index<m_children.size()) Navigate(m_root,m_children[index]);
        });
        NextPage().Click([this](auto&&,auto&&){ TurnLibraryPage(1); });
        PrevPage().Click([this](auto&&,auto&&){ TurnLibraryPage(-1); });
        Tiles().LayoutUpdated([this](auto&&,auto&&){ ScheduleThumbnails(); });
        Tiles().Loaded([this](auto&&,auto&&){ SizeTiles(); QueueGridResize(); });
        Tiles().SizeChanged([this](auto&&,auto&&){ QueueGridResize(); });
        TileLineMeasure().SizeChanged([this](auto&&,auto&&){ SizeTiles(); QueueGridResize(); });
        Tiles().ItemClick([this](auto&&,ItemClickEventArgs const& args){
            if (m_albumBusy) return;
            auto item = args.ClickedItem().as<FrameworkElement>();
            auto index = unbox_value<uint32_t>(item.Tag());
            if (!m_root)
            {
                if (index<m_settings.roots.size()) Navigate(m_settings.roots[index]);
            }
            else if (index<m_page.entries.size())
            {
                auto const& entry=m_page.entries[index];
                auto path=entry.relative;
                if (entry.kind==album::Kind::Image)
                {
                    // Keep the selected image visible even if the viewer is resized.
                    if (m_page.imageStart) m_pages.back()->rank=entry.rank-1;
                    auto absolute=m_root->path/path;
                    ShowLibrary(false);
                    OpenPhoto(absolute,m_root->id);
                }
                else Navigate(m_root,path);
            }
        });
    }

    fire_and_forget MainWindow::InitializeLibrary()
    {
        auto life=get_strong();
        apartment_context ui;
        album::Settings settings;
        std::vector<album::Root> pending;
        hstring error;
        hstring upgradeWarning;
        try
        {
#ifdef ALBUM_DESKTOP_TESTS
            std::filesystem::path directory(testVariable(L"HFA_UI_DATA"));
#else
            PWSTR local{};
            check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DEFAULT,nullptr,&local));
            std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
            auto directory=std::filesystem::path(path.get())/L"HandsFreeAlbum";
#endif
            m_catalog=std::make_shared<album::Catalog>(directory);
            co_await resume_background();
            try { settings=m_catalog->initialize(); }
            catch (...)
            {
                upgradeWarning=errorText();
                settings=m_catalog->initialize(1);
                settings.sort=album::Sort::NameDesc;
            }
            if (upgradeWarning.empty())
                for (auto const& root:settings.roots) if (m_catalog->needsFormatScan(root.id)) pending.push_back(root);
        }
        catch (...) { error=errorText(); }
        co_await ui;
        if (m_closed) co_return;
        if (!error.empty()) { ShowError(L"無法載入相冊庫",error); co_return; }
        // A directly opened photo may already have a list in the startup sort order.
        bool reorder=!m_path.empty() && m_settings.sort!=settings.sort;
        m_settings=std::move(settings);
        ApplyTheme(m_settings.theme);
        ApplyLanguage();
        SortBox().SelectedIndex(static_cast<int>(m_settings.sort));
        m_catalogReady=true;
        if (reorder)
        {
            ResetPhotoNavigation();
            PrepareNextPhoto();
        }
        m_legacyIndex=!upgradeWarning.empty();
        SortBox().IsEnabled(upgradeWarning.empty());
        UpdatePlayControls();
        if (!m_settings.roots.empty() && m_path.empty() && !m_loading && !m_selecting) ShowLibrary(true);
        for (auto& root:pending) Scan(root,true);
        if (!upgradeWarning.empty()) ShowError(L"索引升級未完成，可用名稱降序瀏覽。重開後會重試。",upgradeWarning);
#ifdef ALBUM_DESKTOP_TESTS
        RunDesktopTests();
#endif
    }

    void MainWindow::ShowLibrary(bool visible)
    {
        if (visible && (m_player.active() || m_preparing)) return;
        EndPhotoGesture();
        ++m_navigation;
        m_libraryWheelDelta=0;
        m_pageStop.request_stop(); m_thumbStop.request_stop();
        m_inLibrary=visible;
        if (visible)
        {
            m_openFromAlbum=false;
            ResetPhotoNavigation();
            m_view.begin(); m_openStop.request_stop(); m_detailStop.request_stop(); ++m_qualityTicket;
            m_detailTimer.Stop(); m_loading=false;
        }
        ErrorBar().IsOpen(false);
        ViewerTools().Visibility(visible?Visibility::Collapsed:Visibility::Visible);
        Viewport().Visibility(visible?Visibility::Collapsed:Visibility::Visible);
        LibraryPanel().Visibility(visible?Visibility::Visible:Visibility::Collapsed);
        PathBar().Visibility(LibraryPanel().Visibility());
        if (visible) Browse();
        else { m_historyForward.reset(); Shell().UpdateLayout(); LayoutPhoto(false); }
    }

    MainWindow::AlbumLocation MainWindow::CurrentLocation() const
    {
        auto imagePage=!m_pages.empty() && m_pages.back() && m_pages.back()->kind==album::Kind::Image;
        return {m_root ? m_root->id : std::string{},m_folder,m_settings.sort,m_pages,
                imagePage ? m_imageCapacity : m_coverCapacity};
    }

    void MainWindow::RestoreLocation(AlbumLocation origin)
    {
        auto root=std::find_if(m_settings.roots.begin(),m_settings.roots.end(),
            [&](auto const& item){return item.id==origin.rootId;});
        m_pages.clear();
        if (root==m_settings.roots.end())
        {
            m_root.reset();
            m_folder.clear();
            if (!origin.rootId.empty()) return;
        }
        else
        {
            m_root=*root;
            m_folder=std::move(origin.folder);
        }
        if (origin.sort!=m_settings.sort || origin.pages.empty()) return;
        auto const& cursor=origin.pages.back();
        if (origin.pageSize && cursor && !cursor->imageBookmark &&
            origin.pageSize!=GridCapacity(cursor->kind==album::Kind::Image)) return;
        m_pages=std::move(origin.pages);
    }

    void MainWindow::Navigate(std::optional<album::Root> root,std::filesystem::path folder)
    {
        AlbumLocation destination{root ? root->id : std::string{},folder.make_preferred(),m_settings.sort,{}};
        m_historyForward.reset();
        m_history.visit(CurrentLocation(),destination);
        m_root=std::move(root);
        m_folder=std::move(destination.folder);
        m_pages.clear();
        ShowLocation();
    }

    bool MainWindow::MoveLibraryHistory(bool forward)
    {
        if (!m_inLibrary || m_inSettings || m_closed || m_selecting || m_changingRoots || m_savingSort || m_albumBusy ||
            SortBox().IsDropDownOpen() || LocationFlyout().IsOpen()) return false;
        auto destination=m_history.move(forward,CurrentLocation());
        if (destination)
        {
            m_historyForward=forward;
            RestoreLocation(std::move(*destination));
            ShowLocation();
        }
        return true;
    }

    void MainWindow::ShowLocation()
    {
        LocationFlyout().Hide();
        m_childStop.request_stop();
        ErrorBar().IsOpen(false);
        m_libraryWheelDelta=0;
        Browse();
    }

    void MainWindow::UpdateBreadcrumb()
    {
        m_ancestors.clear();
        uint32_t index=0;
        auto segment=[&](hstring const& name) {
            if (index==m_breadcrumbs.Size()) m_breadcrumbs.Append(box_value(name));
            else if (unbox_value<hstring>(m_breadcrumbs.GetAt(index))!=name) m_breadcrumbs.SetAt(index,box_value(name));
            ++index;
        };
        segment(Local(L"相冊庫"));
        if (m_root)
        {
            segment(hstring(m_root->name));
            std::filesystem::path path;
            m_ancestors.push_back(path);
            for (auto const& part:m_folder)
            {
                path/=part;
                m_ancestors.push_back(path);
                segment(hstring(part.native()));
            }
        }
        while (m_breadcrumbs.Size()>index) m_breadcrumbs.RemoveAtEnd();
    }

    fire_and_forget MainWindow::LoadLocations()
    {
        auto life=get_strong();
        m_childStop.request_stop();
        m_childStop=std::stop_source{};
        auto stop=m_childStop.get_token();
        auto root=m_root;
        auto folder=m_folder;
        auto sort=m_settings.sort;
        auto parents=AncestorList().Items();
        parents.Clear();
        AncestorSection().Visibility(root ? Visibility::Visible : Visibility::Collapsed);
        for (int32_t i=static_cast<int32_t>(m_ancestors.size())-1;i>=0;--i)
        {
            hstring label=Local(L"相冊庫");
            if (i>0)
            {
                std::filesystem::path parent(root->name);
                if (i>1) parent/=m_ancestors[i-1];
                label=hstring(parent.native());
            }
            TextBlock item;
            item.Text(label); item.TextTrimming(TextTrimming::CharacterEllipsis);
            item.Tag(box_value(i));
            ToolTipService::SetToolTip(item,box_value(label));
            parents.Append(item);
        }
        if (parents.Size()) AncestorList().ScrollIntoView(parents.GetAt(0),ScrollIntoViewAlignment::Leading);
        bool hasChildren=!root || (!m_page.album && !m_page.entries.empty());
        ChildSection().Visibility(hasChildren ? Visibility::Visible : Visibility::Collapsed);
        if (!hasChildren) co_return;
        ChildHeading().Text(Local(root ? L"子資料夾與相冊" : L"相冊庫資料夾"));
        ChildStatus().Text(Local(L"正在讀取資料夾…"));
        std::vector<Windows::Foundation::IInspectable> names;
        if (root)
        {
            std::vector<std::filesystem::path> children;
            hstring error;
            apartment_context ui;
            co_await resume_background();
            try { children=m_catalog->children(root->id,folder,sort,stop); }
            catch (...) { error=errorText(); }
            co_await ui;
            if (m_closed || stop.stop_requested()) co_return;
            if (!error.empty()) { ChildStatus().Text(Local(error)); co_return; }
            m_children=std::move(children);
            for (auto const& path:m_children) names.push_back(box_value(hstring(path.filename().native())));
        }
        else
            for (auto const& entry:m_settings.roots) names.push_back(box_value(hstring(entry.path.native())));
        ChildStatus().Text(names.empty() ? Local(L"此處沒有子資料夾") : hstring{});
        ChildList().ItemsSource(single_threaded_vector<Windows::Foundation::IInspectable>(std::move(names)));
        if (ChildList().Items().Size()) ChildList().ScrollIntoView(ChildList().Items().GetAt(0),ScrollIntoViewAlignment::Leading);
    }

    double MainWindow::TileRowHeight(int width)
    {
        return album::CoverLayout::heightFor(width)+2*tileMargin+titleSpacing+std::ceil(TileLineMeasure().ActualHeight());
    }

    int MainWindow::GridCapacity(bool photos)
    {
        if (!photos && !m_settings.covers.automatic) return m_settings.covers.perPage;
        auto width=Tiles().ActualWidth(),height=Tiles().ActualHeight();
        if (width<=0 || height<=0 || TileLineMeasure().ActualHeight()<=0)
            return photos ? m_imageCapacity : m_coverCapacity;
        int tileWidth=photos ? album::CoverLayout::defaultWidth : m_settings.covers.width;
        auto columns=std::max(1,static_cast<int>(width/(tileWidth+2*tileMargin)));
        auto rows=std::max(1,static_cast<int>(height/TileRowHeight(tileWidth)));
        return columns*rows;
    }

    void MainWindow::QueueGridResize()
    {
        if (m_resizeQueued || m_closed || !m_inLibrary || m_inSettings) return;
        m_resizeQueued=DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low,[weak=get_weak()]{
            if (auto self=weak.get())
            {
                self->m_resizeQueued=false;
                if (self->m_closed || !self->m_inLibrary || self->m_inSettings || !self->Tiles().IsEnabled())
                    return;
                int capacity=self->GridCapacity(self->m_page.album);
                auto& current=self->m_page.album ? self->m_imageCapacity : self->m_coverCapacity;
                if (capacity==current) return;
                // Let the grid reflow existing items when the entire folder still fits.
                if (!self->PrevPage().IsEnabled() && !self->m_page.next && self->Tiles().Items().Size()<=static_cast<uint32_t>(capacity))
                    current=capacity;
                else self->Browse();
            }
        });
    }

    fire_and_forget MainWindow::Browse()
    {
        auto life=get_strong();
        auto revision=++m_navigation;
        m_pageStop.request_stop(); m_thumbStop.request_stop();
        m_pageStop=std::stop_source{};
        auto stop=m_pageStop.get_token();
        if (!m_inLibrary || m_closed) co_return;
        if (m_pages.empty()) m_pages.emplace_back();
        auto root=m_root; auto folder=m_folder;
        auto sort=m_settings.sort;
        auto coversPerPage=GridCapacity(false),imagesPerPage=GridCapacity(true);
        auto cursor=m_pages.back();
        if (cursor && cursor->files)
        {
            // Align a copy. Repeated resizes must not move the saved image towards the start.
            cursor->rank-=cursor->rank%imagesPerPage;
        }
        else if (cursor && !cursor->imageBookmark &&
                 (cursor->kind==album::Kind::Image ? imagesPerPage!=m_imageCapacity : coversPerPage!=m_coverCapacity))
        {
            // Indexed folders and legacy albums use keysets tied to their original capacity.
            m_pages.assign(1,std::nullopt);
            cursor.reset();
        }
        m_coverCapacity=coversPerPage;
        m_imageCapacity=imagesPerPage;
        Breadcrumb().IsEnabled(false);
        Tiles().IsEnabled(false);
        LocationButton().IsEnabled(false);
        AddButton().IsEnabled(!m_changingRoots && !m_legacyIndex);
        RemoveButton().IsEnabled(root.has_value() && !m_changingRoots);
        RefreshButton().IsEnabled(root.has_value() && !m_legacyIndex && !m_scans.contains(root->id));
        PrevPage().IsEnabled(false); NextPage().IsEnabled(false);
        album::Page page;
        hstring error;
        if (root)
        {
            apartment_context ui;
            co_await resume_background();
            try { page=m_catalog->page(root->id,folder,cursor,coversPerPage,imagesPerPage,sort,stop); }
            catch (...) { error=errorText(); }
            co_await ui;
            if (revision!=m_navigation || m_closed) co_return;
        }
        if (error.empty() && page.generation && !page.found && !folder.empty())
        {
            m_history.forget(CurrentLocation());
            auto next=m_historyForward ? m_history.skipMissing(*m_historyForward) : std::nullopt;
            if (next) RestoreLocation(std::move(*next));
            else
            {
                m_historyForward.reset();
                m_folder=folder.parent_path();
                m_pages.clear();
            }
            ShowLocation();
            co_return;
        }
        m_historyForward.reset();
        if (page.restarted || (page.imageStart && (!cursor || cursor->imageBookmark)))
        {
            m_pages.assign(1,page.imageStart);
            if (!page.restarted && cursor && cursor->imageBookmark)
                m_pages.back()->rank=cursor->rank;
        }
        m_page=std::move(page);
        UpdateBreadcrumb();
        Breadcrumb().IsEnabled(true);
        DrawPage();
        if (!error.empty())
        {
            LibraryEmpty().Text(Local(L"無法載入此資料夾"));
            ShowError(L"無法讀取相冊",error);
        }
        if (std::abs(m_libraryWheelDelta)>=WHEEL_DELTA)
            DispatcherQueue().TryEnqueue([weak=get_weak()] { if (auto self=weak.get()) self->TurnWheelPage(); });
    }

    void MainWindow::DrawPage()
    {
        auto items=Tiles().Items();
        items.Clear();
        m_thumbnails.assign(m_page.entries.size(),{});
        hstring status,empty;
        if (!m_root)
        {
            auto first=m_pages.back() ? static_cast<size_t>(m_pages.back()->rank) : 0;
            auto end=std::min(first+m_coverCapacity,m_settings.roots.size());
            for (size_t i=first;i<end;++i) AddTile(i,hstring(m_settings.roots[i].name),album::Kind::Group);
            if (end<m_settings.roots.size()) m_page.next=album::Cursor{0,static_cast<album::Id>(end),0,{}};
            if (m_settings.roots.empty()) empty=L"加入資料夾以建立相冊庫";
        }
        else
        {
            for(size_t i=0;i<m_page.entries.size();++i)
            {
                auto const& r=m_page.entries[i]; AddTile(i,hstring(r.name),r.kind);
            }
            if (m_page.entries.empty()) empty=m_scans.contains(m_root->id) ? L"正在建立索引…" : L"尚無圖片";
            auto date=updateTime(m_page.lastSuccess);
            if (!date.empty()) status=Local(L"上次更新 ")+date;
            if (m_page.found && !m_legacyIndex)
            {
                auto unit=Local(m_page.album ? L" 個圖片檔　" : L" 本相冊　");
                if (m_settings.language==album::Language::English && m_page.total==1) unit=m_page.album ? L" image  " : L" album  ";
                status=Local(L"共 ")+to_hstring(m_page.total)+unit+status;
            }
            if (m_scans.contains(m_root->id)) status=Local(L"正在建立索引…")+L"  "+status;
            else if (m_scanErrors.contains(m_root->id)) status=Local(L"更新失敗，可重新整理。")+L" "+status;
        }
        SizeTiles();
        LibraryEmpty().Text(Local(empty)); LibraryStatus().Text(status);
        Tiles().IsEnabled(true);
        PrevPage().IsEnabled(m_page.imageStart ? m_page.imageStart->rank>0 : m_pages.size()>1);
        NextPage().IsEnabled(m_page.next.has_value());
        LocationButton().IsEnabled(m_root.has_value() || !m_settings.roots.empty());
        ScheduleThumbnails();
        QueueGridResize();
    }

    void MainWindow::AddTile(std::size_t index,hstring const& name,album::Kind kind)
    {
        StackPanel tile;
        tile.Spacing(titleSpacing); tile.Margin({tileMargin,tileMargin,tileMargin,tileMargin});
        tile.Tag(box_value(static_cast<uint32_t>(index)));
        Automation::AutomationProperties::SetName(tile,name);
        Grid canvas;
        canvas.Background(SolidColorBrush(Windows::UI::Color{18,120,120,120}));
        if (kind==album::Kind::Group)
        {
            FontIcon icon; icon.Glyph(L"\uE8B7"); icon.FontSize(34); canvas.Children().Append(icon);
        }
        else
        {
            Image image; image.Stretch(Stretch::Uniform);
            m_thumbnails[index].image=image;
            canvas.Children().Append(image);
        }
        tile.Children().Append(canvas);
        TextBlock title; title.Text(name); title.TextTrimming(TextTrimming::CharacterEllipsis); tile.Children().Append(title);
        ToolTipService::SetToolTip(tile,box_value(!m_root ? hstring(m_settings.roots[index].path.native()) : name));
        if (kind==album::Kind::Album && m_root) AttachAlbumMenu(tile,index);
        Tiles().Items().Append(tile);
    }

    void MainWindow::SizeTiles()
    {
        auto width=m_page.album ? album::CoverLayout::defaultWidth : m_settings.covers.width;
        auto height=TileRowHeight(width)-2*tileMargin;
        for (auto const& item:Tiles().Items())
        {
            auto tile=item.as<StackPanel>();
            tile.Width(width);
            tile.Height(height);
            tile.Children().GetAt(0).as<Grid>().Height(album::CoverLayout::heightFor(width));
        }
    }

    void MainWindow::ScheduleThumbnails()
    {
        if (m_closed || m_inSettings || !m_inLibrary || !m_root || m_thumbnails.empty() || !Tiles().IsEnabled()) return;
        auto panel=Tiles().ItemsPanelRoot().try_as<ItemsWrapGrid>();
        if (!panel) return;
        int first=panel.FirstVisibleIndex(), last=panel.LastVisibleIndex();
        if (first<0 || last<first || last>=static_cast<int>(m_thumbnails.size())) return;
        constexpr int neighbours=4;
        int begin=std::max(0,first-neighbours);
        int end=std::min(static_cast<int>(m_thumbnails.size())-1,last+neighbours);
        if (m_loadingThumb)
        {
            if (!m_thumbStop.stop_requested() && *m_loadingThumb>=begin && *m_loadingThumb<=end) return;
            m_thumbStop.request_stop();
            m_loadingThumb.reset();
        }
        // A cancelled filesystem read or cache write can take time to return.
        // Allow one replacement to serve the viewport while bounding outstanding work.
        if (m_thumbnailJobs>=2) return;
        std::optional<int> nearest;
        for (int i=begin;i<=end;++i)
        {
            auto const& tile=m_thumbnails[i];
            if (!tile.image || tile.finished) continue;
            if (!nearest || std::abs(2*i-first-last)<std::abs(2*(*nearest)-first-last)) nearest=i;
        }
        if (nearest)
        {
#ifdef ALBUM_DESKTOP_TESTS
            m_thumbnailStarts.push_back({m_navigation,*nearest,first,last});
#endif
            m_loadingThumb=nearest;
            m_thumbStop=std::stop_source{};
            ++m_thumbnailJobs;
            LoadThumb(*nearest,m_navigation,m_thumbStop.get_token());
        }
    }

    fire_and_forget MainWindow::LoadThumb(int index,std::uint64_t revision,std::stop_token stop)
    {
        auto life=get_strong();
        auto const& entry=m_page.entries[index];
        auto bytes=entry.cover;
        auto id=entry.imageId; auto root=*m_root; auto gen=m_page.generation;
        auto relative=entry.relative; auto kind=entry.kind; auto sort=m_settings.sort;
        auto image=m_thumbnails[index].image;
        album::DecodedPhoto decoded;
        apartment_context ui;
        if (bytes.empty())
        {
            co_await resume_background();
            try
            {
                if (kind==album::Kind::Album) bytes=m_catalog->loadCover(root,gen,relative,sort,stop);
                else if (id) bytes=m_catalog->thumbnail(root.id,gen,id);
                else decoded=album::decodeThumbnail(root.path/relative,stop);
            }
            catch (...) { /* A failed tile must not prevent its neighbours from appearing. */ }
            co_await ui;
        }
        Media::ImageSource source{nullptr};
        try
        {
            if (!stop.stop_requested() && decoded.bitmap)
            {
                SoftwareBitmapSource bitmap;
                co_await bitmap.SetBitmapAsync(decoded.bitmap);
                source=bitmap;
            }
            else if (!stop.stop_requested() && !bytes.empty())
            {
                InMemoryRandomAccessStream stream;
                DataWriter writer(stream); writer.WriteBytes(bytes); co_await writer.StoreAsync(); writer.DetachStream();
                stream.Seek(0);
                BitmapImage bitmap; co_await bitmap.SetSourceAsync(stream);
                source=bitmap;
            }
            if (!m_closed && revision==m_navigation && !stop.stop_requested())
            {
                m_thumbnails[index].finished=true;
                if (source) image.Source(source);
                else ToolTipService::SetToolTip(image,box_value(Local(L"無法讀取縮圖")));
            }
        }
        catch (hresult_error const&)
        {
            if (!m_closed && revision==m_navigation && !stop.stop_requested()) m_thumbnails[index].finished=true;
        }
        if (m_thumbStop.get_token()==stop) m_loadingThumb.reset();
        --m_thumbnailJobs;
        if (!m_closed) DispatcherQueue().TryEnqueue([weak=get_weak()] { if (auto self=weak.get()) self->ScheduleThumbnails(); });
    }

    fire_and_forget MainWindow::EditRoots(bool add)
    {
        auto life=get_strong();
        if (m_changingRoots || m_albumBusy || (!add && !m_root)) co_return;
        m_changingRoots=true; AddButton().IsEnabled(false); RemoveButton().IsEnabled(false);
        UpdatePlayControls();
        apartment_context ui;
        std::optional<album::Root> selected;
        album::Settings settings;
        bool changed=false,needsScan=false;
        hstring error;
        try
        {
            if (add)
            {
                Microsoft::Windows::Storage::Pickers::FolderPicker picker(AppWindow().Id());
                auto result=co_await picker.PickSingleFolderAsync();
                if (result && !m_closed)
                {
                    std::filesystem::path path=result.Path().c_str();
                    co_await resume_background();
                    selected=m_catalog->add(path); needsScan=!m_catalog->generation(selected->id); changed=true;
                }
            }
            else
            {
                auto removed=m_root->id;
                if (m_scans.contains(removed)) m_scans.at(removed).cancel.request_stop();
                co_await resume_background();
                m_catalog->remove(removed); changed=true;
            }
            if (changed) settings=m_catalog->settings();
        }
        catch (...) { error=errorText(); }
        co_await ui;
        if (m_closed) co_return;
        m_changingRoots=false;
        UpdatePlayControls();
        if (changed && error.empty())
        {
            m_settings.roots=std::move(settings.roots);
            Navigate(selected);
            m_history.rootsChanged(m_settings.roots);
            if (selected && (needsScan || m_scans.contains(selected->id))) Scan(*selected);
        }
        else Browse();
        if (!error.empty()) ShowError(L"無法更新相冊資料夾",error);
    }

    fire_and_forget MainWindow::Scan(album::Root root,bool formatsOnly)
    {
        auto life=get_strong();
        if (auto old=m_scans.find(root.id); old!=m_scans.end())
        {
            if (old->second.path==root.path) co_return;
            old->second.cancel.request_stop();
        }
        auto job=m_scans.insert_or_assign(root.id,ScanJob{root.path,{}});
        auto stop=job.first->second.cancel.get_token();
        m_scanErrors.erase(root.id);
        if (m_inLibrary && m_root && m_root->id==root.id)
        {
            RefreshButton().IsEnabled(false); LibraryStatus().Text(Local(L"正在建立索引…"));
        }
        apartment_context ui;
        hstring error;
        co_await resume_background();
        try
        {
            if (formatsOnly) m_catalog->refreshFormats(root,stop);
            else m_catalog->rebuild(root,stop);
        }
        catch (...) { error=errorText(); }
        co_await ui;
        auto current=m_scans.find(root.id);
        if (current==m_scans.end() || current->second.cancel.get_token()!=stop) co_return;
        m_scans.erase(current);
        if (m_closed || stop.stop_requested()) co_return;
        if (!error.empty()) m_scanErrors[root.id]=error;
        if (m_inLibrary && m_root && m_root->id==root.id)
        {
            if (!error.empty()) ShowError(L"相冊更新失敗",error);
            else ErrorBar().IsOpen(false);
            Browse();
        }
    }
}
