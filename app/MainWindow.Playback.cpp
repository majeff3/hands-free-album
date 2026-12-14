#include "pch.h"
#include "MainWindow.xaml.h"
#include <utility>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using Clock=album::Playback::Clock;

namespace winrt::HandsFreeAlbum::implementation
{
    void MainWindow::SetupPlayback()
    {
        auto showValue=[this] {
            DurationLabel().Text(Seconds(DurationSlider().Value()));
        };
        DurationSlider().ValueChanged([showValue](auto&&,auto&&){showValue();});
        PlaybackFlyout().Opening([this,showValue](auto&&,auto&&){
            DurationSlider().Value(m_settings.playbackDefaultMs()/1000.0);
            showValue();
        });
        CancelPlayButton().Click([this](auto&&,auto&&){PlaybackFlyout().Hide();});
        StartButton().Click([this](auto&&,auto&&){
            auto milliseconds=static_cast<int>(std::lround(DurationSlider().Value()*2))*500;
            PlaybackFlyout().Hide();
            StartPlayback(milliseconds);
        });
        StopButton().Click([this](auto&&,auto&&){StopPlayback();});
        SortBox().SelectionChanged([this](auto&&,auto&&){
            auto index=SortBox().SelectedIndex();
            if (m_catalogReady && !m_savingSort && index>=0 && index!=static_cast<int>(m_settings.sort))
                ChangeSort(static_cast<album::Sort>(index));
        });
    }

    fire_and_forget MainWindow::ChangeSort(album::Sort mode)
    {
        auto life=get_strong();
        if (m_player.active() || m_preparing)
        {
            SortBox().SelectedIndex(static_cast<int>(m_settings.sort));
            co_return;
        }
        ResetPhotoNavigation();
        m_libraryWheelDelta=0;
        m_savingSort=true;
        UpdatePlayControls();
        SortBox().IsEnabled(false);
        auto previous=m_settings.sort;
        apartment_context ui;
        hstring error;
        co_await resume_background();
        try { m_catalog->setSort(mode); }
        catch (...) {error=to_message();}
        co_await ui;
        if (m_closed) co_return;
        if (error.empty()) {
            m_settings.sort=mode;
            m_pages.assign(1,std::nullopt);
            if (m_inLibrary) Browse();
        }
        else {
            SortBox().SelectedIndex(static_cast<int>(previous));
            ShowError(L"無法儲存排序設定",error);
        }
        m_savingSort=false;
        UpdatePlayControls();
        SortBox().IsEnabled(true);
        PrepareNextPhoto();
    }

    void MainWindow::UpdatePlayControls()
    {
        bool running=m_player.active() || m_preparing;
        SettingsButton().IsEnabled(m_catalogReady && !running && !m_changingRoots && !m_savingSort);
        LibraryButton().IsEnabled(m_catalogReady && !running);
        OpenButton().IsEnabled(!running);
        PlayButton().Visibility(running ? Visibility::Collapsed : Visibility::Visible);
        StopButton().Visibility(running ? Visibility::Visible : Visibility::Collapsed);
        PlayButton().IsEnabled(m_catalogReady && !m_savingSort && !m_path.empty() && !m_loading);
    }

    fire_and_forget MainWindow::StartPlayback(int milliseconds)
    {
        auto life=get_strong();
        if (m_preparing || m_player.active() || m_path.empty() || m_loading || m_savingSort || !m_catalogReady || m_inLibrary || m_closed) co_return;
        auto path=m_path;
        auto root=m_photoOrigin.rootId;
        auto mode=m_settings.sort;
        auto token=m_player.token();
        ResetPhotoNavigation(true);
        m_durationSave.request_stop();
        m_durationSave=std::stop_source{};
        auto preference=m_durationSave.get_token();
        m_preparing=true;
        m_detailStop.request_stop(); ++m_qualityTicket; m_detailTimer.Stop();
        UpdatePlayControls();
        album::Playlist list;
        hstring error;
        apartment_context ui;
        co_await resume_background();
        try { m_catalog->setDuration(milliseconds,preference); }
        catch (...) {error=to_message();}
        co_await ui;
        if (m_closed || preference.stop_requested()) co_return;
        if (error.empty()) m_settings.durationMs=milliseconds;
        if (token!=m_player.token()) co_return;
        if (error.empty())
        {
            co_await resume_background();
            try { list=m_catalog->playlist(path,mode,root); }
            catch (...) {error=to_message();}
            co_await ui;
            if (m_closed || token!=m_player.token()) co_return;
        }
        m_preparing=false;
        if (!error.empty()) { m_pendingDirections.clear(); UpdatePlayControls(); ShowError(L"無法開始播放",error); co_return; }
        m_player.start(std::move(list),milliseconds);
        for (auto direction:m_pendingDirections) m_player.move(direction);
        m_pendingDirections.clear();
        token=m_player.token();
        ErrorBar().IsOpen(false);
        bool resized=m_view.percent()!=100;
        m_view.reset();
        LayoutPhoto(true);
        Scroller().Focus(FocusState::Programmatic);
        if (!m_player.targetIsDisplayed()) DisplayTarget();
        else if (resized)
        {
            m_render=CompositionTarget::Rendering([weak=get_weak(),token](auto&&,auto&&){
                if (auto self=weak.get(); self && self->m_player.accepts(token))
                {
                    self->CancelPlaybackWait(); self->PlaybackShown(token);
                }
            });
        }
        else PlaybackShown(token);
    }

