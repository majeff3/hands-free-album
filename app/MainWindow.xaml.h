#pragma once
#include "MainWindow.g.h"
#include "ImageLoader.h"
#include "Catalog.h"
#include <map>
#include <memory>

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
        std::shared_ptr<album::Catalog> m_catalog;
        album::Settings m_settings;
        std::optional<album::Root> m_root;
        std::filesystem::path m_folder;
        album::Page m_page;
        std::vector<std::optional<album::Cursor>> m_pages;
        std::map<std::string,std::stop_source> m_scans;
        std::map<std::string,winrt::hstring> m_scanErrors;
        std::uint64_t m_navigation{};
        bool m_inLibrary{}, m_changingRoots{};
        void SetupLibrary();
#ifdef ALBUM_DESKTOP_TESTS
        winrt::fire_and_forget RunDesktopTests();
#endif
        winrt::fire_and_forget InitializeLibrary();
        void ShowLibrary(bool visible);
        void Navigate(std::optional<album::Root> root,std::filesystem::path folder = {});
        winrt::fire_and_forget Browse();
        winrt::fire_and_forget EditRoots(bool add);
        winrt::fire_and_forget Scan(album::Root root);
        void DrawPage();
        void AddTile(std::size_t index,winrt::hstring const& name,album::Kind kind,album::Id count);
        winrt::fire_and_forget LoadThumb(Microsoft::UI::Xaml::Controls::Image image,std::size_t index,std::uint64_t revision);
    };
}
namespace winrt::HandsFreeAlbum::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}
