// Compiled only in the desktop verification build. Each launch exercises the real window and a prepared test catalog.
#include "pch.h"
#include "DesktopEnvironment.h"
#include "MainWindow.xaml.h"
#include "Database.h"
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Provider.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <fstream>
#include <functional>
#include <iomanip>
#include <set>

using namespace winrt;
using namespace Windows::Foundation;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;

namespace
{
    template<class T> T findControl(DependencyObject const& node,std::wstring_view name={})
    {
        if (!node) return nullptr;
        if (auto control=node.try_as<T>(); control && (name.empty() || control.Name()==name)) return control;
        for (int i=0;i<VisualTreeHelper::GetChildrenCount(node);++i)
            if (auto child=findControl<T>(VisualTreeHelper::GetChild(node,i),name)) return child;
        return nullptr;
    }
    void expect(bool ok,char const* message) { if(!ok) throw std::runtime_error(message); }
    IAsyncAction until(std::function<bool()> condition)
    {
        apartment_context ui;
        auto end=Clock::now()+15s;
        while (!condition())
        {
            if (Clock::now()>=end) throw hresult_error(E_FAIL,L"等待實際視窗更新逾時。");
            co_await resume_after(3ms); co_await ui;
        }
    }
    IAsyncAction drawn()
    {
        apartment_context ui;
        handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        auto rendering=CompositionTarget::Rendering(auto_revoke,[&](auto&&,auto&&){ SetEvent(event.get()); });
        bool received=co_await resume_on_signal(event.get(),3s);
        co_await ui;
        if (!received) throw hresult_error(E_FAIL,L"等待繪製回呼逾時。");
    }
    double ms(Clock::time_point start) {return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
}

namespace winrt::HandsFreeAlbum::implementation
{
    IAsyncAction MainWindow::VerifyThumbnailPriority()
    {
        auto revision=m_navigation;
        co_await until([&]{return std::any_of(m_thumbnailStarts.begin(),m_thumbnailStarts.end(),
            [&](auto const& item){return item.revision==revision;});});
        auto first=*std::find_if(m_thumbnailStarts.begin(),m_thumbnailStarts.end(),[&](auto const& item){return item.revision==revision;});
        expect(first.index==(first.first+first.last)/2,"first thumbnail was not closest to the viewport centre");
        co_await until([this,first]{return bool(m_thumbnails[first.index].image.Source());});
        auto lastIndex=Tiles().Items().Size()-1;
        expect(first.first==0 && first.last==static_cast<int>(lastIndex),"adaptive page did not fit in the viewport");
        co_await until([this,lastIndex]{return bool(m_thumbnails[lastIndex].image.Source());});
        for (auto const& item:m_thumbnailStarts) if (item.revision==revision)
            expect(item.index>=item.first-4 && item.index<=item.last+4,"thumbnail started outside the visible neighbourhood");
        expect(album::SourceCounters::fullImages==0,"full-size image opened before selection");
    }