    void MainWindow::CancelPlaybackWait()
    {
        if (m_playTimer) {m_playTimer.Stop(); m_playTimer=nullptr;}
        if (m_render) { CompositionTarget::Rendering(*m_render); m_render.reset(); }
    }

    void MainWindow::StopPlayback()
    {
        CancelPlaybackWait();
        ResetPhotoNavigation();
        m_player.stop(); m_preparing=false;
        m_view.begin(); m_openStop.request_stop(); m_loading=false;
        if (!m_closed)
        {
            UpdatePlayControls();
            LayoutPhoto(false);
            Scroller().Focus(FocusState::Programmatic);
            PrepareNextPhoto();
        }
    }

    void MainWindow::DisplayTarget()
    {
        CancelPlaybackWait();
        m_view.begin(); m_openStop.request_stop(); m_loading=false;
        m_preloadStop.request_stop();
        if (m_player.targetIsDisplayed()) { ErrorBar().IsOpen(false); PlaybackShown(m_player.token()); }
        else LoadPhoto(m_player.target(),m_player.token());
    }

    void MainWindow::MovePlayback(int direction)
    {
        if (!m_player.active()) return;
        m_player.move(direction);
        DisplayTarget();
    }

    void MainWindow::PlaybackShown(album::Playback::Token token)
    {
        auto now=Clock::now();
        if (!m_player.shown(token,now)) return;
#ifdef ALBUM_DESKTOP_TESTS
        m_playEvents.push_back({now,"shown",m_path,token});
#endif
        ArmTimer(token);
        Preload(m_player.successor(),token);
    }

    void MainWindow::ArmTimer(album::Playback::Token token)
    {
        auto remaining=*m_player.deadline()-Clock::now();
        m_playTimer=DispatcherQueue().CreateTimer();
        m_playTimer.IsRepeating(false);
        m_playTimer.Interval(std::max(Windows::Foundation::TimeSpan{1},std::chrono::ceil<Windows::Foundation::TimeSpan>(remaining)));
        m_playTimer.Tick([weak=get_weak(),token](auto&&,auto&&){
            auto self=weak.get();
            if (!self || !self->m_player.accepts(token)) return;
            auto now=Clock::now();
            if (!self->m_player.expired(token,now)) { self->ArmTimer(token); return; }
#ifdef ALBUM_DESKTOP_TESTS
            self->m_playEvents.push_back({now,self->m_player.holding() ? "held" : "expired",self->m_path,token});
#endif
            if (self->m_player.holding()) self->CancelPlaybackWait();
            else self->DisplayTarget();
        });
        m_playTimer.Start();
    }

    void MainWindow::ClearPreload()
    {
        m_preloadStop.request_stop();
        m_preloadedTarget={};
        m_preloadedPath.clear(); m_preloaded={}; m_preloadedSource=nullptr;
    }

    fire_and_forget MainWindow::Preload(std::filesystem::path path,album::Playback::Token token)
    {
        auto life=get_strong();
        auto size=TargetPixels(1);
        if (m_preloadedSource && path==m_preloadedPath &&
            size.width==m_preloadedTarget.width && size.height==m_preloadedTarget.height) co_return;
        ClearPreload();
        if (path.empty()) co_return;
        // Track the target while decoding as well as after the image is ready.
        m_preloadedTarget=size;
        m_preloadStop=std::stop_source{};
        auto stop=m_preloadStop.get_token();
        album::DecodedPhoto next;
        std::filesystem::file_time_type fileTime{};
        std::uintmax_t bytes{};
        apartment_context ui;
        co_await resume_background();
        try
        {
            fileTime=std::filesystem::last_write_time(path);
            bytes=std::filesystem::file_size(path);
            next=album::decodePhoto(path,size,stop);
        }
        catch (...) { /* A foreground request can retry an unavailable successor. */ }
        co_await ui;
        if (!next.bitmap || stop.stop_requested() || (token && !m_player.accepts(token))) co_return;
        try
        {
            SoftwareBitmapSource source;
            co_await source.SetBitmapAsync(next.bitmap);
            if (stop.stop_requested() || (token && !m_player.accepts(token))) co_return;
            m_preloadedPath=std::move(path); m_preloaded=std::move(next); m_preloadedSource=source;
            m_preloadedTime=fileTime;
            m_preloadedBytes=bytes;
        }
        catch (...) { /* The foreground request retries if preloading fails. */ }
    }

    void MainWindow::PlaybackFailed(album::Playback::Token token,hstring const& reason)
    {
        if (!m_player.accepts(token)) return;
        m_player.failed(token);
        if (m_player.holding()) { CancelPlaybackWait(); ShowError(L"此方向沒有可顯示的圖片",reason); }
        else DisplayTarget();
    }
}
