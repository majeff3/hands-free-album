#include "pch.h"
#include "MainWindow.xaml.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace fs = std::filesystem;

namespace winrt::HandsFreeAlbum::implementation
{
    void MainWindow::ApplyTheme(album::Theme theme)
    {
        bool dark=theme==album::Theme::Black;
        Shell().RequestedTheme(dark ? ElementTheme::Dark : ElementTheme::Light);
        using Windows::UI::Color;
        Color background{255,255,255,255};
        if (dark) background={255,23,23,23};
        else if (theme==album::Theme::Yellow) background={255,247,234,194};
        Shell().Background(Media::SolidColorBrush(background));
        Viewport().Background(Media::SolidColorBrush(dark ? Color{255,0,0,0} : background));
        auto bar=AppWindow().TitleBar();
        auto text=dark ? Color{255,255,255,255} : Color{255,30,30,30};
        bar.BackgroundColor(background);
        bar.ForegroundColor(text);
        bar.ButtonBackgroundColor(background);
        bar.ButtonForegroundColor(text);
    }

    void MainWindow::SetupSettings()
    {
        ThemeChoice().SelectionChanged([this](auto&&,auto&&){
            int selected=ThemeChoice().SelectedIndex();
            if (m_inSettings && selected>=0) ApplyTheme(static_cast<album::Theme>(selected));
        });
        SettingsButton().Click([this](auto&&,auto&&){ OpenSettings(); });
        SettingsCancel().Click([this](auto&&,auto&&){ CloseSettings(); });
        SettingsSave().Click([this](auto&&,auto&&){ SaveSettingsPage(); });
        AddPathButton().Click([this](auto&&,auto&&){ AddPathRow({},{}); });
        DefaultTimeSlider().ValueChanged([this](auto&&,auto&&) {
            DefaultTimeValue().Text(Seconds(DefaultTimeSlider().Value()));
        });
        CoverSizeSlider().Maximum(album::CoverLayout::maxWidth);
        CoverSizeSlider().Minimum(album::CoverLayout::minWidth);
        CoverSizeSlider().StepFrequency(album::CoverLayout::widthStep);
        CoverSizeSlider().ValueChanged([this](auto&&,auto&&) {
            int width=static_cast<int>(std::lround(CoverSizeSlider().Value()));
            CoverDimensions().Text(to_hstring(width)+L" × "+to_hstring(album::CoverLayout::heightFor(width)));
        });
        CoverSizeSlider().Value(album::CoverLayout::defaultWidth);
        CoversPerPageBox().Minimum(1);
        CoversPerPageBox().Maximum(album::CoverLayout::maxPerPage);
        AutoCoverPage().Click([this](auto&&,auto&&){ CoversPerPageBox().IsEnabled(!AutoCoverPage().IsChecked().Value()); });
    }

    void MainWindow::EnableSettingsFields(bool enabled)
    {
        m_settingsBusy=!enabled;
        SettingsScroll().IsEnabled(enabled);
        SettingsSave().IsEnabled(enabled);
        SettingsCancel().IsEnabled(enabled);
    }

    fire_and_forget MainWindow::OpenSettings()
    {
        auto life=get_strong();
        if (!m_catalogReady || m_settingsBusy || m_inSettings || m_changingRoots || m_selecting || m_albumBusy ||
            m_savingSort || m_preparing || m_player.active()) co_return;
        EndPhotoGesture();
        m_inSettings=true;
        AlbumNotice().IsOpen(false);
        m_libraryWheelDelta=0;
        Workspace().Visibility(Visibility::Collapsed);
        SettingsPanel().Visibility(Visibility::Visible);
        SettingsError().IsOpen(false);
        PathRows().Children().Clear();
        EnableSettingsFields(false);
        apartment_context ui;
        album::Settings original;
        hstring error;
        co_await resume_background();
        try { original=m_catalog->settings(); }
        catch (...) { error=to_message(); }
        co_await ui;
        if (m_closed) co_return;
        EnableSettingsFields(true);
        if (!error.empty())
        {
            SettingsScroll().IsEnabled(false); SettingsSave().IsEnabled(false);
            SettingsError().Title(Local(L"無法載入設置")); SettingsError().Message(Local(error)); SettingsError().IsOpen(true);
            co_return;
        }
        m_settingsBaseline=std::move(original);
        for (auto const& root : m_settingsBaseline.roots) AddPathRow(root.id,root.path);
        AddPathButton().IsEnabled(!m_legacyIndex);
        LanguageChoice().SelectedIndex(static_cast<int>(m_settingsBaseline.language));
        ThemeChoice().SelectedIndex(static_cast<int>(m_settingsBaseline.theme));
        ApplyTheme(m_settingsBaseline.theme);
        CoverSizeSlider().Value(m_settingsBaseline.covers.width);
        CoversPerPageBox().Value(m_settingsBaseline.covers.perPage);
        AutoCoverPage().IsChecked(m_settingsBaseline.covers.automatic);
        CoversPerPageBox().IsEnabled(!m_settingsBaseline.covers.automatic);
        DefaultTimeSlider().Value(m_settingsBaseline.playbackDefaultMs()/1000.0);
        DefaultTimeValue().Text(Seconds(DefaultTimeSlider().Value()));
        SettingsScroll().ChangeView(nullptr,0.0,nullptr,true);
        SettingsCancel().Focus(FocusState::Programmatic);
    }

