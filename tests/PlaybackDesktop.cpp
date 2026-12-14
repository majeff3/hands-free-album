#include "pch.h"
#include "MainWindow.xaml.h"
#include "Database.h"
#include "FileLock.h"
#include "DesktopEnvironment.h"
#include <winrt/Windows.System.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Provider.h>
#include <fstream>
#include <functional>
#include <iomanip>
#include <source_location>

using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::Graphics::Imaging;
using namespace Windows::Storage::Streams;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using namespace std::chrono_literals;
namespace fs=std::filesystem;
using Clock=album::Playback::Clock;

namespace
{
    void check(bool ok,char const* text) { if (!ok) throw std::runtime_error(text); }
    // Simulate a native control briefly taking focus while the test posts a key.
    struct TemporaryFocus
    {
        HWND previous{GetFocus()};
        HWND child{CreateWindowExW(0,L"STATIC",L"",WS_CHILD,0,0,1,1,
                                   GetAncestor(testInputWindow(),GA_ROOT),nullptr,GetModuleHandleW(nullptr),nullptr)};
        TemporaryFocus()
        {
            check(child!=nullptr,"failed to create the temporary focus target");
            SetFocus(child);
        }
        ~TemporaryFocus()
        {
            if (GetFocus()==child) SetFocus(previous);
            DestroyWindow(child);
        }
    };
    IAsyncAction waitUntil(std::function<bool()> ready,std::source_location where=std::source_location::current())
    {
        apartment_context ui;
        auto end=Clock::now()+15s;
        while (!ready()) {
            if (Clock::now()>=end) throw hresult_error(E_FAIL,L"WinUI condition timed out at line "+to_hstring(where.line()));
            co_await resume_after(6ms); co_await ui;
        }
    }
    IAsyncAction saveView(FrameworkElement element,fs::path output)
    {
        RenderTargetBitmap frame;
        co_await frame.RenderAsync(element);
        auto pixels=co_await frame.GetPixelsAsync();
        auto width=frame.PixelWidth(),height=frame.PixelHeight();
        co_await resume_background();
        InMemoryRandomAccessStream stream;
        auto encoder=BitmapEncoder::CreateAsync(BitmapEncoder::PngEncoderId(),stream).get();
        encoder.SetPixelData(BitmapPixelFormat::Bgra8,BitmapAlphaMode::Premultiplied,width,height,96,96,
                             array_view<uint8_t const>(pixels.data(),pixels.data()+pixels.Length()));
        encoder.FlushAsync().get();
        DataReader read(stream.GetInputStreamAt(0));
        std::vector<uint8_t> bytes(static_cast<size_t>(stream.Size()));
        check(read.LoadAsync(static_cast<uint32_t>(bytes.size())).get()==bytes.size(),"incomplete rendered PNG");
        read.ReadBytes(bytes);
        std::ofstream file(output,std::ios::binary);
        file.write(reinterpret_cast<char const*>(bytes.data()),bytes.size());
        check(bool(file),"save rendered PNG");
    }
}

