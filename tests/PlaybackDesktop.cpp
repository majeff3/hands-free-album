#include "pch.h"
#include "MainWindow.xaml.h"
#include "FileLock.h"
#include <fstream>
#include <functional>
#include <iomanip>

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
    IAsyncAction waitUntil(std::function<bool()> ready)
    {
        apartment_context ui;
        auto end=Clock::now()+15s;
        while (!ready()) {
            check(Clock::now()<end,"visual case timed out");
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
        auto end=[this]()->IAsyncAction {co_await waitUntil([this]{return !m_player.active() && !m_preparing;});};
        auto folder=root.path/L"行程/卷3";
        std::ofstream trace(output/L"actions.csv",std::ios::binary);
        trace<<"sort,action,event,file,ms,session,request\n"<<std::fixed<<std::setprecision(3);
        auto log=[&](int mode,std::string action) {
            for(auto const& e:m_playEvents)
                trace<<mode<<','<<action<<','<<e.event<<','<<to_string(e.path.filename().native())<<','
                     <<std::chrono::duration<double,std::milli>(e.time-m_playEvents.front().time).count()<<','
                     <<session<<','<<e.request<<'\n';
            trace.flush();
        };
        auto pressArrow=[this](int direction) {
            // Deliver one complete keystroke to this WinUI process's focused input window.
            HWND focus=GetFocus();
            DWORD owner{};
            check(focus && GetWindowThreadProcessId(focus,&owner) && owner==GetCurrentProcessId(),
                  "desktop playback test window has no keyboard focus");
            UINT key=direction<0 ? VK_LEFT : VK_RIGHT;
            auto scan=MapVirtualKeyW(key,MAPVK_VK_TO_VSC);
            LPARAM down=1 | (scan<<16) | (1u<<24);
            m_playEvents.push_back({Clock::now(),direction<0 ? "key-left" : "key-right",m_path,m_player.token()});
            check(PostMessageW(focus,WM_KEYDOWN,key,down) && PostMessageW(focus,WM_KEYUP,key,down | 0xc0000000u),
                  "could not post arrow to the test window");
        };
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
            co_await begin(500); co_await end();
            size_t shown=0;
            for(auto const& e:m_playEvents) if (e.event=="shown") {
                check(shown<order.size() && e.path.filename()==order[shown++].name,"playback diverged from displayed list");
            }
            check(shown==5,"complete playback through all five images"); log(mode,"full");
            for(int direction:{-1,1})
            {
                auto initial=(mode<2?L"P3.jpg":L"P1.jpg"); co_await open(folder/initial);
                auto index=std::find_if(order.begin(),order.end(),[&](auto const& r){return r.name==initial;})-order.begin();
                co_await begin(2000);
                co_await resume_after(direction<0?1500ms:1900ms); co_await ui;
                check(m_playEvents.size()==1,"first image expired before the arrow");
                pressArrow(direction);
                co_await waitUntil([this]{return m_playEvents.size()>=4;});
                auto adjacent=index+direction;
                auto const& jump=m_playEvents[2];
                auto const& next=m_playEvents[3];
                check(jump.event=="shown" && jump.path.filename()==order.at(adjacent).name,"wrong adjacent image on desktop");
                check(next.path==jump.path && next.time-jump.time>=2000ms,"shortened dwell after manual jump");
                if (static_cast<size_t>(adjacent+1)<order.size()) {
                    check(next.event=="expired","did not resume after manual jump");
                    co_await waitUntil([this]{return m_playEvents.size()>=5;});
                    check(m_playEvents[4].event=="shown" && m_playEvents[4].path.filename()==order.at(adjacent+1).name,
                          "wrong successor after keyboard jump");
                } else check(next.event=="end" && !m_player.active(),"did not stop at last after keyboard jump");
                log(mode,direction<0?"left":"right"); StopPlayback();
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
        co_await open(fixture/L"庫外/Outside2.png"); co_await begin(500); co_await end();
        check(m_path.filename()==L"Outside1.png","direct unindexed playback"); log(0,"outside");
        co_await open(fitFolder/L"Wide.JPG");
        for(int i=0;i<3;++i) UpdateZoom(1);
        check(m_view.percent()==200,"pre-play zoom");
        co_await begin(1000);
        auto started=m_playEvents.front().time;
        auto originalDeadline=m_player.deadline();
        bool resized=false;
        std::ofstream frames(output/L"frames.csv",std::ios::binary);
        frames<<"file,ms,photo,width,height\n"<<std::fixed<<std::setprecision(3);
        int i=0;
        while (Clock::now()-started<2400ms) {
            if (!resized && Clock::now()-started>240ms) {
                auto scale=Shell().XamlRoot().RasterizationScale();
                AppWindow().ResizeClient({int(600*scale),int(852*scale)});
                co_await waitUntil([this]{return std::abs(Viewport().ActualWidth()-600)<2;});
                check(m_player.deadline()==originalDeadline,"resize restarted playback clock"); resized=true;
            }
            auto size=album::fit(m_view.original(),ViewportSize());
            check(m_view.percent()==100 && std::abs(PhotoImage().Width()-size.width)<1 && std::abs(PhotoImage().Height()-size.height)<1,"fit mismatch during playback");
            auto frame="frame-"+std::to_string(i++)+".png";
            frames<<frame<<','<<std::chrono::duration<double,std::milli>(Clock::now()-started).count()<<','
                  <<to_string(m_path.filename().native())<<','<<PhotoImage().Width()<<','<<PhotoImage().Height()<<'\n';
            co_await saveView(Shell(),output/L"frames"/frame);
            co_await resume_after(40ms); co_await ui;
        }
        check(resized && !m_player.active() && m_path.filename()==L"Portrait.jpeg","portrait last frame");
        log(0,"fit-resize");
        co_await saveView(Shell(),output/L"last.png");
        co_await begin(500); co_await end();
        co_await resume_after(1000ms); co_await ui;
        check(!m_player.active() && m_path.filename()==L"Portrait.jpeg","last image advanced after stop");
        log(0,"start-last");
        co_await open(root.path/L"行程/卷1/Only.png");
        co_await begin(500); co_await end();
        co_await resume_after(1000ms); co_await ui;
        check(!m_player.active() && m_path.filename()==L"Only.png" && m_playEvents.size()==2 &&
              m_playEvents.back().event=="end" && m_playEvents.back().time-m_playEvents.front().time>=500ms,
              "single-image album did not stop and retain its image");
        log(0,"single");

        // The delayed decode must not replace the image after a reversal, stop or page change.
        for (std::string action:{"reverse-during-load","stop-during-load","leave-and-sort"}) {
            co_await open(folder/L"P3.jpg");
            co_await begin(2000);
            m_delayedPhoto=m_path.parent_path()/L"P2.jpg";
            auto displayed=PhotoImage().Source();
            pressArrow(1);
            co_await waitUntil([this]{ return m_loading; });
            if (action=="reverse-during-load") {
                pressArrow(-1);
                co_await waitUntil([this]{ return m_player.deadline().has_value(); });
            } else if (action=="stop-during-load") {
                StopPlayback();
            } else {
                ShowLibrary(true);
                SortBox().SelectedIndex(1);
                co_await waitUntil([this]{ return !m_savingSort && m_settings.sort==album::Sort::NameAsc; });
            }
            co_await resume_after(950ms); co_await ui;
            check(m_path.filename()==L"P3.jpg" && PhotoImage().Source()==displayed && !m_loading,
                  "a superseded decode changed the visible photo");
            check(m_player.active()==(action=="reverse-during-load"),"unexpected player state after interruption");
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
            co_await end();
            if (allMissing) {
                check(m_path.filename()==L"P3.jpg" && PhotoImage().Source()==displayed && ErrorBar().IsOpen(),
                      "missing successors did not retain the last image and show an error");
                m_playEvents.push_back({Clock::now(),"stopped-error",m_path,m_player.token()});
            } else {
                check(m_path.filename()==L"P1.jpg" && !ErrorBar().IsOpen(),"missing cached file was not skipped");
            }
            check(std::none_of(m_playEvents.begin(),m_playEvents.end(),[](auto const& event) {
                return event.event=="shown" && event.path.filename()==L"P2.jpg";
            }),"displayed cached pixels after the original disappeared");
            log(0,allMissing ? "all-successors-missing" : "cached-file-missing");
            co_await resume_background();
            fs::rename(copied/L"P2.off",copied/L"P2.jpg");
            if (allMissing) fs::rename(copied/L"P1.off",copied/L"P1.jpg");
            co_await ui;
        }
    }
}
