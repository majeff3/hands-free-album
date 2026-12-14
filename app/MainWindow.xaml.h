#pragma once
#include "MainWindow.g.h"
#include "ImageLoader.h"
#include "Catalog.h"
#include "LibraryHistory.h"
#include "Playback.h"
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
        using AlbumLocation=album::LibraryLocation;
        AlbumLocation m_photoOrigin;
        bool m_openFromAlbum{};
        void OpenPhoto(std::filesystem::path path, std::string rootId = {});
        winrt::fire_and_forget LoadPhoto(std::filesystem::path path, album::Playback::Token playbackToken,
                                        std::optional<AlbumLocation> newOrigin = std::nullopt);
        void RestoreLocation(AlbumLocation origin);
        void SetupShortcuts();
        static LRESULT CALLBACK NavigationMessage(HWND window,UINT message,WPARAM wParam,LPARAM lParam,
                                                  UINT_PTR subclass,DWORD_PTR data);
        void NavigatePhoto(int direction);
        void ShowEdgeHint(int direction);
        void EndPhotoGesture();
        Microsoft::UI::Xaml::Input::Pointer m_photoPointer{nullptr};
        album::PhotoGesture m_gesture;
        int m_hoverEdge{};
        double m_panX{}, m_panY{};
        void ClosePhoto();
        void ResetPhotoNavigation(bool keepPreload=false);
        void ClearPreload();
        winrt::fire_and_forget PrepareNextPhoto();
        bool TurnLibraryPage(int direction);
        void TurnWheelPage();
        void MovePhoto(int direction);
        album::Playlist m_manualList;
        bool m_listLoading{};
        size_t m_manualDisplayed{};
        std::vector<int> m_pendingDirections;
        std::uint64_t m_listRevision{};
        int m_wheelRemainder{};
        int m_libraryWheelDelta{};
        winrt::fire_and_forget Refine();
        album::Size ViewportSize();
        album::Size TargetPixels(double zoom);
        void LayoutPhoto(bool center);
        void UpdateZoom(int direction);
        void ShowError(winrt::hstring const& title, winrt::hstring const& message);
        winrt::hstring Local(std::wstring_view text) const;
        winrt::hstring Seconds(double value) const;
        void ApplyLanguage();
        void ApplyTheme(album::Theme theme);
        void SetupSettings();
        winrt::fire_and_forget OpenSettings();
        void CloseSettings();
        void AddPathRow(std::string const& id, std::filesystem::path const& path);
        winrt::fire_and_forget ChoosePath(Microsoft::UI::Xaml::Controls::TextBox field);
        winrt::fire_and_forget SaveSettingsPage();
        void EnableSettingsFields(bool enabled);
        album::Settings m_settingsBaseline;
        bool m_inSettings{}, m_settingsBusy{};
        album::Playback m_player;
        bool m_preparing{},m_savingSort{},m_catalogReady{};
        std::stop_source m_durationSave;
        std::stop_source m_preloadStop;
        std::filesystem::path m_preloadedPath;
        std::filesystem::file_time_type m_preloadedTime{};
        std::uintmax_t m_preloadedBytes{};
        album::Size m_preloadedTarget{};
        album::DecodedPhoto m_preloaded;
        Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource m_preloadedSource{nullptr};
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_playTimer{nullptr};
        std::optional<winrt::event_token> m_render;
        void SetupPlayback();
        winrt::fire_and_forget ChangeSort(album::Sort mode);
        winrt::fire_and_forget StartPlayback(int milliseconds);
        void StopPlayback();
        void CancelPlaybackWait();
        void DisplayTarget();
        void MovePlayback(int direction);
        void PlaybackShown(album::Playback::Token token);
        void ArmTimer(album::Playback::Token token);
        void PlaybackFailed(album::Playback::Token token,winrt::hstring const& reason);
        void UpdatePlayControls();
        winrt::fire_and_forget Preload(std::filesystem::path path,album::Playback::Token token);
        std::shared_ptr<album::Catalog> m_catalog;
        album::Settings m_settings;
        std::optional<album::Root> m_root;
        std::filesystem::path m_folder;
        std::vector<std::filesystem::path> m_ancestors, m_children;
        std::stop_source m_childStop;
        int m_coverCapacity{album::CoverLayout::defaultPerPage};
        int m_imageCapacity{1};
        bool m_resizeQueued{};
        Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> m_breadcrumbs{
            winrt::single_threaded_observable_vector<Windows::Foundation::IInspectable>()};
        album::Page m_page;
        std::vector<std::optional<album::Cursor>> m_pages;
        struct ScanJob { std::filesystem::path path; std::stop_source cancel; };
        std::map<std::string,ScanJob> m_scans;
        std::map<std::string,winrt::hstring> m_scanErrors;
        std::uint64_t m_navigation{};
        bool m_inLibrary{}, m_changingRoots{}, m_legacyIndex{};
        struct TileThumbnail
        {
            Microsoft::UI::Xaml::Controls::Image image{nullptr};
            bool finished{};
        };
        std::vector<TileThumbnail> m_thumbnails;
        std::optional<int> m_loadingThumb;
        unsigned m_thumbnailJobs{};
        std::stop_source m_thumbStop, m_pageStop;
        void SetupLibrary();
        enum class AlbumCommand { Properties, Delete, Undo, Redo };
        struct AlbumEdit
        {
            album::Root root;
            std::filesystem::path relative;
            std::string fileId, parentId;
            album::Bytes binItem;
        };
        std::vector<AlbumEdit> m_undoAlbums,m_redoAlbums;
        bool m_albumBusy{};
        std::stop_source m_albumEditStop;
        void AttachAlbumMenu(Microsoft::UI::Xaml::Controls::StackPanel const& tile,std::size_t index);
        winrt::fire_and_forget RunAlbumCommand(AlbumCommand command,AlbumEdit edit);
        void RefreshAfterEdit(AlbumEdit const& edit,std::vector<album::Root> const& affected);