namespace winrt::HandsFreeAlbum::implementation
{
    IAsyncAction MainWindow::VerifyShortcutNavigation(album::Root root,fs::path output)
    {
        auto life=get_strong();
        apartment_context ui;
        std::ofstream report(output/L"navigation-review.csv",std::ios::binary);
        report<<"case,passed,visible,zoom_percent\n";
        bool passed=true;
        auto observe=[&](char const* name,bool ok) {
            report<<name<<','<<(ok ? "yes" : "no")<<','<<to_string(m_path.filename().native())<<','<<m_view.percent()<<'\n';
            report.flush();
            passed=passed && ok;
        };
        auto key=[this](UINT value)->IAsyncAction {
            apartment_context dispatcher;
            handle up(CreateEventW(nullptr,TRUE,FALSE,nullptr));
            auto received=Shell().PreviewKeyUp(auto_revoke,[&](auto&&,Input::KeyRoutedEventArgs const& args) {
                if (static_cast<UINT>(args.Key())==value) SetEvent(up.get());
            });
            postTestKey(value);
            auto delivered=co_await resume_on_signal(up.get(),3s);
            co_await dispatcher;
            check(delivered,"key did not reach the test viewer");
        };
        auto open=[this](fs::path path)->IAsyncAction {
            if (m_inLibrary) ShowLibrary(false);
            OpenPhoto(path);
            co_await waitUntil([&]{return !m_loading && m_path==path;});
        };
        // Let Windows route the side-button pair from the focused WinUI child.
        auto sideButton=[this](WORD button)->IAsyncAction {
            auto input=testInputWindow();
            auto flags=button==XBUTTON1 ? MK_XBUTTON1 : MK_XBUTTON2;
            SendMessageW(input,WM_XBUTTONDOWN,MAKEWPARAM(flags,button),MAKELPARAM(32,64));
            SendMessageW(input,WM_XBUTTONUP,MAKEWPARAM(0,button),MAKELPARAM(32,64));
            co_await waitUntil([this]{return !m_inLibrary || Tiles().IsEnabled();});
        };
        auto album=root.path/L"行程/卷3";
        auto alias=album/L"p10.JPG";
        co_await open(alias);
        UpdateZoom(1);
        auto source=PhotoImage().Source();
        co_await key(VK_LEFT);
        co_await waitUntil([this]{return !m_manualList.paths.empty() && !m_loading;});
        observe("boundary-mixed-case-viewer",m_view.percent()==125 && PhotoImage().Source()==source);
        auto revision=m_navigation;
        co_await sideButton(XBUTTON1);
        observe("side-back-viewer-ignored",!m_inLibrary && m_navigation==revision && PhotoImage().Source()==source);

        co_await open(alias);
        StartPlayback(3000);
        co_await waitUntil([this]{return m_player.deadline().has_value();});
        UpdateZoom(1);
        source=PhotoImage().Source();
        auto deadline=m_player.deadline();
        co_await sideButton(XBUTTON2);
        observe("side-forward-playback-ignored",!m_inLibrary && m_player.active() && m_player.deadline()==deadline);
        co_await key(VK_LEFT);
        co_await waitUntil([&]{return m_player.deadline() && m_player.deadline()>deadline;});
        observe("boundary-mixed-case-playback",m_player.active() && m_view.percent()==125 && PhotoImage().Source()==source);
        StopPlayback();

        auto copies=output/L"manual-input";
        co_await resume_background();
        fs::create_directory(copies);
        for (auto name:{L"P4.jpg",L"P3.jpg",L"P2.jpg",L"P1.jpg"}) fs::copy_file(album/name,copies/name);
        co_await ui;
        co_await open(copies/L"P4.jpg");
        co_await waitUntil([this]{return m_preloadedSource && m_preloadedPath.filename()==L"P3.jpg";});
        auto client=AppWindow().ClientSize();
        auto originalPreload=m_preloadedSource;
        AppWindow().ResizeClient({client.Width+80,client.Height+60});
        co_await waitUntil([this,&originalPreload]{
            auto fit=TargetPixels(1);
            return m_preloadedSource && m_preloadedSource!=originalPreload &&
                   m_preloadedTarget.width==fit.width && m_preloadedTarget.height==fit.height;
        });
        observe("manual-resize-preload",m_preloadedPath.filename()==L"P3.jpg");
        auto ready=m_preloadedSource;
        co_await key(VK_RIGHT);
        co_await waitUntil([this]{return m_path.filename()==L"P3.jpg";});
        observe("manual-cache-hit",PhotoImage().Source()==ready);
        AppWindow().ResizeClient(client);
        co_await waitUntil([this]{return m_preloadedSource && m_preloadedPath.filename()==L"P2.jpg";});
        co_await resume_background();
        fs::rename(copies/L"P2.jpg",copies/L"P2.off");
        co_await ui;
        co_await key(VK_RIGHT);
        co_await waitUntil([this]{return ErrorBar().IsOpen() && !m_loading;});
        co_await key(VK_LEFT);
        co_await waitUntil([this]{return !ErrorBar().IsOpen() && !m_loading;});
        observe("reverse-after-missing",m_path.filename()==L"P4.jpg");
        co_await resume_background();
        fs::rename(copies/L"P2.off",copies/L"P2.jpg");
        co_await ui;
        co_await open(copies/L"P4.jpg");
        co_await key(VK_RIGHT);
        co_await waitUntil([this]{return m_path.filename()==L"P3.jpg";});
        co_await resume_background();
        fs::rename(copies/L"P2.jpg",copies/L"P2.off");
        co_await ui;
        co_await key(VK_RIGHT);
        co_await waitUntil([this]{return ErrorBar().IsOpen() && !m_loading;});
        co_await key(VK_RIGHT);
        co_await waitUntil([this]{return !m_loading && m_path.filename()==L"P1.jpg";});
        observe("continue-after-missing",!ErrorBar().IsOpen());
        observe("manual-last-no-preload",!m_preloadedSource && m_preloadedPath.empty());

        co_await open(album/L"P3.jpg");
        ShowLibrary(true);
        Navigate(root,L"行程/卷3");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        {
            album::FileLock hold(m_catalog->database().parent_path()/L"settings.lock");
            SortBox().SelectedIndex(static_cast<int>(album::Sort::NameAsc));
            check(m_savingSort,"sort persistence was not pending");
            ShowLibrary(false);
            co_await key(VK_RIGHT);
        }
        co_await waitUntil([this]{return !m_savingSort && !m_loading && !m_manualList.paths.empty();});
        observe("arrow-during-sort",m_settings.sort==album::Sort::NameAsc && m_path.filename()==L"P4.jpg");
        co_await waitUntil([this]{return m_preloadedSource && m_preloadedPath.filename()==L"P10.jpg";});
        observe("manual-preload-ascending",m_path.filename()==L"P4.jpg");
        ShowLibrary(true);
        observe("library-clears-preload",!m_preloadedSource && m_preloadedPath.empty());
        SortBox().SelectedIndex(static_cast<int>(album::Sort::NameDesc));
        co_await waitUntil([this]{return !m_savingSort;});

        co_await resume_background();
        auto disposable=m_catalog->add(copies);
        m_catalog->rebuild(disposable);
        auto registered=m_catalog->settings();
        co_await ui;
        m_settings.roots=std::move(registered.roots);
        Navigate(disposable);
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        ShowLibrary(false); OpenPhoto(copies/L"P3.jpg",disposable.id);
        co_await waitUntil([&]{return !m_loading && m_path==copies/L"P3.jpg";});
        ShowLibrary(true);
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        {
            album::FileLock hold(m_catalog->database().parent_path()/L"settings.lock");
            EditRoots(false);
            ShowLibrary(false);
            StartPlayback(2000);
            check(m_preparing && m_changingRoots,"root update and playback preparation did not overlap");
            co_await key(VK_ESCAPE);
            observe("escape-during-library-write",!m_preparing && !m_player.active() && !m_path.empty());
            if (m_preparing) StopPlayback();
        }
        co_await waitUntil([this]{return !m_changingRoots;});
        co_await key(VK_ESCAPE);
        co_await waitUntil([this]{return m_inLibrary && Tiles().IsEnabled();});
        observe("escape-after-origin-removed",!m_root && m_path.empty());
        Navigate(root,L"行程/卷3");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        ShowLibrary(false); OpenPhoto(album/L"P3.jpg",root.id);
        co_await waitUntil([&]{return !m_loading && m_path==album/L"P3.jpg";});
        ShowLibrary(true);
        Navigate(root,L"行程/卷1");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        ShowLibrary(false);
        co_await key(VK_ESCAPE);
        co_await waitUntil([this]{return m_inLibrary && Tiles().IsEnabled();});
        observe("escape-restores-original-album",m_root && m_root->id==root.id && m_folder==fs::path(L"行程/卷3"));
        Navigate(root,L"行程/卷3");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        ShowLibrary(false); OpenPhoto(album/L"P3.jpg",root.id);
        co_await waitUntil([&]{return !m_loading && m_path==album/L"P3.jpg";});
        m_delayedPhoto=copies/L"P1.jpg";
        OpenPhoto(m_delayedPhoto);
        co_await key(VK_ESCAPE);
        co_await resume_after(850ms); co_await ui;
        observe("escape-during-direct-replacement",m_inLibrary && !m_loading && !PhotoImage().Source() &&
                m_path.empty() && m_root && m_root->id==root.id && m_folder==fs::path(L"行程/卷3"));
        Navigate(std::nullopt);
        m_history={};
        Navigate(root);
        Navigate(root,L"行程");
        Navigate(root,L"行程/卷3");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        co_await sideButton(XBUTTON1);
        observe("side-back-parent",m_root && m_root->id==root.id && m_folder==L"行程" && !m_page.album);
        co_await sideButton(XBUTTON2);
        observe("side-forward-album",m_folder==fs::path(L"行程/卷3") && m_page.album);
        Navigate(std::nullopt);
        co_await sideButton(XBUTTON1);
        observe("side-undo-breadcrumb-jump",m_root && m_root->id==root.id && m_folder==fs::path(L"行程/卷3"));
        co_await sideButton(XBUTTON1);
        Navigate(root,L"行程/卷1");
        co_await waitUntil([this]{return Tiles().IsEnabled();});
        revision=m_navigation;
        co_await sideButton(XBUTTON2);
        observe("side-new-branch-clears-forward",m_navigation==revision && m_folder==fs::path(L"行程/卷1"));
        check(passed,"shortcut navigation regression; see navigation-review.csv");
    }

