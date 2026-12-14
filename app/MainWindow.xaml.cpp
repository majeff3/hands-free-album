#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using namespace Microsoft::Windows::Storage::Pickers;
using namespace std::chrono_literals;

namespace winrt::HandsFreeAlbum::implementation
{
    MainWindow::MainWindow()
    {
        InitializeComponent();
        SetupLibrary();
        SetupPlayback();
        SetupSettings();
        SetupShortcuts();
        // At 100% scaling this leaves an 800 x 600 DIP image area below the toolbar.
        AppWindow().ResizeClient({800, 652});
        OpenButton().Click([this](auto&&, auto&&) { SelectFile(); });
        MinusButton().Click([this](auto&&, auto&&) { UpdateZoom(-1); });
        PlusButton().Click([this](auto&&, auto&&) { UpdateZoom(1); });
        FitButton().Click([this](auto&&, auto&&) { UpdateZoom(0); });
        m_detailTimer = DispatcherQueue().CreateTimer();
        m_detailTimer.IsRepeating(false);
        m_detailTimer.Interval(140ms);
        m_detailTimer.Tick([weak = get_weak()](auto&&, auto&&) { if (auto self = weak.get()) self->Refine(); });
        Viewport().SizeChanged([this](auto&&, auto&&) { LayoutPhoto(false); });
        Closed([this](auto&&, auto&&) {
            EndPhotoGesture();
            m_closed = true;
            m_albumEditStop.request_stop();
            StopPlayback();
            for (auto& job : m_scans) job.second.cancel.request_stop();
            ++m_navigation;
            m_pageStop.request_stop(); m_thumbStop.request_stop(); m_childStop.request_stop();
            m_view.close();
            m_detailTimer.Stop();
            m_openStop.request_stop();
            m_detailStop.request_stop();
            ++m_qualityTicket;
        });
    }

    void MainWindow::ShowError(hstring const& title, hstring const& message)
    {
        ErrorBar().Title(Local(title));
        ErrorBar().Message(Local(message));
        ErrorBar().IsOpen(true);
    }

    fire_and_forget MainWindow::SelectFile()
    {
        auto lifetime = get_strong();
        if (m_selecting || m_closed || m_player.active() || m_preparing) co_return;
        m_selecting = true;
        try
        {
            FileOpenPicker picker(AppWindow().Id());
            for (auto const& type : album::imageTypes) picker.FileTypeFilter().Append(type.extension);
            auto result = co_await picker.PickSingleFileAsync();
            if (result && !m_closed) OpenPhoto(result.Path().c_str());
        }
        catch (hresult_error const& e) { if (!m_closed) ShowError(L"無法開啟檔案選擇器", e.message()); }
        m_selecting = false;
    }

    album::Size MainWindow::ViewportSize() { return {Viewport().ActualWidth(), Viewport().ActualHeight()}; }

    album::Size MainWindow::TargetPixels(double zoom)
    {
        auto size = ViewportSize();
        auto root = Shell().XamlRoot();
        auto scale = zoom * (root ? root.RasterizationScale() : 1.0);
        return {std::max(1.0, size.width * scale), std::max(1.0, size.height * scale)};
    }

    void MainWindow::OpenPhoto(std::filesystem::path path,std::string rootId)
    {
        if (m_closed || m_player.active() || m_preparing) return;
        ResetPhotoNavigation();
        AlbumLocation origin;
        m_openFromAlbum=!rootId.empty();
        if (m_openFromAlbum) origin={std::move(rootId),m_folder,m_settings.sort,m_pages};
        LoadPhoto(std::move(path),0,std::move(origin));
    }

