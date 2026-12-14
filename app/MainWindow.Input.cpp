#include "pch.h"
#include "MainWindow.xaml.h"
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Windows.System.h>
#include <commctrl.h>
#include <utility>
#pragma comment(lib,"comctl32.lib")

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using Microsoft::UI::Input::PointerDeviceType;
using Microsoft::UI::Input::PointerUpdateKind;
using Windows::System::VirtualKey;

namespace winrt::HandsFreeAlbum::implementation
{
    LRESULT CALLBACK MainWindow::NavigationMessage(HWND window,UINT message,WPARAM wParam,LPARAM lParam,
                                                   UINT_PTR subclass,DWORD_PTR data)
    {
        if (message==WM_APPCOMMAND)
        {
            auto command=GET_APPCOMMAND_LPARAM(lParam);
            if ((command==APPCOMMAND_BROWSER_BACKWARD || command==APPCOMMAND_BROWSER_FORWARD) &&
                reinterpret_cast<MainWindow*>(data)->MoveLibraryHistory(command==APPCOMMAND_BROWSER_FORWARD)) return TRUE;
        }
        if (message==WM_NCDESTROY) RemoveWindowSubclass(window,NavigationMessage,subclass);
        return DefSubclassProc(window,message,wParam,lParam);
    }

    void MainWindow::SetupShortcuts()
    {
        auto hwnd=Microsoft::UI::GetWindowFromWindowId(AppWindow().Id());
        check_bool(SetWindowSubclass(hwnd,NavigationMessage,1,reinterpret_cast<DWORD_PTR>(this)));
        Closed([hwnd](auto&&,auto&&){ RemoveWindowSubclass(hwnd,NavigationMessage,1); });
        Shell().PreviewKeyDown([this](auto&&,Input::KeyRoutedEventArgs const& args) {
            if (m_inSettings)
            {
                if (args.Key()==VirtualKey::Escape && !m_settingsBusy && !LanguageChoice().IsDropDownOpen() &&
                    !ThemeChoice().IsDropDownOpen())
                {
                    args.Handled(true);
                    if (!args.KeyStatus().WasKeyDown) CloseSettings();
                }
                return;
            }
            if (m_closed || m_selecting || m_albumBusy || (m_inLibrary && m_changingRoots)) return;
            if (!m_player.active() && !m_preparing && (PlaybackFlyout().IsOpen() || LocationFlyout().IsOpen() || SortBox().IsDropDownOpen())) return;
            const auto key=args.Key();
            if (m_inLibrary && (key==VirtualKey::Z || key==VirtualKey::Y) &&
                (GetKeyState(VK_CONTROL)&0x8000) && !((GetKeyState(VK_SHIFT)|GetKeyState(VK_MENU))&0x8000))
            {
                args.Handled(true);
                if (!args.KeyStatus().WasKeyDown)
                    RunAlbumCommand(key==VirtualKey::Z ? AlbumCommand::Undo : AlbumCommand::Redo,{});
                return;
            }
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
            if (m_inLibrary)
            {
                for (auto source=args.OriginalSource().try_as<DependencyObject>();source;source=Media::VisualTreeHelper::GetParent(source))
                    if (source==PathBar()) return;
                TurnLibraryPage(direction);
            }
            else if (!m_path.empty()) NavigatePhoto(direction);
            else return;
            args.Handled(true);
        });

        // XAML delivers mouse input over its content as pointer events. Handle the release
        // once, as Windows does when it translates an unhandled WM_XBUTTONUP to WM_APPCOMMAND.
        auto librarySideRelease=Input::PointerEventHandler([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (args.Pointer().PointerDeviceType()!=PointerDeviceType::Mouse) return;
            auto kind=args.GetCurrentPoint(Shell()).Properties().PointerUpdateKind();
            if (kind!=PointerUpdateKind::XButton1Released && kind!=PointerUpdateKind::XButton2Released) return;
            if (MoveLibraryHistory(kind==PointerUpdateKind::XButton2Released)) args.Handled(true);
        });
        Shell().AddHandler(UIElement::PointerReleasedEvent(),box_value(librarySideRelease),true);

        auto libraryWheel=Input::PointerEventHandler([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (!m_inLibrary || m_inSettings || m_closed || m_changingRoots || m_savingSort || SortBox().IsDropDownOpen() || LocationFlyout().IsOpen()) return;
            auto properties=args.GetCurrentPoint(Workspace()).Properties();
            if (properties.IsHorizontalMouseWheel()) return;
            m_libraryWheelDelta+=properties.MouseWheelDelta();
            args.Handled(true);
            TurnWheelPage();
        });
        Workspace().AddHandler(UIElement::PointerWheelChangedEvent(),box_value(libraryWheel),true);

        Surface().PointerPressed([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            auto pointer=args.Pointer();
            if (m_closed || m_inSettings || m_inLibrary || m_selecting || m_path.empty() || m_photoPointer ||
                pointer.PointerDeviceType()!=PointerDeviceType::Mouse || PlaybackFlyout().IsOpen()) return;
            auto point=args.GetCurrentPoint(Viewport());
            if (point.Properties().PointerUpdateKind()!=PointerUpdateKind::LeftButtonPressed) return;
            auto pos=point.Position();
            auto edge=album::PhotoGesture::edgeAt(ViewportSize(),pos.X,pos.Y);
            auto scroll=Scroller();
            bool canPan=m_view.percent()>100 && (scroll.ScrollableWidth()>0 || scroll.ScrollableHeight()>0);
            if ((!edge && !canPan) || !Surface().CapturePointer(pointer)) return;
            ShowEdgeHint(0);
            m_photoPointer=pointer;
            m_gesture={pos.X,pos.Y,edge};
            m_panX=scroll.HorizontalOffset();
            m_panY=scroll.VerticalOffset();
            args.Handled(true);
        });
        Surface().PointerMoved([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (m_closed || m_inSettings || m_inLibrary || m_path.empty() ||
                args.Pointer().PointerDeviceType()!=PointerDeviceType::Mouse) return;
            // The surface moves as we scroll. Only viewport coordinates stay fixed.
            auto point=args.GetCurrentPoint(Viewport());
            auto pos=point.Position();
            if (!m_photoPointer)
            {
                ShowEdgeHint(point.IsInContact() ? 0 : album::PhotoGesture::edgeAt(ViewportSize(),pos.X,pos.Y));
                return;
            }
            if (args.Pointer().PointerId()!=m_photoPointer.PointerId()) return;
            if (!point.Properties().IsLeftButtonPressed()) { EndPhotoGesture(); return; }
            args.Handled(true);
            m_gesture.move(pos.X,pos.Y);
            if (m_gesture.edge || m_view.percent()<=100) return;
            auto scroll=Scroller();
            scroll.ChangeView(std::clamp(m_panX+m_gesture.startX-pos.X,0.,scroll.ScrollableWidth()),
                              std::clamp(m_panY+m_gesture.startY-pos.Y,0.,scroll.ScrollableHeight()),nullptr,true);
        });
        Surface().PointerExited([this](auto&&,auto&&){ ShowEdgeHint(0); });
        Surface().PointerReleased([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (!m_photoPointer || args.Pointer().PointerId()!=m_photoPointer.PointerId()) return;
            args.Handled(true);
            auto point=args.GetCurrentPoint(Viewport());
            auto pos=point.Position();
            int direction=m_gesture.release(ViewportSize(),pos.X,pos.Y);
            if (direction && point.Properties().PointerUpdateKind()==PointerUpdateKind::LeftButtonReleased)
                NavigatePhoto(direction);
            else EndPhotoGesture();
        });
        Surface().PointerCanceled([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (m_photoPointer && args.Pointer().PointerId()==m_photoPointer.PointerId()) EndPhotoGesture();
        });
        Surface().PointerCaptureLost([this](auto&&,Input::PointerRoutedEventArgs const& args) {
            if (m_photoPointer && args.Pointer().PointerId()==m_photoPointer.PointerId()) m_photoPointer=nullptr;
        });
        Activated([this](auto&&,WindowActivatedEventArgs const& args) {
            if (args.WindowActivationState()==WindowActivationState::Deactivated) EndPhotoGesture();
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

    void MainWindow::NavigatePhoto(int direction)
    {
        EndPhotoGesture();
        if (m_player.active()) MovePlayback(direction);
        else if (m_preparing) m_pendingDirections.push_back(direction);
        else MovePhoto(direction);
    }

    void MainWindow::ShowEdgeHint(int direction)
    {
        if (m_hoverEdge==direction) return;
        m_hoverEdge=direction;
        if (direction)
        {
            EdgeHint().HorizontalAlignment(direction<0 ? HorizontalAlignment::Left : HorizontalAlignment::Right);
            EdgeChevron().Glyph(direction<0 ? L"\uE76B" : L"\uE76C");
        }
        EdgeHint().Visibility(direction ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::EndPhotoGesture()
    {
        ShowEdgeHint(0);
        if (auto pointer=std::exchange(m_photoPointer,nullptr)) Surface().ReleasePointerCapture(pointer);
    }

    void MainWindow::TurnWheelPage()
    {
        if (!m_inLibrary || m_inSettings || m_closed || !Tiles().IsEnabled() || std::abs(m_libraryWheelDelta)<WHEEL_DELTA) return;
        int direction=m_libraryWheelDelta>0 ? -1 : 1;
        m_libraryWheelDelta+=direction*WHEEL_DELTA;
        if (!TurnLibraryPage(direction)) m_libraryWheelDelta=0;
    }

    bool MainWindow::TurnLibraryPage(int direction)
    {
        if (!m_inLibrary) return false;
        if (direction>0 && NextPage().IsEnabled() && m_page.next)
        {
            if (m_page.imageStart) m_pages.back()=m_page.next;
            else m_pages.push_back(m_page.next);
        }
        else if (direction<0 && PrevPage().IsEnabled() && m_page.imageStart)
        {
            auto previous=*m_page.imageStart;
            previous.rank=std::max<album::Id>(0,previous.rank-m_imageCapacity);
            m_pages.back()=std::move(previous);
        }
        else if (direction<0 && PrevPage().IsEnabled() && m_pages.size()>1) m_pages.pop_back();
        else return false;
        Browse();
        return true;
    }

    void MainWindow::ResetPhotoNavigation(bool keepPreload)
    {
        ++m_listRevision;
        m_listLoading=false;
        if (!keepPreload) ClearPreload();
        m_manualList={};
        m_manualDisplayed=0;
        m_pendingDirections.clear();
    }

    void MainWindow::ClosePhoto()
    {
        EndPhotoGesture();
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
        if (m_inLibrary) return;
        if (openingAlbum || !origin.rootId.empty())
        {
            if (!openingAlbum)
            {
                auto previous=CurrentLocation();
                RestoreLocation(std::move(origin));
                m_history.visit(std::move(previous),CurrentLocation());
            }
            ShowLibrary(true);
            ViewerButton().Focus(FocusState::Programmatic);
        }
        else OpenButton().Focus(FocusState::Programmatic);
    }

    fire_and_forget MainWindow::PrepareNextPhoto()
    {
        if (m_closed || m_path.empty() || m_inLibrary || m_loading || m_listLoading ||
            m_savingSort || m_player.active() || m_preparing) co_return;
        auto life=get_strong();
        if (m_manualList.paths.empty())
        {
            m_listLoading=true;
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
            m_listLoading=false;
            auto directions=std::exchange(m_pendingDirections,{});
            if (!error.empty())
            {
                if (!directions.empty()) ShowError(L"無法讀取相冊圖片",error);
                co_return;
            }
            m_manualDisplayed=list.current;
            for (auto step:directions) list.move(step);
            m_manualList=std::move(list);
            if (m_manualList.current!=m_manualDisplayed)
            {
                LoadPhoto(m_manualList.paths[m_manualList.current],0);
                co_return;
            }
        }
        if (m_manualDisplayed+1<m_manualList.paths.size())
            Preload(m_manualList.paths[m_manualDisplayed+1],0);
        else ClearPreload();
    }

    void MainWindow::MovePhoto(int direction)
    {
        if (m_manualList.paths.empty())
        {
            if (m_loading) return;
            m_pendingDirections.push_back(direction);
            PrepareNextPhoto();
            return;
        }
        auto& target=m_manualList.current;
        if (!m_loading)
        {
            // Continue past a failed read, or reverse from the photo still on screen.
            target=direction<0 ? std::min(target,m_manualDisplayed) : std::max(target,m_manualDisplayed);
        }
        if (!m_manualList.move(direction) && target!=m_manualDisplayed) return;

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
                PrepareNextPhoto();
            }
        }
    }
}