    IAsyncAction MainWindow::VerifyCoverHandoff(album::Root cold,fs::path warmPath)
    {
        apartment_context ui;
        co_await resume_background();
        auto warm=m_catalog->add(warmPath);
        auto gen=m_catalog->rebuild(warm);
        auto folder=fs::path(L"行程")/L"卷3";
        check(!m_catalog->loadCover(warm,gen,folder,album::Sort::NameAsc).empty(),"warm review cover missing");
        co_await ui;
        ShowLibrary(true);
        Navigate(std::nullopt);
        auto savedSort=m_settings.sort;
        SortBox().SelectedIndex(static_cast<int>(album::Sort::NameAsc));
        co_await waitUntil([this]{return !m_savingSort && m_settings.sort==album::Sort::NameAsc;});

        bool coverReady=false, albumReady=false;
        auto visible=[this]{return Tiles().IsEnabled() && m_thumbnails.size()==1 && m_thumbnails.front().image.Source();};
        auto waitForVisible=[&]()->IAsyncOperation<bool> {
            auto end=Clock::now()+2s;
            co_await waitUntil([&]{return visible() || Clock::now()>=end;});
            co_return visible();
        };
        {
            // Hold a real SQLite writer until the old page is waiting to publish its first cover.
            album::sql::Connection db(m_catalog->database(),true);
            album::sql::Transaction writer(db,true);
            auto before=album::SourceCounters::coverWriteAttempts.load();
            Navigate(cold,L"行程");
            co_await waitUntil([&]{return album::SourceCounters::coverWriteAttempts>before;});
            Navigate(cold);
            co_await waitUntil([this]{return Tiles().IsEnabled();});
            before=album::SourceCounters::coverWriteAttempts.load();
            Navigate(cold,L"行程");
            co_await waitUntil([&]{return album::SourceCounters::coverWriteAttempts>before;});
            Navigate(warm,L"行程");
            coverReady=co_await waitForVisible();
            Navigate(warm,folder);
            albumReady=co_await waitForVisible();
        }
        co_await waitUntil([&]{return visible() && m_thumbnailJobs==0;});
        Navigate(std::nullopt);
        SortBox().SelectedIndex(static_cast<int>(savedSort));
        co_await waitUntil([&]{return !m_savingSort && m_settings.sort==savedSort;});
        co_await resume_background();
        m_catalog->remove(warm.id);
        co_await ui;
        check(coverReady,"cached cover on the new page waited for a cancelled writer on the previous page");
        check(albumReady,"opening a different album waited for the old cover writer");
    }