    fire_and_forget MainWindow::LoadPhoto(std::filesystem::path path,album::Playback::Token playbackToken,
                                          std::optional<AlbumLocation> newOrigin)
    {
        auto lifetime = get_strong();
        apartment_context ui;
        path=path.lexically_normal().make_preferred();
        const auto ticket = m_view.begin();
        m_openStop.request_stop();
        m_openStop = std::stop_source{};
        auto stop = m_openStop.get_token();
        m_detailStop.request_stop();
        ++m_qualityTicket;
        m_detailTimer.Stop();
        m_loading = true;
        UpdatePlayControls();
        auto target = TargetPixels(1);
        bool cached=m_preloadedSource && path==m_preloadedPath &&
                    target.width==m_preloadedTarget.width && target.height==m_preloadedTarget.height;
        auto cachedTime=m_preloadedTime;
        auto cachedBytes=m_preloadedBytes;
        album::DecodedPhoto decoded=cached ? m_preloaded : album::DecodedPhoto{};
        SoftwareBitmapSource source=cached ? m_preloadedSource : nullptr;
        ClearPreload();
#ifdef ALBUM_DESKTOP_TESTS
        bool delay=path==m_delayedPhoto;
        if (delay) m_delayedPhoto.clear();
#endif
        hstring error;
        co_await resume_background();
        try
        {
            if (cached) cached=std::filesystem::last_write_time(path)==cachedTime &&
                               std::filesystem::file_size(path)==cachedBytes;
            if (!cached) decoded=album::decodePhoto(path,target,stop);
        }
        catch (hresult_error const& e) { error = album::describeImageError(e); }
        catch (...) { error = to_message(); }
#ifdef ALBUM_DESKTOP_TESTS
        if (delay) co_await resume_after(800ms);
#endif
        co_await ui;
        if (!m_view.current(ticket)) co_return;
        try
        {
            if (error.empty())
            {
                BitmapImage animation{nullptr};
                if (decoded.animatedGif)
                {
                    try
                    {
                        animation=BitmapImage();
                        animation.AutoPlay(true);
                        decoded.animatedGif.Seek(0);
                        co_await animation.SetSourceAsync(decoded.animatedGif);
                        if (animation.PixelWidth()>0 && animation.PixelHeight()>0)
                            decoded.original={double(animation.PixelWidth()),double(animation.PixelHeight())};
                    }
                    catch (hresult_error const&) { animation=nullptr; } // Keep the decoded first frame.
                }
                if (!animation && !cached) { source=SoftwareBitmapSource(); co_await source.SetBitmapAsync(decoded.bitmap); }
                if (!m_view.commit(ticket, decoded.original)) co_return;
                m_path = std::move(path);
                m_wheelRemainder=0;
                m_decoded = {double(decoded.bitmap.PixelWidth()), double(decoded.bitmap.PixelHeight())};
                if (animation) PhotoImage().Source(animation);
                else PhotoImage().Source(source);
                if (playbackToken) m_player.displayed(playbackToken);
                else m_manualDisplayed=m_manualList.current;
                if (newOrigin)
                {
                    m_photoOrigin=std::move(*newOrigin);
                    m_openFromAlbum=false;
                }
                FileLabel().Text(m_path.filename().native());
                Automation::AutomationProperties::SetName(PhotoImage(), m_path.filename().native());
                EmptyView().Visibility(Visibility::Collapsed);
                ErrorBar().IsOpen(false);
                m_loading = false;
                LayoutPhoto(true);
                if (playbackToken)
                {
                    m_render=Media::CompositionTarget::Rendering([weak=get_weak(),playbackToken](auto&&,auto&&) {
                        if (auto self=weak.get(); self && self->m_player.accepts(playbackToken))
                        {
                            self->CancelPlaybackWait();
                            self->PlaybackShown(playbackToken);
                        }
                    });
                }
                else
                {
                    Scroller().Focus(FocusState::Programmatic);
                    PrepareNextPhoto();
                }
                co_return;
            }
        }
        catch (...) { error = to_message(); }
        if (m_view.current(ticket))
        {
            m_loading = false;
            if (playbackToken) PlaybackFailed(playbackToken,error);
            else
            {
                if (!m_path.empty()) m_openFromAlbum=false;
                UpdatePlayControls();
                if (!m_path.empty()) m_detailTimer.Start();
                ShowError(Local(L"無法開啟 ") + hstring(path.filename().native()), error);
            }
        }
    }

