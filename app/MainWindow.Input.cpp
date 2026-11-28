#include "pch.h"
#include "MainWindow.xaml.h"
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Windows.System.h>
#include <utility>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using Windows::System::VirtualKey;

namespace winrt::HandsFreeAlbum::implementation
{
    void MainWindow::SetupShortcuts()
    {
        Shell().PreviewKeyDown([this](auto&&,Input::KeyRoutedEventArgs const& args) {
            if (m_closed || m_selecting || (m_inLibrary && m_changingRoots)) return;
            if (!m_player.active() && !m_preparing && (PlaybackFlyout().IsOpen() || SortBox().IsDropDownOpen())) return;
            const auto key=args.Key();
            if (key==VirtualKey::Escape)
            {
                if (m_inLibrary || (m_path.empty() && !m_loading && !m_openFromAlbum)) return;
                args.Handled(true);
                if (args.KeyStatus().WasKeyDown) return;
                if (m_player.active() || m_preparing) StopPlayback();
                else ClosePhoto();
                return;
            }
            if (key!=VirtualKey::Left && key!=VirtualKey::Right) return;
            const int direction=key==VirtualKey::Left ? -1 : 1;
            if (m_inLibrary) TurnLibraryPage(direction);
            else if (m_player.active()) MovePlayback(direction);
            else if (m_preparing) m_pendingDirections.push_back(direction);
            else if (!m_path.empty()) MovePhoto(direction);
            else return;
            args.Handled(true);
        });

        Surface().PointerWheelChanged([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (m_closed || m_inLibrary || m_path.empty()) return;
            auto properties=args.GetCurrentPoint(Surface()).Properties();
            if (properties.IsHorizontalMouseWheel()) return;
            m_wheelRemainder+=properties.MouseWheelDelta();
            int steps=m_wheelRemainder/WHEEL_DELTA;
            m_wheelRemainder%=WHEEL_DELTA;
            if (steps) UpdateZoom(steps);
            args.Handled(true);
        });
    }

    void MainWindow::TurnLibraryPage(int direction)
    {
        if (!m_inLibrary) return;
        if (direction>0 && NextPage().IsEnabled() && m_page.next) m_pages.push_back(m_page.next);
        else if (direction<0 && PrevPage().IsEnabled() && m_pages.size()>1) m_pages.pop_back();
        else return;
        Browse();
    }

    void MainWindow::ResetPhotoNavigation()
    {
        ++m_listRevision;
        m_manualList={};
        m_manualDisplayed=0;
        m_pendingDirections.clear();
    }

    void MainWindow::ClosePhoto()
    {
        auto origin=std::exchange(m_photoOrigin,{});
        bool openingAlbum=std::exchange(m_openFromAlbum,false);
        ResetPhotoNavigation();
        m_view.clear();
        m_openStop.request_stop();
        m_detailStop.request_stop();
        m_detailTimer.Stop();
        ++m_qualityTicket;
        m_loading=false;
        m_wheelRemainder=0;
        m_path.clear();
        m_decoded={};
        PhotoImage().Source(nullptr);
        PhotoImage().Width(0); PhotoImage().Height(0);
        Surface().Width(0); Surface().Height(0);
        Automation::AutomationProperties::SetName(PhotoImage(),L"");
        FileLabel().Text(L""); ZoomLabel().Text(L"");
        EmptyView().Visibility(Visibility::Visible);
        ErrorBar().IsOpen(false);
        FitButton().IsEnabled(false); PlusButton().IsEnabled(false); MinusButton().IsEnabled(false);
        UpdatePlayControls();
        if (openingAlbum || !origin.rootId.empty())
        {
            if (!openingAlbum) RestorePhotoPage(std::move(origin));
            ShowLibrary(true);
            ViewerButton().Focus(FocusState::Programmatic);
        }
        else OpenButton().Focus(FocusState::Programmatic);
    }

    fire_and_forget MainWindow::MovePhoto(int direction)
    {
        auto life=get_strong();
        if (m_manualList.paths.empty())
        {
            if (m_loading) co_return;
            m_pendingDirections.push_back(direction);
            if (m_savingSort || m_pendingDirections.size()>1) co_return;
            auto revision=m_listRevision;
            auto catalog=m_catalogReady ? m_catalog : nullptr;
            auto path=m_path;
            auto root=m_photoOrigin.rootId;
            auto sort=m_settings.sort;
            album::Playlist list;
            hstring error;
            apartment_context ui;
            co_await resume_background();
            try { list=catalog ? catalog->playlist(path,sort,root) : album::folderPlaylist(path,sort); }
            catch (...) { error=to_message(); }
            co_await ui;
            if (m_closed || revision!=m_listRevision) co_return;
            auto directions=std::exchange(m_pendingDirections,{});
            if (!error.empty()) { ShowError(L"無法讀取相冊圖片",error); co_return; }
            m_manualDisplayed=list.current;
            for (auto step:directions) list.move(step);
            m_manualList=std::move(list);
        }
        else
        {
            auto& target=m_manualList.current;
            if (!m_loading)
            {
                // Continue past a failed read, or reverse from the photo still on screen.
                target=direction<0 ? std::min(target,m_manualDisplayed) : std::max(target,m_manualDisplayed);
            }
            if (!m_manualList.move(direction) && target!=m_manualDisplayed) co_return;
        }

        if (m_manualList.current!=m_manualDisplayed) LoadPhoto(m_manualList.paths[m_manualList.current],0);
        else
        {
            ErrorBar().IsOpen(false);
            if (m_loading)
            {
                m_view.begin();
                m_openStop.request_stop();
                m_loading=false;
                LayoutPhoto(false);
            }
        }
    }
}
