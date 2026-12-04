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
            return L"上次更新 " + hstring(text);
        }
    }

    void MainWindow::SetupLibrary()
    {
        Shell().Loaded([this](auto&&,auto&&){ if (!m_catalog) InitializeLibrary(); });
        LibraryButton().Click([this](auto&&,auto&&){ ShowLibrary(true); });
        ViewerButton().Click([this](auto&&,auto&&){ ShowLibrary(false); });
        AddButton().Click([this](auto&&,auto&&){ EditRoots(true); });
        RemoveButton().Click([this](auto&&,auto&&){ EditRoots(false); });
        RefreshButton().Click([this](auto&&,auto&&){ if (m_root) Scan(*m_root); });
        UpButton().Click([this](auto&&,auto&&){
            if (m_folder.empty()) Navigate(std::nullopt);
            else Navigate(m_root,m_folder.parent_path());
        });
        NextPage().Click([this](auto&&,auto&&){ TurnLibraryPage(1); });
        PrevPage().Click([this](auto&&,auto&&){ TurnLibraryPage(-1); });
        Tiles().LayoutUpdated([this](auto&&,auto&&){ ScheduleThumbnails(); });
        Tiles().ItemClick([this](auto&&,ItemClickEventArgs const& args){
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
                if (entry.kind==album::Kind::Image) { auto absolute=m_root->path/path; ShowLibrary(false); OpenPhoto(absolute,m_root->id); }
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
                for (auto const& root:settings.roots) if (!m_catalog->generation(root.id)) pending.push_back(root);
        }
        catch (...) { error=errorText(); }
        co_await ui;
        if (m_closed) co_return;
        if (!error.empty()) { ShowError(L"無法載入相冊庫",error); co_return; }
        m_settings=std::move(settings);
        SortBox().SelectedIndex(static_cast<int>(m_settings.sort));
        m_catalogReady=true;
        m_legacyIndex=!upgradeWarning.empty();
        SortBox().IsEnabled(upgradeWarning.empty());
        UpdatePlayControls();
        if (!m_settings.roots.empty() && m_path.empty() && !m_loading && !m_selecting) ShowLibrary(true);
        for (auto& root:pending) Scan(root);
        if (!upgradeWarning.empty()) ShowError(L"索引升級未完成，可用名稱降序瀏覽。重開後會重試。",upgradeWarning);
#ifdef ALBUM_DESKTOP_TESTS
        RunDesktopTests();
#endif
    }

    void MainWindow::ShowLibrary(bool visible)
    {
        if (visible && (m_player.active() || m_preparing)) return;
        ++m_navigation;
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
        if (visible) Browse();
        else { Shell().UpdateLayout(); LayoutPhoto(false); }
    }

    void MainWindow::RestorePhotoPage(AlbumLocation origin)
    {
        auto root=std::find_if(m_settings.roots.begin(),m_settings.roots.end(),
            [&](auto const& item){return item.id==origin.rootId;});
        m_pages.clear();
        if (root==m_settings.roots.end())
        {
            m_root.reset();
            m_folder.clear();
            return;
        }
        m_root=*root;
        m_folder=std::move(origin.folder);
        if (origin.sort==m_settings.sort) m_pages=std::move(origin.pages);
    }

    void MainWindow::Navigate(std::optional<album::Root> root,std::filesystem::path folder)
    {
        ErrorBar().IsOpen(false);
        m_root=std::move(root);
        m_folder=std::move(folder);
        m_pages.assign(1,std::nullopt);
        Browse();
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
        auto root=m_root; auto folder=m_folder; auto cursor=m_pages.back();
        auto sort=m_settings.sort;
        std::wstring trail=L"相冊庫";
        if (root)
        {
            trail+=L"  /  "+root->name;
            for (auto const& part:folder) trail+=L"  /  "+part.native();
        }
        Breadcrumb().Text(trail);
        Tiles().IsEnabled(false);
        UpButton().IsEnabled(root.has_value());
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
            try { page=m_catalog->page(root->id,folder,cursor,12,50,sort,stop); }
            catch (...) { error=errorText(); }
            co_await ui;
            if (revision!=m_navigation || m_closed) co_return;
        }
        if (page.restarted) m_pages.assign(1,std::nullopt);
        m_page=std::move(page);
        DrawPage();
        if (!error.empty())
        {
            LibraryEmpty().Text(L"無法載入此資料夾");
            ShowError(L"無法讀取相冊",error);
        }
    }

    void MainWindow::DrawPage()
    {
        auto items=Tiles().Items();
        items.Clear();
        m_thumbnails.assign(m_page.entries.size(),{});
        hstring status,empty;
        if (!m_root)
        {
            for (size_t i=0;i<m_settings.roots.size();++i) AddTile(i,hstring(m_settings.roots[i].name),album::Kind::Group);
            if (m_settings.roots.empty()) empty=L"加入資料夾以建立相冊庫";
        }
        else
        {
            for(size_t i=0;i<m_page.entries.size();++i)
            {
                auto const& r=m_page.entries[i]; AddTile(i,hstring(r.name),r.kind);
            }
            if (m_page.entries.empty()) empty=m_scans.contains(m_root->id) ? L"正在建立索引…" : L"尚無圖片";
            status=updateTime(m_page.lastSuccess);
            if (m_page.found && !m_legacyIndex)
                status=L"共 "+to_hstring(m_page.total)+(m_page.album ? L" 個圖片檔　" : L" 本相冊　")+status;
            if (m_scans.contains(m_root->id)) status=L"正在建立索引…  "+status;
            else if (m_scanErrors.contains(m_root->id)) status=L"更新失敗，可重新整理。"+status;
        }
        LibraryEmpty().Text(empty); LibraryStatus().Text(status);
        Tiles().IsEnabled(true);
        PrevPage().IsEnabled(m_pages.size()>1);
        NextPage().IsEnabled(m_page.next.has_value());
        ScheduleThumbnails();
    }

    void MainWindow::AddTile(std::size_t index,hstring const& name,album::Kind kind)
    {
        StackPanel tile;
        tile.Width(140); tile.Spacing(3); tile.Margin({4,4,4,4});
        tile.Tag(box_value(static_cast<uint32_t>(index)));
        Automation::AutomationProperties::SetName(tile,name);
        Grid canvas; canvas.Height(84);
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
        Tiles().Items().Append(tile);
    }

    void MainWindow::ScheduleThumbnails()
    {
        if (m_closed || !m_inLibrary || !m_root || m_thumbnails.empty() || !Tiles().IsEnabled()) return;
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
                else ToolTipService::SetToolTip(image,box_value(L"無法讀取縮圖"));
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
        if (m_changingRoots || (!add && !m_root)) co_return;
        m_changingRoots=true; AddButton().IsEnabled(false); RemoveButton().IsEnabled(false);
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
        if (changed && error.empty())
        {
            m_settings.roots=std::move(settings.roots);
            Navigate(selected);
            if (selected && (needsScan || m_scans.contains(selected->id))) Scan(*selected);
        }
        else Browse();
        if (!error.empty()) ShowError(L"無法更新相冊資料夾",error);
    }

    fire_and_forget MainWindow::Scan(album::Root root)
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
            RefreshButton().IsEnabled(false); LibraryStatus().Text(L"正在建立索引…");
        }
        apartment_context ui;
        hstring error;
        co_await resume_background();
        try { m_catalog->rebuild(root,stop); }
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