    void MainWindow::CloseSettings()
    {
        if (m_settingsBusy || !m_inSettings) return;
        m_inSettings=false;
        ApplyTheme(m_settings.theme);
        SettingsPanel().Visibility(Visibility::Collapsed);
        PathRows().Children().Clear();
        Workspace().Visibility(Visibility::Visible);
        SettingsButton().Focus(FocusState::Programmatic);
    }

    void MainWindow::AddPathRow(std::string const& id, fs::path const& path)
    {
        Grid row;
        row.ColumnSpacing(6);
        row.Tag(box_value(to_hstring(id)));
        for (auto type : {GridUnitType::Star,GridUnitType::Auto,GridUnitType::Auto})
        {
            ColumnDefinition column;
            column.Width({1,type});
            row.ColumnDefinitions().Append(column);
        }
        TextBox field;
        field.IsReadOnly(m_legacyIndex);
        field.PlaceholderText(Local(L"輸入完整路徑"));
        field.Text(path.native());
        Automation::AutomationProperties::SetName(field,Local(L"資料夾路徑"));
        Automation::AutomationProperties::SetAutomationId(field,L"RootPath");
        row.Children().Append(field);
        Button browse,remove;
        browse.IsEnabled(!m_legacyIndex); remove.IsEnabled(!m_legacyIndex);
        browse.Content(box_value(Local(L"瀏覽…")));
        remove.Content(box_value(Local(L"移除")));
        Automation::AutomationProperties::SetAutomationId(browse,L"BrowsePath");
        Automation::AutomationProperties::SetAutomationId(remove,L"RemovePath");
        browse.Click([this,field](auto&&,auto&&){ ChoosePath(field); });
        remove.Click([this](IInspectable const& sender,auto&&){
            auto row=sender.as<Button>().Parent().as<Grid>();
            uint32_t index{};
            if (PathRows().Children().IndexOf(row,index)) PathRows().Children().RemoveAt(index);
        });
        Grid::SetColumn(browse,1); Grid::SetColumn(remove,2);
        row.Children().Append(browse); row.Children().Append(remove);
        PathRows().Children().Append(row);
        if (id.empty()) field.Focus(FocusState::Programmatic);
    }

    fire_and_forget MainWindow::ChoosePath(TextBox field)
    {
        auto life=get_strong();
        if (!m_inSettings || m_settingsBusy) co_return;
        EnableSettingsFields(false);
        SettingsError().IsOpen(false);
        try {
            Microsoft::Windows::Storage::Pickers::FolderPicker picker(AppWindow().Id());
            auto selected=co_await picker.PickSingleFolderAsync();
            if (selected && !m_closed) field.Text(selected.Path());
        } catch (...) {
            if (!m_closed) {
                SettingsError().Title(Local(L"無法開啟檔案選擇器")); SettingsError().Message(Local(to_message())); SettingsError().IsOpen(true);
            }
        }
        if (!m_closed) { EnableSettingsFields(true); field.Focus(FocusState::Programmatic); }
    }