    IAsyncAction MainWindow::VerifyDesktopPlayback(fs::path fixture,fs::path output)
    {
        auto life=get_strong();
        apartment_context ui;
        co_await resume_background();
        auto root=m_catalog->add(fixture/L"F-LIB/甲"); m_catalog->rebuild(root);
        auto immutable=m_catalog->settings();
        // Keep both first scans queued until the registered folder has moved.
        auto oldPath=output/L"first-scan", newPath=output/L"moved-first-scan";
        fs::create_directory(oldPath);
        fs::copy_file(fixture/L"F-VIEW/Alpha.png",oldPath/L"Only.png");
        auto original=m_catalog->add(oldPath);
        std::optional<album::FileLock> scanLock;
        scanLock.emplace(m_catalog->database().parent_path()/L"scan.lock");
        co_await ui;
        Scan(original);
        co_await resume_background();
        fs::rename(oldPath,newPath);
        auto relocated=m_catalog->add(newPath);
        co_await ui;
        Scan(relocated);
        scanLock.reset();
        co_await waitUntil([&,this]{return !m_scans.contains(relocated.id);});
        co_await resume_background();
        auto movedPage=m_catalog->page(relocated.id,{});
        check(original.id==relocated.id && movedPage.album && movedPage.entries.size()==1 &&
              movedPage.entries.front().name==L"Only.png","first scan did not follow the reselected root");
        m_catalog->remove(relocated.id);
        auto fitFolder=output/L"fit-input"; fs::create_directory(fitFolder);
        for(auto name:{L"Wide.JPG",L"Portrait.jpeg"}) fs::copy_file(fixture/L"F-VIEW"/name,fitFolder/name);
        fs::create_directory(output/L"frames");
        co_await ui;
        m_settings=immutable;
        co_await VerifyCoverHandoff(root,fixture/L"F-LIB/乙");
        co_await VerifyShortcutNavigation(root,output);
        auto open=[this](fs::path path)->IAsyncAction {
            if (m_inLibrary) ShowLibrary(false);
            OpenPhoto(path);
            co_await waitUntil([&,this]{return !m_loading && m_path==path && PhotoImage().Source();});
        };
        auto showPage=[&,this](fs::path relative)->IAsyncAction {
            if (!m_inLibrary) ShowLibrary(true);
            Navigate(root,relative);
            co_await waitUntil([this]{return Tiles().IsEnabled() && m_page.entries.size()==5;});
            co_await waitUntil([this]{
                using namespace Microsoft::UI::Xaml::Controls;
                for(auto const& tile:Tiles().Items())
                {
                    auto image=tile.as<StackPanel>().Children().GetAt(0).as<Grid>().Children().GetAt(0).as<Image>();
                    if (!image.Source()) return false;
                }
                return true;
            });
            // Allow the compositor to present all five thumbnails before taking the evidence image.
            co_await resume_after(650ms);
            co_await ui;
        };
        unsigned session=0;
        auto begin=[&session,this](int ms)->IAsyncAction {
            ++session;
            m_playEvents.clear(); StartPlayback(ms);
            co_await waitUntil([this]{return !m_playEvents.empty();});
        };
        auto waitHeld=[this]()->IAsyncAction {
            co_await waitUntil([this]{return m_player.holding();});
            check(m_player.active() && !m_player.deadline() && StopButton().Visibility()==Visibility::Visible,"held playback lost controls or retained a deadline");
        };
        auto folder=root.path/L"行程/卷3";
        std::ofstream trace(output/L"actions.csv",std::ios::binary);
        trace<<"sort,action,event,file,ms,session,request\n"<<std::fixed<<std::setprecision(3);
        std::ofstream keys(output/L"key-delivery.csv",std::ios::binary);
        keys<<"session,sort,action,sent_ms,key_up_ms,before,after,target,shown_ms,due_ms\n"<<std::fixed<<std::setprecision(3);
        auto log=[&](int mode,std::string action) {
            for(auto const& e:m_playEvents)
                trace<<mode<<','<<action<<','<<e.event<<','<<to_string(e.path.filename().native())<<','
                     <<std::chrono::duration<double,std::milli>(e.time-m_playEvents.front().time).count()<<','
                     <<session<<','<<e.request<<'\n';
            trace.flush();
        };
        auto pressArrow=[this](int direction) {
            m_playEvents.push_back({Clock::now(),direction<0 ? "key-left" : "key-right",m_path,m_player.token()});
            postTestKey(direction<0 ? VK_LEFT : VK_RIGHT);
        };
        auto wheel=[this](int delta) {
            auto focus=testInputWindow();
            auto mid=Viewport().TransformToVisual(Shell()).TransformPoint(
                {float(Viewport().ActualWidth()/2),float(Viewport().ActualHeight()/2)});
            auto scale=Shell().XamlRoot().RasterizationScale();
            POINT point{LONG(mid.X*scale),LONG(mid.Y*scale)};
            check(ClientToScreen(GetAncestor(focus,GA_ROOT),&point) &&
                  PostMessageW(focus,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(delta)),MAKELPARAM(point.x,point.y)),
                  "could not post wheel over the test image");
        };
        co_await open(fixture/L"F-VIEW/FineLines.png");
        co_await resume_after(350ms); co_await ui;
        co_await saveView(Shell(),output/L"fit-lines.png"); co_await ui;
        OpenSettings();
        co_await waitUntil([this]{return m_inSettings && !m_settingsBusy;});
        for (int theme=0;theme<3;++theme)
        {
            ThemeChoice().SelectedIndex(theme);
            co_await resume_after(350ms); co_await ui;
            check(Shell().RequestedTheme()==(theme==0 ? ElementTheme::Dark : ElementTheme::Light),
                  "theme preview uses the wrong control palette");
            co_await saveView(Shell(),output/(L"theme-"+std::to_wstring(theme)+L".png")); co_await ui;
        }
        CloseSettings();
        check(Shell().Background().as<Media::SolidColorBrush>().Color()==Windows::UI::Color{255,255,255,255},
              "cancelling preview did not restore white");
        auto mixed=fixture/L"F-FORMATS/Mixed";
        co_await open(mixed/L"P1.SvG");
        auto fitted=m_decoded.width;
        wheel(240);
        co_await waitUntil([&,this]{return m_view.percent()==150 && m_decoded.width>fitted;});
        co_await saveView(Shell(),output/L"mixed-svg-150.png"); co_await ui;
        postTestKey(VK_LEFT);
        co_await waitUntil([this]{return !m_loading && m_path.filename()==L"P2.WeBp";});
        check(m_view.percent()==100,"WebP did not fit after a zoomed SVG");
        co_await saveView(Shell(),output/L"mixed-webp.png"); co_await ui;
        co_await open(mixed/L"P10.PNG");
        co_await begin(500);
        co_await waitUntil([this]{
            auto gif=PhotoImage().Source().try_as<BitmapImage>();
            return m_path.filename()==L"P3.GiF" && gif && gif.IsAnimatedBitmap() && gif.IsPlaying();
        });
        check(m_player.active(),"GIF replaced the album playback clock");
        co_await waitHeld();
        std::vector<fs::path> shownFormats;
        for (auto const& event:m_playEvents)
            if (event.event=="shown") shownFormats.push_back(event.path.filename());
        check(shownFormats==std::vector<fs::path>{L"P10.PNG",L"P6.png",L"P6.jpg",L"P5.BmP",L"P4.jpeg",
              L"P3.GiF",L"P2-extra.JPG",L"P2.WeBp",L"P1.SvG"},"mixed-format playback order");
        log(0,"mixed-formats"); StopPlayback();
        auto outside=fixture/L"庫外";
        co_await open(outside/L"Outside2.png");
        postTestKey(VK_RIGHT);
        co_await waitUntil([this]{return m_path.filename()==L"Outside1.png";});
        postTestKey(VK_LEFT);
        co_await waitUntil([this]{return m_path.filename()==L"Outside2.png";});
        wheel(60); wheel(60);
        co_await waitUntil([this]{return m_view.percent()==125;});
        wheel(-120);
        co_await waitUntil([this]{return m_view.percent()==100;});
        postTestKey(VK_ESCAPE);
        co_await waitUntil([this]{return m_path.empty();});
        check(!m_inLibrary && !PhotoImage().Source() && EmptyView().Visibility()==Visibility::Visible,"direct-open Esc did not clear viewer");

