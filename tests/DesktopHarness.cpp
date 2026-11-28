// Compiled only in the desktop verification build. Each launch exercises the real window and a prepared test catalog.
#include "pch.h"
#include "DesktopEnvironment.h"
#include "MainWindow.xaml.h"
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
    fire_and_forget MainWindow::RunDesktopTests()
    {
        auto life=get_strong();
        auto output=testVariable(L"HFA_UI_RESULT");
        if (output.empty()) co_return;
        std::ofstream report(std::filesystem::path(output),std::ios::binary);
        try
        {
            auto cases=testVariable(L"HFA_UI_CASES");
            if (!cases.empty()) {
                co_await VerifyDesktopPlayback(cases,std::filesystem::path(output).parent_path());
                report<<"PASS desktop playback cases\n"; report.close(); Close(); co_return;
            }
            auto arg=testVariable(L"HFA_UI_ROUND");
            int round=arg.empty()?1:std::stoi(arg);
            expect(!m_settings.roots.empty(),"test root missing");
            auto root=m_settings.roots.front();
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
            auto start=Clock::now(); Navigate(root);
            co_await until([this]{
                if (!Tiles().IsEnabled() || Tiles().Items().Size()!=12) return false;
                for(auto const& item:Tiles().Items())
                {
                    auto grid=item.as<StackPanel>().Children().GetAt(0).as<Grid>();
                    auto image=grid.Children().GetAt(0).try_as<Image>();
                    if (!image || !image.Source()) return false;
                }
                return true;
            });
            co_await drawn(); double covers=ms(start);
            auto coverDirs=album::SourceCounters::directories.load(),coverFiles=album::SourceCounters::originals.load();
            wchar_t albumName[16]{}; swprintf_s(albumName,L"A%03d",round);
            std::filesystem::path folder(albumName);
            while (std::none_of(m_page.entries.begin(),m_page.entries.end(),[&](auto const& r){return r.relative==folder;}))
            {
                expect(m_page.next.has_value(),"album absent");
                m_pages.push_back(m_page.next); Browse(); co_await until([this]{return Tiles().IsEnabled();});
            }
            start=Clock::now(); Navigate(root,folder);
            co_await until([this]{return Tiles().IsEnabled() && m_page.album && Tiles().Items().Size()==50;});
            double list=ms(start);
            auto listDirs=album::SourceCounters::directories.load(),listFiles=album::SourceCounters::originals.load();
            auto page1=m_page.entries;
            expect(m_page.next.has_value(),"second image page absent");
            ViewerButton().Focus(FocusState::Programmatic);
            postTestKey(VK_RIGHT);
            co_await until([this]{return m_pages.size()==2 && Tiles().IsEnabled();});
            auto firstOnSecond=m_page.entries.front().relative;
            std::set<std::filesystem::path> paths;
            for(auto const& r:page1) paths.insert(r.relative);
            for(auto const& r:m_page.entries) paths.insert(r.relative);
            expect(paths.size()==100,"missing or repeated image in keyset pages");
            auto locate=[&]{return std::find_if(m_page.entries.begin(),m_page.entries.end(),[](auto const& r){return r.name==L"P050.jpg";});};
            if(locate()==m_page.entries.end()) {
                postTestKey(VK_LEFT);
                co_await until([this]{return m_pages.size()==1 && Tiles().IsEnabled();});
            }
            auto it=locate();
            expect(it!=m_page.entries.end(),"P050 absent");
            auto path=root.path/it->relative;
            auto item=Tiles().Items().GetAt(uint32_t(it-m_page.entries.begin()));
            Tiles().ScrollIntoView(item);
            co_await until([item]{auto image=item.as<StackPanel>().Children().GetAt(0).as<Grid>().Children().GetAt(0).as<Image>();return bool(image.Source());});
            start=Clock::now(); ShowLibrary(false); OpenPhoto(path);
            co_await until([&]{return m_path==path && PhotoImage().Source();}); co_await drawn();
            double photo=ms(start);
            auto photoDirs=album::SourceCounters::directories.load(),photoFiles=album::SourceCounters::originals.load();
            if (round==1)
            {
                ShowLibrary(true);
                co_await until([this]{return Tiles().IsEnabled();});
                ViewerButton().Focus(FocusState::Programmatic);
                if (m_pages.size()==1) {
                    postTestKey(VK_RIGHT);
                    co_await until([this]{return m_pages.size()==2 && Tiles().IsEnabled();});
                }
                ShowLibrary(false); OpenPhoto(root.path/firstOnSecond,root.id);
                co_await until([&]{return !m_loading && m_path==root.path/firstOnSecond;});
                postTestKey(VK_LEFT);
                co_await until([&]{return m_path==root.path/page1.back().relative;});
                postTestKey(VK_RIGHT);
                co_await until([&]{return m_path==root.path/firstOnSecond;});
                ShowLibrary(true); Navigate(root);
                co_await until([this]{return Tiles().IsEnabled() && !m_page.album;});
                ShowLibrary(false);
                postTestKey(VK_ESCAPE);
                co_await until([this]{return m_inLibrary && Tiles().IsEnabled();});
                expect(m_path.empty() && m_pages.size()==2 && m_page.entries.front().relative==firstOnSecond,"Esc lost the original album page");
                postTestKey(VK_LEFT);
                co_await until([this]{return m_pages.size()==1 && Tiles().IsEnabled();});
            }
            report<<"round,covers_ms,list_ms,photo_ms,start_dirs,start_files,covers_dirs,covers_files,list_dirs,list_files,photo_dirs,photo_files\n"
                  <<round<<','<<std::fixed<<std::setprecision(3)<<covers<<','<<list<<','<<photo<<','<<startupDirs<<','<<startupFiles
                  <<','<<coverDirs<<','<<coverFiles<<','<<listDirs<<','<<listFiles<<','<<photoDirs<<','<<photoFiles<<"\n";
            expect(!startupDirs && !startupFiles && !coverDirs && !coverFiles && !listDirs && !listFiles && !photoDirs && photoFiles==1,"unexpected source I/O");
        }
        catch(hresult_error const& e) { report<<"ERROR "<<to_string(e.message())<<"\n"; }
        catch(std::exception const& e) { report<<"ERROR "<<e.what()<<"\n"; }
        report.close();
        Close();
    }
}