    fire_and_forget MainWindow::SaveSettingsPage()
    {
        auto life=get_strong();
        if (!m_inSettings || m_settingsBusy || !SettingsSave().IsEnabled()) co_return;
        auto count=CoversPerPageBox().Value();
        bool automatic=AutoCoverPage().IsChecked().Value();
        if (automatic && !album::CoverLayout::validCount(count)) count=m_settingsBaseline.covers.perPage;
        if (!album::CoverLayout::validCount(count))
        {
            SettingsError().Title(Local(L"無法儲存設置"));
            SettingsError().Message(Local(L"每頁封面數量須為 1 至 100 的整數。"));
            SettingsError().IsOpen(true);
            CoversPerPageBox().Focus(FocusState::Programmatic);
            co_return;
        }
        album::CoverLayout covers{static_cast<int>(std::lround(CoverSizeSlider().Value())),static_cast<int>(count),automatic};
        EnableSettingsFields(false);
        SettingsError().IsOpen(false);
        std::vector<album::RootPath> paths;
        for (auto const& item : PathRows().Children())
        {
            auto row=item.as<Grid>();
            auto field=row.Children().GetAt(0).as<TextBox>();
            paths.push_back({to_string(unbox_value<hstring>(row.Tag())),field.Text().c_str()});
        }
        auto language=static_cast<album::Language>(LanguageChoice().SelectedIndex());
        auto theme=static_cast<album::Theme>(ThemeChoice().SelectedIndex());
        int duration=static_cast<int>(std::lround(DefaultTimeSlider().Value()*2))*500;
        album::Settings saved;
        hstring error;
        apartment_context ui;
        co_await resume_background();
        try { saved=m_catalog->applySettings(m_settingsBaseline,paths,language,duration,covers,theme); }
        catch (...) { error=to_message(); }
        co_await ui;
        if (m_closed) co_return;
        EnableSettingsFields(true);
        if (!error.empty())
        {
            SettingsError().Title(Local(L"無法儲存設置")); SettingsError().Message(Local(error)); SettingsError().IsOpen(true);
            co_return;
        }
        std::vector<album::Root> toScan;
        for (auto const& root : saved.roots)
        {
            auto old=std::find_if(m_settings.roots.begin(),m_settings.roots.end(),[&](auto const& r){return r.id==root.id;});
            if (old==m_settings.roots.end() || (old->path!=root.path && (m_scans.contains(root.id) || m_scanErrors.contains(root.id))))
                toScan.push_back(root);
        }
        for (auto& [id,job] : m_scans)
            if (std::none_of(saved.roots.begin(),saved.roots.end(),[&](auto const& r){return r.id==id && r.path==job.path;}))
                job.cancel.request_stop();
        bool rootsChanged=m_settings.roots!=saved.roots;
        bool sortChanged=m_settings.sort!=saved.sort;
        bool languageChanged=m_settings.language!=saved.language;
        bool widthChanged=m_settings.covers.width!=saved.covers.width;
        bool countChanged=m_settings.covers.automatic!=saved.covers.automatic ||
                          (!saved.covers.automatic && m_settings.covers.perPage!=saved.covers.perPage);
        if (rootsChanged || sortChanged)
        {
            ResetPhotoNavigation();
            m_pages.assign(1,std::nullopt);
            if (m_root)
            {
                auto root=std::find_if(saved.roots.begin(),saved.roots.end(),[&](auto const& r){return r.id==m_root->id;});
                if (root!=saved.roots.end()) m_root=*root;
                else { m_root.reset(); m_folder.clear(); }
            }
        }
        else if (countChanged && !m_page.album) m_pages.assign(1,std::nullopt);
        m_settings=std::move(saved);
        if (rootsChanged) m_history.rootsChanged(m_settings.roots);
        if (m_legacyIndex) m_settings.sort=album::Sort::NameDesc;
        SortBox().SelectedIndex(static_cast<int>(m_settings.sort));
        ApplyLanguage();
        CloseSettings();
        if (m_inLibrary)
        {
            if (rootsChanged || sortChanged || languageChanged || countChanged) Browse();
            else if (widthChanged && !m_page.album) { SizeTiles(); QueueGridResize(); }
        }
        else if (rootsChanged && !m_settings.roots.empty() && m_path.empty() && !m_loading) ShowLibrary(true);
        else if (rootsChanged || sortChanged) PrepareNextPhoto();
        for (auto const& root : toScan) Scan(root);
    }
}