    fire_and_forget MainWindow::RunDesktopTests()
    {
        auto life=get_strong();
        auto output=testVariable(L"HFA_UI_RESULT");
        if (output.empty()) co_return;
        std::ofstream report(std::filesystem::path(output),std::ios::binary);
        try
        {
            auto recycleImage=testVariable(L"HFA_UI_RECYCLE");
            if (!recycleImage.empty())
            {
                namespace fs=std::filesystem;
                apartment_context ui;
                auto folder=fs::path(output).parent_path()/L"library";
                auto book=folder/L"測試相冊";
                co_await resume_background();
                expect(fs::create_directory(folder) && fs::create_directory(book),"need a fresh test folder");
                fs::copy_file(recycleImage,book/L"01.png");
                std::ofstream(book/L"notes.txt",std::ios::binary)<<"test";
                auto bytes=fs::file_size(book/L"01.png")+4;
                auto original=album::identifyRoot(book).fileId;
                auto root=m_catalog->add(folder);
                m_catalog->rebuild(root);
                auto settings=m_catalog->settings();
                co_await ui;
                m_settings=settings;
                ShowLibrary(true);
                Navigate(root,{});
                co_await until([this]{return Tiles().IsEnabled() && Tiles().Items().Size()==1;});
                ViewerButton().Focus(FocusState::Programmatic);
                co_await drawn();
                auto input=testInputWindow();
                auto invoke=[](FrameworkElement control){
                    auto peer=Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(control);
                    peer.GetPattern(Automation::Peers::PatternInterface::Invoke).as<Automation::Provider::IInvokeProvider>().Invoke();
                };
                auto menuAction=[&](int index,bool confirm)->IAsyncAction {
                    auto tile=Tiles().Items().GetAt(0).as<StackPanel>();
                    auto menu=tile.ContextFlyout().as<MenuFlyout>();
                    expect(menu.Items().Size()==2,"album menu missing");
                    menu.ShowAt(tile);
                    co_await drawn();
                    invoke(menu.Items().GetAt(index).as<MenuFlyoutItem>());
                    ContentDialog dialog{nullptr};
                    co_await until([&]{
                        for (auto const& popup:VisualTreeHelper::GetOpenPopupsForXamlRoot(Shell().XamlRoot()))
                            if (auto found=findControl<ContentDialog>(popup.Child())) { dialog=found; break; }
                        return bool(dialog);
                    });
                    co_await drawn();
                    auto content=dialog.Content().as<StackPanel>().Children();
                    expect(content.GetAt(1).as<TextBlock>().Text()==book.native(),"wrong album path");
                    auto label=content.GetAt(2).as<TextBlock>().Text();
                    expect(std::wstring_view(label).find(std::to_wstring(bytes)+L" B")!=std::wstring_view::npos,"wrong byte count");
                    expect(dialog.DefaultButton()==ContentDialogButton::Close,"unsafe default");
                    if (confirm) invoke(findControl<Button>(dialog,L"PrimaryButton"));
                    else dialog.Hide();
                    co_await until([&]{return !m_albumBusy && m_scans.empty() && Tiles().IsEnabled();});
                    if (ErrorBar().IsOpen()) throw hresult_error(E_FAIL,ErrorBar().Message());
                };
                co_await menuAction(0,false);
                report<<"PASS album menu and file sizes\n"<<std::flush;
                co_await menuAction(1,false);
                expect(fs::exists(book) && m_undoAlbums.empty(),"cancel changed files or history");
                report<<"PASS cancelled delete\n"<<std::flush;
                co_await menuAction(1,true);
                expect(!fs::exists(book) && m_undoAlbums.size()==1 && m_page.entries.empty(),"recycle or refresh failed");
                report<<"PASS recycle and refresh\n"<<std::flush;
                auto chord=[&](UINT key)->IAsyncAction {
                    co_await drawn();
                    BYTE old[256]{},state[256]{};
                    check_bool(GetKeyboardState(old));
                    std::copy_n(old,256,state);
                    state[VK_CONTROL]=state[VK_LCONTROL]=0x80;
                    check_bool(SetKeyboardState(state));
                    auto bits=LPARAM(1|(MapVirtualKeyW(key,MAPVK_VK_TO_VSC)<<16));
                    SendMessageW(input,WM_KEYDOWN,key,bits);
                    SendMessageW(input,WM_KEYUP,key,bits|0xc0000000u);
                    check_bool(SetKeyboardState(old));
                    co_await drawn();
                    co_await until([&]{return !m_albumBusy && m_scans.empty() && Tiles().IsEnabled();});
                };
                expect(fs::create_directory(book),"collision setup");
                co_await chord('Z');
                expect(ErrorBar().IsOpen() && fs::is_empty(book) && m_undoAlbums.size()==1,"conflict not blocked");
                fs::rename(book,folder/L"unrelated");
                report<<"PASS Ctrl+Z refused an occupied path\n"<<std::flush;
                co_await chord('Z');
                if (ErrorBar().IsOpen()) throw hresult_error(E_FAIL,ErrorBar().Message());
                expect(m_page.entries.size()==1 && album::identifyRoot(book).fileId==original &&
                       fs::file_size(book/L"notes.txt")==4,"restore lost files");
                report<<"PASS Ctrl+Z restored original folder and sidecar\n"<<std::flush;
                co_await chord('Y');
                expect(!fs::exists(book) && m_page.entries.empty(),"redo failed");
                co_await chord('Z');
                expect(fs::exists(book/L"01.png") && m_page.entries.size()==1,"second undo failed");
                report<<"PASS Ctrl+Y and second Ctrl+Z\n"<<std::flush;
                // Register the same physical directory through another Windows path spelling.
                auto alias=m_catalog->add(fs::path(L"\\\\?\\"+book.native()));
                expect(alias.fileId==original && alias.path!=book,"album alias setup failed");
                co_await chord('Y');
                bool protectedRoot=ErrorBar().IsOpen() && fs::exists(book) && m_redoAlbums.size()==1;
                report<<(protectedRoot ? "PASS" : "FAIL")<<" registered album alias protected\n"<<std::flush;
                m_catalog->remove(alias.id);
                if (!fs::exists(book)) co_await chord('Z');

                // Simulate a failed rebuild after the Shell has successfully recycled the folder.
                auto data=folder.parent_path()/L"data";
                expect(m_catalog->database().parent_path()==data,"requires a private database");
                {
                    album::sql::Connection db(m_catalog->database(),true);
                    db.exec("CREATE TRIGGER fail_refresh BEFORE INSERT ON Generation BEGIN SELECT RAISE(ABORT,'test'); END");
                }
                co_await chord('Y');
                {
                    album::sql::Connection db(m_catalog->database(),true);
                    db.exec("DROP TRIGGER fail_refresh");
                }
                expect(!fs::exists(book) && m_scanErrors.contains(root.id),"failed refresh was not exercised");
                co_await resume_background();
                album::Catalog reopened(data);
                reopened.initialize();
                bool pending=reopened.needsFormatScan(root.id);
                if (pending) reopened.refreshFormats(root);
                bool repaired=pending && reopened.page(root.id,{}).entries.empty() && !reopened.needsFormatScan(root.id);
                co_await ui;
                report<<(repaired ? "PASS" : "FAIL")<<" retry after interrupted index refresh\n"<<std::flush;
                co_await chord('Z');
                expect(fs::exists(book/L"01.png") && protectedRoot && repaired,"album edit safety regression");
                fs::rename(book,folder/L"original");
                expect(fs::create_directory(book),"replacement setup");
                co_await chord('Y');
                expect(ErrorBar().IsOpen() && fs::is_empty(book) && fs::exists(folder/L"original/01.png"),"redo removed a replacement");
                report<<"PASS Ctrl+Y refused a replacement\n";
                report.close(); Close(); co_return;
            }
            auto cases=testVariable(L"HFA_UI_CASES");
            if (!cases.empty()) {
                co_await VerifyDesktopPlayback(cases,std::filesystem::path(output).parent_path());
                report<<"PASS desktop playback cases\n"; report.close(); Close(); co_return;
            }
            auto arg=testVariable(L"HFA_UI_ROUND");
            int round=arg.empty()?1:std::stoi(arg);
            expect(!m_settings.roots.empty(),"test root missing");
            auto root=m_settings.roots.front();
            auto requestedAlbum=testVariable(L"HFA_UI_ALBUM");
            if (!requestedAlbum.empty())
            {
                auto start=Clock::now();
                Navigate(root,std::filesystem::path(requestedAlbum));
                co_await until([this]{return Tiles().IsEnabled() && m_page.album && !m_page.entries.empty();});
                auto listTime=ms(start);
                co_await VerifyThumbnailPriority();
                auto opens=album::SourceCounters::originals.load();
                expect(opens<=m_page.entries.size() && album::SourceCounters::directories==1,"read outside the visible page or listed other albums");
                report<<"album_files,list_ms,first_thumbnail_index,source_directories,thumbnail_opens,full_image_opens\n"
                      <<m_page.total<<','<<listTime<<','<<m_thumbnailStarts.front().index<<','
                      <<album::SourceCounters::directories<<','<<opens<<','<<album::SourceCounters::fullImages<<"\n";
                report.close(); Close(); co_return;
            }
            auto play=testVariable(L"HFA_UI_PLAY_MS");
            if (!play.empty())
            {
                int duration=std::stoi(play);
                SortBox().SelectedIndex(static_cast<int>(album::Sort::NameDesc));
                co_await until([this]{return !m_savingSort && m_settings.sort==album::Sort::NameDesc;});
                auto path=root.path/L"A001"/L"P021.jpg";
                ShowLibrary(false); OpenPhoto(path);
                co_await until([&]{return m_path==path && PhotoImage().Source();});
                co_await drawn();
                StartPlayback(duration);
                co_await until([this]{return !m_playEvents.empty();});
                apartment_context ui;
                report<<"duration_ms,event,file,ms,session,request\n"<<std::fixed<<std::setprecision(3);
                size_t written=0;
                auto record=[&] {
                    if (written==m_playEvents.size()) return;
                    while (written<m_playEvents.size()) {
                        auto const& e=m_playEvents[written++];
                        report<<duration<<','<<e.event<<','<<to_string(e.path.filename().native())<<','
                              <<std::chrono::duration<double,std::milli>(e.time-m_playEvents.front().time).count()<<",1,"<<e.request<<"\n";
                    }
                    report.flush();
                };
                auto end=Clock::now()+std::chrono::milliseconds(duration)*21+45s;
                while (!m_player.holding() && Clock::now()<end) { record(); co_await resume_after(100ms); co_await ui; }
                record();
                expect(m_player.active() && m_player.holding() && m_path.filename()==L"P001.jpg","playback did not hold the last image");
                expect(m_playEvents.size()==42 && m_playEvents.back().event=="held","expected twenty advances and a final hold");
                StopPlayback();
                report.close(); Close(); co_return;
            }
            auto startupDirs=album::SourceCounters::directories.load(), startupFiles=album::SourceCounters::originals.load();
            auto mode=testVariable(L"HFA_UI_SORT");
            if (!mode.empty())
            {
                SortBox().SelectedIndex(std::stoi(mode));
                co_await until([this]{return !m_savingSort;});
            }
            co_await drawn();
            // Keep the twelve-cover benchmark comparable across display sizes.
            m_settings.covers.automatic=false;
            m_settings.covers.perPage=12;
            auto start=Clock::now(); Navigate(root);
            auto coversReady=[this]{
                if (!Tiles().IsEnabled() || !Tiles().Items().Size() || m_thumbnailJobs) return false;
                for(auto const& item:Tiles().Items())
                {
                    auto grid=item.as<StackPanel>().Children().GetAt(0).as<Grid>();
                    auto image=grid.Children().GetAt(0).try_as<Image>();
                    if (!image || !image.Source()) return false;
                }
                return true;
            };
            co_await until([&]{return Tiles().Items().Size()==12 && coversReady();});
            co_await drawn(); double covers=ms(start);
            auto coverDirs=album::SourceCounters::directories.load(),coverFiles=album::SourceCounters::originals.load();
            wchar_t albumName[16]{}; swprintf_s(albumName,L"A%03d",round);
            std::filesystem::path folder(albumName);
            while (std::none_of(m_page.entries.begin(),m_page.entries.end(),[&](auto const& r){return r.relative==folder;}))
            {
                expect(m_page.next.has_value(),"album absent");
                m_pages.push_back(m_page.next); Browse(); co_await until([this]{return Tiles().IsEnabled();});
            }
            // A cover from the last folder page can still be enumerating its source.
            co_await until(coversReady);
            auto beforeAlbumDirs=album::SourceCounters::directories.load(),beforeAlbumFiles=album::SourceCounters::originals.load();
            start=Clock::now(); Navigate(root,folder);
            co_await until([this]{return Tiles().IsEnabled() && m_page.album && !m_page.entries.empty();});
            double list=ms(start);
            auto listDirs=album::SourceCounters::directories.load()-beforeAlbumDirs,listFiles=album::SourceCounters::originals.load()-beforeAlbumFiles;
            auto page1=m_page.entries;
            expect(page1.size()==static_cast<size_t>(GridCapacity(true)),"initial album did not fill the grid");
            if (round==1) co_await VerifyThumbnailPriority();
            expect(m_page.next.has_value(),"second image page absent");
            ViewerButton().Focus(FocusState::Programmatic);
            postTestKey(VK_RIGHT);
            co_await until([this]{return PrevPage().IsEnabled() && Tiles().IsEnabled();});
            auto firstOnSecond=m_page.entries.front().relative;
            auto second=m_page.imageStart;
            std::set<std::filesystem::path> paths;
            for(auto const& r:page1) paths.insert(r.relative);
            auto locate=[&]{return std::find_if(m_page.entries.begin(),m_page.entries.end(),[](auto const& r){return r.name==L"P050.jpg";});};
            auto target=std::optional<album::Cursor>{};
            for (;;)
            {
                for (auto const& row:m_page.entries)
                    expect(paths.insert(row.relative).second,"repeated image between pages");
                if (locate()!=m_page.entries.end()) target=m_page.imageStart;
                if (!m_page.next) break;
                expect(TurnLibraryPage(1),"next image page unavailable");
                co_await until([this]{return Tiles().IsEnabled();});
            }
            auto listings=album::SourceCounters::directories.load()-beforeAlbumDirs;
            if (paths.size()!=100)
                throw std::runtime_error("expected 100 unique images, got "+std::to_string(paths.size())+" in round "+std::to_string(round));
            if (listings!=1)
                throw std::runtime_error("expected 1 source directory listing, got "+std::to_string(listings)+" in round "+std::to_string(round));
            m_pages.back()=target;
            Browse();
            co_await until([this]{return Tiles().IsEnabled();});
            auto it=locate();
            expect(it!=m_page.entries.end(),"P050 absent");
            auto path=root.path/it->relative;
            auto item=Tiles().Items().GetAt(uint32_t(it-m_page.entries.begin()));
            Tiles().ScrollIntoView(item);
            co_await until([item]{auto image=item.as<StackPanel>().Children().GetAt(0).as<Grid>().Children().GetAt(0).as<Image>();return bool(image.Source());});
            auto beforePhotoDirs=album::SourceCounters::directories.load(),beforeFull=album::SourceCounters::fullImages.load();
            start=Clock::now(); ShowLibrary(false); OpenPhoto(path);
            co_await until([&]{return m_path==path && PhotoImage().Source();}); co_await drawn();
            double photo=ms(start);
            // The foreground timing ends at presentation. Count the one sorted successor separately from the wait.
            co_await until([this]{return bool(m_preloadedSource);});
            expect(m_manualDisplayed+1<m_manualList.paths.size() &&
                   m_preloadedPath==m_manualList.paths[m_manualDisplayed+1],"wrong manual successor");
            auto photoDirs=album::SourceCounters::directories.load()-beforePhotoDirs,photoFiles=album::SourceCounters::fullImages.load()-beforeFull;
            if (round==1)
            {
                ShowLibrary(true);
                co_await until([this]{return Tiles().IsEnabled();});
                ViewerButton().Focus(FocusState::Programmatic);
                m_pages.back()=second;
                Browse();
                co_await until([this]{return Tiles().IsEnabled();});
                ShowLibrary(false); OpenPhoto(root.path/firstOnSecond,root.id);
                co_await until([&]{return !m_loading && m_path==root.path/firstOnSecond;});
                postTestKey(VK_LEFT);
                co_await until([&]{return m_path==root.path/page1.back().relative;});
                postTestKey(VK_RIGHT);
                co_await until([&]{return m_path==root.path/firstOnSecond;});
                ShowLibrary(true); Navigate(root);
                co_await until([this]{return Tiles().IsEnabled() && !m_page.album;});
                ShowLibrary(false);
                // Restoring a photo page must survive a change to the cover page capacity.
                m_settings.covers.perPage=1;
                postTestKey(VK_ESCAPE);
                co_await until([this]{return m_inLibrary && Tiles().IsEnabled();});
                expect(m_path.empty() && PrevPage().IsEnabled() && m_page.entries.front().relative==firstOnSecond,"Esc lost the original album page");
                postTestKey(VK_LEFT);
                co_await until([this]{return !PrevPage().IsEnabled() && Tiles().IsEnabled();});
                expect(m_page.entries.front().relative==page1.front().relative,"previous page skipped the first image");
            }
            report<<"round,covers_ms,list_ms,photo_ms,start_dirs,start_files,covers_dirs,covers_files,list_dirs,list_files,photo_dirs,photo_files,page_size\n"
                  <<round<<','<<std::fixed<<std::setprecision(3)<<covers<<','<<list<<','<<photo<<','<<startupDirs<<','<<startupFiles
                  <<','<<coverDirs<<','<<coverFiles<<','<<listDirs<<','<<listFiles<<','<<photoDirs<<','<<photoFiles<<','<<page1.size()<<"\n";
            expect(!startupDirs && !startupFiles && coverDirs<=12 && coverFiles<=12 && listDirs==1 && listFiles<=page1.size() &&
                   !photoDirs && photoFiles==2,"expected one displayed photo and one preloaded successor");
        }
        catch(hresult_error const& e) { report<<"ERROR "<<to_string(e.message())<<"\n"; }
        catch(std::exception const& e) { report<<"ERROR "<<e.what()<<"\n"; }
        report.close();
        Close();
    }
}