        co_await open(outside/L"Outside2.png"); co_await begin(1000);
        auto wheelDeadline=m_player.deadline();
        auto wheelToken=m_player.token();
        co_await resume_after(350ms); co_await ui;
        wheel(240);
        co_await waitUntil([this]{return m_view.percent()==150;});
        m_playEvents.push_back({Clock::now(),"zoom-150",m_path,m_player.token()});
        wheel(-120);
        co_await waitUntil([this]{return m_view.percent()==125;});
        m_playEvents.push_back({Clock::now(),"zoom-125",m_path,m_player.token()});
        check(m_player.deadline()==wheelDeadline && m_player.token()==wheelToken,"wheel changed the playback clock");
        co_await waitUntil([this]{return m_path.filename()==L"Outside1.png";});
        check(m_view.percent()==100 && m_playEvents[3].event=="expired" && m_playEvents[3].time>=*wheelDeadline,
              "successor did not fit at its original deadline");
        co_await waitHeld();
        wheel(120); co_await waitUntil([this]{return m_view.percent()==125;});
        check(m_player.holding() && !m_player.deadline(),"wheel resumed a terminal hold");
        m_playEvents.push_back({Clock::now(),"zoom-held-125",m_path,m_player.token()});
        pressArrow(-1);
        co_await waitUntil([this]{return m_path.filename()==L"Outside2.png" && m_player.deadline();});
        check(m_view.percent()==100 && *m_player.deadline()-m_playEvents.back().time==1000ms,"left from terminal hold did not start full dwell");
        wheel(120); co_await waitUntil([this]{return m_view.percent()==125;});
        postTestKey(VK_ESCAPE,true);
        co_await waitUntil([this]{return !m_player.active();});
        co_await resume_after(100ms); co_await ui;
        check(m_path.filename()==L"Outside2.png" && m_view.percent()==125 && PlayButton().IsEnabled(),"held Esc lost picture or zoom");
        m_playEvents.push_back({Clock::now(),"escape-to-viewer",m_path,m_player.token()});
        log(0,"wheel-and-resume");
        postTestKey(VK_ESCAPE); co_await waitUntil([this]{return m_path.empty();});
        auto panorama=fixture/L"F-VIEW/Panorama.png";
        co_await open(panorama);
        auto fitWidth=m_decoded.width;
        for (int step=0;step<3;++step) UpdateZoom(1);
        auto twice=std::min(m_view.original().width,album::fit(m_view.original(),TargetPixels(2)).width);
        check(m_view.percent()==200 && twice>fitWidth+1,"panorama zoom fixture");
        co_await waitUntil([&,this]{return m_decoded.width+1>=twice;});
        auto pixels=PhotoImage().Source();
        OpenPhoto(fixture/L"F-VIEW/missing-review.png");
        LayoutPhoto(false);
        check(!PlayButton().IsEnabled(),"play enabled while a new photo is loading");
        co_await waitUntil([this]{return !m_loading;});
        check(PlayButton().IsEnabled() && ErrorBar().IsOpen() && m_view.percent()==200 &&
              m_path==panorama && PhotoImage().Source()==pixels,"failed open disabled playback or replaced the photo");

