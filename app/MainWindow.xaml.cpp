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
            m_closed = true;
            for (auto& job : m_scans) job.second.request_stop();
            ++m_navigation;
            m_view.close();
            m_detailTimer.Stop();
            m_openStop.request_stop();
            m_detailStop.request_stop();
            ++m_qualityTicket;
        });
    }

    void MainWindow::ShowError(hstring const& title, hstring const& message)
    {
        ErrorBar().Title(title);
        ErrorBar().Message(message);
        ErrorBar().IsOpen(true);
    }

    fire_and_forget MainWindow::SelectFile()
    {
        auto lifetime = get_strong();
        if (m_selecting || m_closed) co_return;
        m_selecting = true;
        try
        {
            FileOpenPicker picker(AppWindow().Id());
            for (auto ext : {L".jpg", L".jpeg", L".png", L".bmp"}) picker.FileTypeFilter().Append(ext);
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

    fire_and_forget MainWindow::OpenPhoto(std::filesystem::path path)
    {
        auto lifetime = get_strong();
        apartment_context ui;
        const auto ticket = m_view.begin();
        m_openStop.request_stop();
        m_openStop = std::stop_source{};
        auto stop = m_openStop.get_token();
        m_detailStop.request_stop();
        ++m_qualityTicket;
        m_detailTimer.Stop();
        m_loading = true;
        auto target = TargetPixels(1);
        album::DecodedPhoto decoded;
        hstring error;
        co_await resume_background();
        try { decoded = album::decodePhoto(path, target, stop); }
        catch (hresult_error const& e) { error = album::describeImageError(e); }
        catch (...) { error = to_message(); }
        co_await ui;
        if (!m_view.current(ticket)) co_return;
        try
        {
            if (error.empty())
            {
                SoftwareBitmapSource source;
                co_await source.SetBitmapAsync(decoded.bitmap);
                if (!m_view.commit(ticket, decoded.original)) co_return;
                m_path = std::move(path);
                m_decoded = {double(decoded.bitmap.PixelWidth()), double(decoded.bitmap.PixelHeight())};
                PhotoImage().Source(source);
                FileLabel().Text(m_path.filename().native());
                Automation::AutomationProperties::SetName(PhotoImage(), m_path.filename().native());
                EmptyView().Visibility(Visibility::Collapsed);
                ErrorBar().IsOpen(false);
                m_loading = false;
                LayoutPhoto(true);
                co_return;
            }
        }
        catch (...) { error = to_message(); }
        if (m_view.current(ticket))
        {
            m_loading = false;
            ShowError(L"無法開啟 " + hstring(path.filename().native()), error);
        }
    }

    void MainWindow::UpdateZoom(int direction)
    {
        if (m_path.empty()) return;
        if (direction) m_view.step(direction);
        else m_view.reset();
        LayoutPhoto(direction == 0);
    }

    void MainWindow::LayoutPhoto(bool center)
    {
        const auto viewport = ViewportSize();
        if (m_path.empty() || viewport.width <= 0 || viewport.height <= 0 || m_closed) return;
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
        if (!m_loading) m_detailTimer.Start();
    }

    fire_and_forget MainWindow::Refine()
    {
        auto lifetime = get_strong();
        if (m_path.empty() || m_loading || m_closed) co_return;
        auto target = TargetPixels(m_view.percent() / 100.0);
        auto wanted = album::fit(m_view.original(), target);
        if (m_decoded.width + 1 >= std::min(m_view.original().width, wanted.width) ||
            m_decoded.height + 1 >= std::min(m_view.original().height, wanted.height)) co_return;
        auto ticket = ++m_qualityTicket;
        auto path = m_path;
        m_detailStop.request_stop();
        m_detailStop = std::stop_source{};
        auto stop = m_detailStop.get_token();
        apartment_context ui;
        album::DecodedPhoto decoded;
        co_await resume_background();
        try { decoded = album::decodePhoto(path, target, stop); }
        catch (...) { /* Keep the current pixels when a higher-resolution read fails. */ }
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