    void MainWindow::UpdateZoom(int direction)
    {
        if (m_path.empty() || m_inLibrary) return;
        if (direction) m_view.step(direction);
        else m_view.reset();
        LayoutPhoto(direction == 0);
    }

    void MainWindow::LayoutPhoto(bool center)
    {
        EndPhotoGesture();
        const auto viewport = ViewportSize();
        if (m_path.empty() || viewport.width <= 0 || viewport.height <= 0 || m_closed) return;
        m_detailStop.request_stop();
        ++m_qualityTicket;
        auto scroll = Scroller();
        const auto previousWidth = PhotoImage().Width(), previousHeight = PhotoImage().Height();
        const auto cx = center || !(previousWidth > scroll.ViewportWidth()) ? .5 :
            (scroll.HorizontalOffset() + scroll.ViewportWidth() / 2) / previousWidth;
        const auto cy = center || !(previousHeight > scroll.ViewportHeight()) ? .5 :
            (scroll.VerticalOffset() + scroll.ViewportHeight() / 2) / previousHeight;
        const auto size = m_view.display(viewport);
        Surface().Width(std::max(viewport.width, size.width));
        Surface().Height(std::max(viewport.height, size.height));
        PhotoImage().Width(size.width);
        PhotoImage().Height(size.height);
        scroll.UpdateLayout();
        scroll.ChangeView(std::clamp(cx * size.width - scroll.ViewportWidth() / 2, 0.0, scroll.ScrollableWidth()),
                          std::clamp(cy * size.height - scroll.ViewportHeight() / 2, 0.0, scroll.ScrollableHeight()), nullptr, true);
        ZoomLabel().Text(to_hstring(m_view.percent()) + L"%");
        MinusButton().IsEnabled(m_view.percent() > album::ViewerState::levels.front());
        PlusButton().IsEnabled(m_view.percent() < album::ViewerState::levels.back());
        FitButton().IsEnabled(true);
        UpdatePlayControls();
        if (!m_loading) m_detailTimer.Start();
    }

    fire_and_forget MainWindow::Refine()
    {
        auto lifetime = get_strong();
        if (m_path.empty() || m_loading || m_closed || m_inLibrary) co_return;
        // Reuse the resize debounce. The successor always opens at fit size,
        // so zooming the displayed image must not restart its preload or timer.
        auto fit=TargetPixels(1);
        if (!m_preparing && m_preloadedTarget.width>0 &&
            (fit.width!=m_preloadedTarget.width || fit.height!=m_preloadedTarget.height))
        {
            if (!m_player.active()) PrepareNextPhoto();
            else if (m_player.deadline()) Preload(m_player.successor(),m_player.token());
        }
        auto target = TargetPixels(m_view.percent() / 100.0);
        auto original = m_view.original();
        if (PhotoImage().Source().try_as<BitmapImage>()) co_return;
        auto scale = album::decodeScale(original,target,album::imageFormat(m_path)==album::ImageFormat::Svg);
        if (m_decoded.width == std::max(1L,std::lround(original.width * scale)) &&
            m_decoded.height == std::max(1L,std::lround(original.height * scale))) co_return;
        auto ticket = ++m_qualityTicket;
        auto path = m_path;
        m_detailStop.request_stop();
        m_detailStop = std::stop_source{};
        auto stop = m_detailStop.get_token();
        apartment_context ui;
        album::DecodedPhoto decoded;
        co_await resume_background();
        try { decoded = album::decodePhoto(path, target, stop); }
        catch (...) { /* Keep the current pixels if resampling fails. */ }
        co_await ui;
        if (!decoded.bitmap || m_closed || ticket != m_qualityTicket) co_return;
        try
        {
            SoftwareBitmapSource source;
            co_await source.SetBitmapAsync(decoded.bitmap);
            if (m_closed || ticket != m_qualityTicket) co_return;
            PhotoImage().Source(source);
            m_decoded = {double(decoded.bitmap.PixelWidth()), double(decoded.bitmap.PixelHeight())};
        }
        catch (hresult_error const&) { /* The existing image remains usable when detail loading fails. */ }
    }
}