        // Hold the real settings lock until both starts have been queued.
        {
            album::FileLock hold(m_catalog->database().parent_path()/L"settings.lock");
            StartPlayback(1000);
            StopPlayback();
            StartPlayback(2500);
        }
        co_await waitUntil([this]{return m_player.deadline().has_value();});
        StopPlayback();
        co_await resume_background();
        auto persisted=m_catalog->settings().durationMs;
        co_await ui;
        check(m_settings.durationMs==2500 && persisted==2500,"superseded start replaced the latest duration");

        for(int mode=0;mode<4;++mode)
        {
            if (!m_inLibrary) ShowLibrary(true);
            SortBox().SelectedIndex(mode);
            co_await waitUntil([&,this]{return !m_savingSort && static_cast<int>(m_settings.sort)==mode;});
            co_await showPage(L"行程"); co_await saveView(Shell(),output/("covers-"+std::to_string(mode)+".png"));
            co_await showPage(L"行程\\卷3"); co_await saveView(Shell(),output/("list-"+std::to_string(mode)+".png"));
            auto order=m_page.entries;
            co_await open(root.path/order.front().relative);
            co_await begin(500); co_await waitHeld();
            size_t shown=0;
            for(auto const& e:m_playEvents) if (e.event=="shown") {
                check(shown<order.size() && e.path.filename()==order[shown++].name,"playback diverged from displayed list");
            }
            check(shown==5,"complete playback through all five images"); log(mode,"full"); StopPlayback();
            for(std::string action:{"left","right","focus-left"})
            {
                bool switchFocus=action=="focus-left";
                if (switchFocus && mode!=static_cast<int>(album::Sort::DateAsc)) continue;
                int direction=action=="right" ? 1 : -1;
                auto initial=(mode<2?L"P3.jpg":L"P1.jpg"); co_await open(folder/initial);
                auto index=std::find_if(order.begin(),order.end(),[&](auto const& r){return r.name==initial;})-order.begin();
                co_await begin(2000);
                co_await resume_after(direction<0?1500ms:1900ms); co_await ui;
                check(m_playEvents.size()==1,"first image expired before the arrow");
                // PostMessage success only means queued. Observe the routed key release and
                // the actual target selected by the matching key-down before the old timer fires.
                unsigned releases=0;
                std::optional<PlayEvent> received;
                auto listener=Shell().PreviewKeyUp(auto_revoke,[&](auto&&,Input::KeyRoutedEventArgs const& args) {
                    if (args.Key()!=(direction<0 ? Windows::System::VirtualKey::Left : Windows::System::VirtualKey::Right)) return;
                    ++releases;
                    if (m_player.active()) received=PlayEvent{Clock::now(),"key-up",m_player.target(),m_player.token()};
                });
                if (switchFocus)
                {
                    TemporaryFocus focus;
                    check(GetFocus()==focus.child,"temporary input site did not receive focus");
                    pressArrow(direction);
                }
                else pressArrow(direction);
                co_await waitUntil([this]{return m_playEvents.size()>=4;});
                auto adjacent=index+direction;
                auto const& jump=m_playEvents[2];
                auto const& next=m_playEvents[3];
                auto elapsed=[&](Clock::time_point time) {
                    return std::chrono::duration<double,std::milli>(time-m_playEvents.front().time).count();
                };
                auto before=m_playEvents.front().request;
                keys<<session<<','<<mode<<','<<action<<','<<elapsed(m_playEvents[1].time)<<',';
                if (received) keys<<elapsed(received->time)<<','<<before<<','<<received->request<<','<<to_string(received->path.filename().native());
                else keys<<','<<before<<",,";
                keys<<','<<elapsed(jump.time)<<','<<elapsed(next.time)<<'\n';
                keys.flush();
                check(bool(keys),"could not save key delivery evidence");
                if (releases!=1 || !received || received->request!=before+1 || received->path!=jump.path ||
                    jump.request!=received->request || jump.event!="shown" || jump.path.filename()!=order.at(adjacent).name)
                {
                    log(mode,"failed-"+action);
                    throw hresult_error(E_FAIL,L"Arrow "+to_hstring(action)+L" in sort "+to_hstring(mode)+
                        L", routed releases "+to_hstring(releases)+
                        L". Expected "+hstring(order.at(adjacent).name)+L", observed "+
                        to_hstring(jump.event)+L" "+jump.path.filename().native());
                }
                check(next.path==jump.path && next.time-jump.time>=2000ms,"shortened dwell after manual jump");
                if (static_cast<size_t>(adjacent+1)<order.size()) {
                    check(next.event=="expired","did not resume after manual jump");
                    co_await waitUntil([this]{return m_playEvents.size()>=5;});
                    check(m_playEvents[4].event=="shown" && m_playEvents[4].path.filename()==order.at(adjacent+1).name,
                          "wrong successor after keyboard jump");
                } else check(next.event=="held" && m_player.holding(),"did not hold at last after keyboard jump");
                log(mode,action); StopPlayback();
            }
        }
        ShowLibrary(true); SortBox().SelectedIndex(0);
        co_await waitUntil([this]{return !m_savingSort;});
        co_await open(folder/L"P3.jpg"); co_await begin(2000);
        m_delayedPhoto=m_path.parent_path()/L"P2.jpg";
        co_await resume_after(1900ms); co_await ui; pressArrow(1);
        co_await waitUntil([this]{return m_playEvents.size()>=5;});
        check(m_playEvents[2].event=="shown" && m_playEvents[2].path.filename()==L"P2.jpg" &&
              m_playEvents[2].time-m_playEvents[1].time>=800ms && m_playEvents[3].time-m_playEvents[2].time>=2000ms &&
              m_playEvents[4].path.filename()==L"P1.jpg","late decode shortened real dwell");
        log(0,"slow-right"); StopPlayback();
        co_await open(outside/L"Outside2.png"); co_await begin(500); co_await waitHeld();
        check(m_path.filename()==L"Outside1.png","direct unindexed playback"); log(0,"outside"); StopPlayback();
        co_await open(fitFolder/L"Wide.JPG");
        for(int i=0;i<3;++i) UpdateZoom(1);
        check(m_view.percent()==200,"pre-play zoom");
        co_await begin(1000);
        auto started=m_playEvents.front().time;
        auto originalDeadline=m_player.deadline();
        bool resized=false,refreshed=false;
        std::ofstream frames(output/L"frames.csv",std::ios::binary);
        frames<<"file,ms,photo,width,height\n"<<std::fixed<<std::setprecision(3);
        int i=0;
        while (Clock::now()-started<2400ms) {
            if (!resized && Clock::now()-started>240ms) {
                auto scale=Shell().XamlRoot().RasterizationScale();
                AppWindow().ResizeClient({int(600*scale),int(852*scale)});
                try { co_await waitUntil([this]{return std::abs(Viewport().ActualWidth()-600)<2;}); }
                catch (...) {
                    throw hresult_error(E_FAIL,L"Resize to 600 DIP: client pixels "+to_hstring(AppWindow().ClientSize().Width)+
                        L", scale "+to_hstring(scale)+L", shell "+to_hstring(Shell().ActualWidth())+
                        L", toolbar desired "+to_hstring(ViewerTools().DesiredSize().Width)+L", viewport "+to_hstring(Viewport().ActualWidth()));
                }
                check(m_player.deadline()==originalDeadline,"resize restarted playback clock"); resized=true;
            }
            if (resized && m_player.deadline()==originalDeadline && m_preloadedSource)
            {
                auto fit=TargetPixels(1);
                refreshed=m_preloadedTarget.width==fit.width && m_preloadedTarget.height==fit.height &&
                          m_preloadedPath.filename()==L"Portrait.jpeg";
            }
            auto size=album::fit(m_view.original(),ViewportSize());
            check(m_view.percent()==100 && std::abs(PhotoImage().Width()-size.width)<1 && std::abs(PhotoImage().Height()-size.height)<1,"fit mismatch during playback");
            auto frame="frame-"+std::to_string(i++)+".png";
            frames<<frame<<','<<std::chrono::duration<double,std::milli>(Clock::now()-started).count()<<','
                  <<to_string(m_path.filename().native())<<','<<PhotoImage().Width()<<','<<PhotoImage().Height()<<'\n';
            co_await saveView(Shell(),output/L"frames"/frame);
            co_await resume_after(40ms); co_await ui;
        }
        check(refreshed,"playback did not refresh its successor after resize");
        check(resized && m_player.holding() && m_path.filename()==L"Portrait.jpeg","portrait last frame");
        log(0,"fit-resize");
        co_await saveView(Shell(),output/L"last.png");
        StopPlayback(); co_await begin(500); co_await waitHeld();
        co_await resume_after(1000ms); co_await ui;
        check(m_player.holding() && m_path.filename()==L"Portrait.jpeg","last image advanced during hold");
        log(0,"start-last"); StopPlayback();
        co_await open(root.path/L"行程/卷1/Only.png");
        co_await begin(500); co_await waitHeld();
        co_await resume_after(1000ms); co_await ui;
        check(m_player.holding() && m_path.filename()==L"Only.png" && m_playEvents.size()==2 &&
              m_playEvents.back().event=="held" && m_playEvents.back().time-m_playEvents.front().time>=500ms,
              "single-image album did not retain its image and mode");
        auto peer=Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(StopButton());
        peer.GetPattern(Automation::Peers::PatternInterface::Invoke).as<Automation::Provider::IInvokeProvider>().Invoke();
        co_await waitUntil([this]{return !m_player.active();});
        check(m_path.filename()==L"Only.png","exit button closed the current image");
        m_playEvents.push_back({Clock::now(),"exit-button",m_path,m_player.token()});
        log(0,"single");