#ifdef ALBUM_DESKTOP_TESTS
        struct ThumbnailStart { std::uint64_t revision; int index, first, last; };
        std::vector<ThumbnailStart> m_thumbnailStarts;
        Windows::Foundation::IAsyncAction VerifyThumbnailPriority();
        winrt::fire_and_forget RunDesktopTests();
        struct PlayEvent {
            album::Playback::Clock::time_point time;
            std::string event;
            std::filesystem::path path;
            album::Playback::Token request;
        };
        std::vector<PlayEvent> m_playEvents;
        std::filesystem::path m_delayedPhoto;
        Windows::Foundation::IAsyncAction VerifyDesktopPlayback(std::filesystem::path fixture,std::filesystem::path output);
        Windows::Foundation::IAsyncAction VerifyCoverHandoff(album::Root cold,std::filesystem::path warmPath);
        Windows::Foundation::IAsyncAction VerifyShortcutNavigation(album::Root root,std::filesystem::path output);
#endif
        winrt::fire_and_forget InitializeLibrary();
        void ShowLibrary(bool visible);
        album::LibraryHistory m_history;
        std::optional<bool> m_historyForward;
        AlbumLocation CurrentLocation() const;
        void Navigate(std::optional<album::Root> root,std::filesystem::path folder = {});
        bool MoveLibraryHistory(bool forward);
        void ShowLocation();
        void UpdateBreadcrumb();
        winrt::fire_and_forget LoadLocations();
        int GridCapacity(bool photos);
        double TileRowHeight(int width);
        void QueueGridResize();
        winrt::fire_and_forget Browse();
        winrt::fire_and_forget EditRoots(bool add);
        winrt::fire_and_forget Scan(album::Root root,bool formatsOnly=false);
        void DrawPage();
        void SizeTiles();
        void AddTile(std::size_t index,winrt::hstring const& name,album::Kind kind);
        void ScheduleThumbnails();
        winrt::fire_and_forget LoadThumb(int index,std::uint64_t revision,std::stop_token stop);
    };
}
namespace winrt::HandsFreeAlbum::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}
