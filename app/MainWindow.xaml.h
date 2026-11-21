#pragma once
#include "MainWindow.g.h"
#include "ImageLoader.h"

namespace winrt::HandsFreeAlbum::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
    private:
        album::ViewerState m_view;
        std::filesystem::path m_path;
        album::Size m_decoded{};
        std::uint64_t m_qualityTicket{};
        std::stop_source m_openStop, m_detailStop;
        bool m_loading{}, m_closed{}, m_selecting{};
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_detailTimer{nullptr};
        winrt::fire_and_forget SelectFile();
        winrt::fire_and_forget OpenPhoto(std::filesystem::path path);
        winrt::fire_and_forget Refine();
        album::Size ViewportSize();
        album::Size TargetPixels(double zoom);
        void LayoutPhoto(bool center);
        void UpdateZoom(int direction);
        void ShowError(winrt::hstring const& title, winrt::hstring const& message);
    };
}
namespace winrt::HandsFreeAlbum::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}