        for (std::string action:{"reverse-during-load","escape-during-load","guarded-commands"}) {
            co_await open(folder/L"P3.jpg");
            co_await begin(2000);
            m_delayedPhoto=m_path.parent_path()/L"P2.jpg";
            auto displayed=PhotoImage().Source();
            pressArrow(1);
            co_await waitUntil([this]{ return m_loading; });
            if (action=="reverse-during-load") {
                pressArrow(-1);
                co_await waitUntil([this]{ return m_player.deadline().has_value(); });
            } else if (action=="escape-during-load") {
                postTestKey(VK_ESCAPE);
                co_await waitUntil([this]{return !m_player.active();});
            } else {
                check(!OpenButton().IsEnabled() && !LibraryButton().IsEnabled(),"playback exposed a conflicting command");
                ShowLibrary(true);
                SortBox().SelectedIndex(1);
                OpenPhoto(fitFolder/L"Portrait.jpeg"); SelectFile();
                check(!m_inLibrary && !m_selecting && !m_savingSort && m_settings.sort==album::Sort::NameDesc &&
                      SortBox().SelectedIndex()==0,"playback allowed a conflicting command");
            }
            co_await resume_after(950ms); co_await ui;
            if (action=="guarded-commands") check(m_path.filename()==L"P2.jpg" && m_player.deadline(),"guarded commands interrupted playback");
            else check(m_path.filename()==L"P3.jpg" && PhotoImage().Source()==displayed && !m_loading,"a superseded decode changed the visible photo");
            check(m_player.active()==(action!="escape-during-load"),"unexpected player state after interruption");
            m_playEvents.push_back({Clock::now(),"verified",m_path,m_player.token()});
            log(0,action);
            StopPlayback();
        }
        SortBox().SelectedIndex(0);
        co_await waitUntil([this]{ return !m_savingSort && m_settings.sort==album::Sort::NameDesc; });

        // Work on copies. Move the next file only after its WinUI bitmap is already cached.
        auto copied=output/L"unavailable-input";
        co_await resume_background();
        fs::create_directory(copied);
        for (auto name:{L"P3.jpg",L"P2.jpg",L"P1.jpg"}) fs::copy_file(folder/name,copied/name);
        co_await ui;
        for (bool allMissing:{false,true}) {
            co_await open(copied/L"P3.jpg");
            co_await begin(2000);
            co_await waitUntil([this]{ return m_preloadedSource && m_preloadedPath.filename()==L"P2.jpg"; });
            auto displayed=PhotoImage().Source();
            co_await resume_background();
            fs::rename(copied/L"P2.jpg",copied/L"P2.off");
            if (allMissing) fs::rename(copied/L"P1.jpg",copied/L"P1.off");
            co_await ui;
            pressArrow(1);
            co_await waitHeld();
            if (allMissing) {
                check(m_path.filename()==L"P3.jpg" && PhotoImage().Source()==displayed && ErrorBar().IsOpen(),
                      "missing successors did not retain the last image and show an error");
                m_playEvents.push_back({Clock::now(),"held-error",m_path,m_player.token()});
            } else {
                check(m_path.filename()==L"P1.jpg" && !ErrorBar().IsOpen(),"missing cached file was not skipped");
            }
            check(std::none_of(m_playEvents.begin(),m_playEvents.end(),[](auto const& event) {
                return event.event=="shown" && event.path.filename()==L"P2.jpg";
            }),"displayed cached pixels after the original disappeared");
            log(0,allMissing ? "all-successors-missing" : "cached-file-missing");
            StopPlayback();
            co_await resume_background();
            fs::rename(copied/L"P2.off",copied/L"P2.jpg");
            if (allMissing) fs::rename(copied/L"P1.off",copied/L"P1.jpg");
            co_await ui;
        }
    }
}
