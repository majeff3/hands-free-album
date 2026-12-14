#include "pch.h"
#include "MainWindow.xaml.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;

namespace winrt::HandsFreeAlbum::implementation
{
    hstring MainWindow::Local(std::wstring_view text) const
    {
        struct Translation { std::wstring_view traditional, simplified, english; };
        static constexpr Translation strings[]{
            {L"設置", L"设置", L"Settings"},
            {L"相冊庫資料夾", L"相册库文件夹", L"Library folders"},
            {L"新增路徑", L"新增路径", L"Add path"},
            {L"資料夾路徑", L"文件夹路径", L"Folder path"},
            {L"輸入完整路徑", L"输入完整路径", L"Enter a full folder path"},
            {L"瀏覽…", L"浏览…", L"Browse…"},
            {L"移除", L"移除", L"Remove"},
            {L"介面語言", L"界面语言", L"Interface language"},
            {L"主題外觀", L"主题外观", L"Theme"},
            {L"黑", L"黑", L"Black"},
            {L"白", L"白", L"White"},
            {L"黃（護眼）", L"黄（护眼）", L"Yellow (eye comfort)"},
            {L"預設播放時間", L"默认播放时间", L"Default playback duration"},
            {L"封面大小", L"封面大小", L"Cover size"},
            {L"每頁封面數量", L"每页封面数量", L"Covers per page"},
            {L"依視窗大小自動分頁", L"根据窗口大小自动分页", L"Fit covers to the window"},
            {L"子資料夾與相冊", L"子文件夹和相册", L"Child folders and albums"},
            {L"上層資料夾", L"上级文件夹", L"Parent folders"},
            {L"選擇位置", L"选择位置", L"Choose location"},
            {L"此處沒有子資料夾", L"这里没有子文件夹", L"No child folders here"},
            {L"正在讀取資料夾…", L"正在读取文件夹…", L"Loading folders…"},
            {L"每頁封面數量須為 1 至 100 的整數。", L"每页封面数量须为 1 至 100 的整数。", L"Enter a whole number from 1 to 100 for covers per page."},
            {L"儲存", L"保存", L"Save"},
            {L"取消", L"取消", L"Cancel"},
            {L"無法儲存設置", L"无法保存设置", L"Could not save settings"},
            {L"無法載入設置", L"无法加载设置", L"Could not load settings"},
            {L"請輸入完整的資料夾路徑。", L"请输入完整的文件夹路径。", L"Enter a full folder path."},
            {L"這個資料夾已在清單中。", L"此文件夹已在列表中。", L"This folder is already in the list."},
            {L"其他視窗已修改設置，請取消後重新開啟。", L"其他窗口已修改设置，请取消后重新打开。", L"Settings changed in another window. Cancel and reopen Settings."},
            {L"相冊庫", L"相册库", L"Library"},
            {L"屬性", L"属性", L"Properties"},
            {L"刪除", L"删除", L"Delete"},
            {L"相冊屬性", L"相册属性", L"Album properties"},
            {L"移至回收站？", L"移至回收站？", L"Move to Recycle Bin?"},
            {L"移至回收站", L"移至回收站", L"Move to Recycle Bin"},
            {L"關閉", L"关闭", L"Close"},
            {L"大小　", L"大小　", L"Size  "},
            {L"圖片　", L"图片　", L"Images  "},
            {L"檔案　", L"文件　", L"Files  "},
            {L"子資料夾　", L"子文件夹　", L"Subfolders  "},
            {L"整個資料夾及其所有檔案都會移至 Windows 回收站。可按 Ctrl+Z 復原。",
             L"整个文件夹及其所有文件都会移至 Windows 回收站。可按 Ctrl+Z 撤销。",
             L"The folder and all its contents will move to the Windows Recycle Bin. Press Ctrl+Z to undo."},
            {L"已復原相冊　Ctrl+Y 重做", L"已还原相册　Ctrl+Y 重做", L"Album restored. Ctrl+Y to redo"},
            {L"已移至回收站　Ctrl+Z 復原", L"已移至回收站　Ctrl+Z 撤销", L"Moved to Recycle Bin. Ctrl+Z to undo"},
            {L"相冊位置已變更，請重新整理。", L"相册位置已变更，请刷新。", L"The album location changed. Refresh the library."},
            {L"原位置已有同名項目，無法復原。", L"原位置已有同名项目，无法还原。", L"An item with this name already exists at the original location."},
            {L"回收站中的相冊已變更。", L"回收站中的相册已变更。", L"The album in the Recycle Bin has changed."},
            {L"無法將相冊移至回收站。", L"无法将相册移至回收站。", L"Could not move the album to the Recycle Bin."},
            {L"無法復原相冊。", L"无法还原相册。", L"Could not restore the album."},
            {L"請先移除相冊中的相冊庫入口。", L"请先移除相册中的相册库入口。", L"Remove library roots inside the album first."},
            {L"開啟圖片", L"打开图片", L"Open image"},
            {L"自動播放", L"自动播放", L"Slideshow"},
            {L"每張圖片的顯示時間", L"每张图片的显示时间", L"Time per image"},
            {L"每張圖片的顯示秒數", L"每张图片的显示秒数", L"Seconds per image"},
            {L" 秒", L" 秒", L" s"},
            {L"開始", L"开始", L"Start"},
            {L"退出自動播放", L"退出自动播放", L"Exit slideshow"},
            {L"縮小", L"缩小", L"Zoom out"},
            {L"放大", L"放大", L"Zoom in"},
            {L"適合視窗", L"适合窗口", L"Fit to window"},
            {L"開啟圖片以開始檢視", L"打开图片以开始查看", L"Open an image to get started"},
            {L"相冊庫路徑", L"相册库路径", L"Library path"},
            {L"加入資料夾", L"添加文件夹", L"Add folder"},
            {L"重新整理", L"刷新", L"Refresh"},
            {L"移除入口", L"移除入口", L"Remove folder"},
            {L"檢視器", L"查看器", L"Viewer"},
            {L"排序方式", L"排序方式", L"Sort order"},
            {L"名稱降序", L"名称降序", L"Name (Z–A)"},
            {L"名稱升序", L"名称升序", L"Name (A–Z)"},
            {L"修改日期升序", L"修改日期升序", L"Oldest modified first"},
            {L"修改日期降序", L"修改日期降序", L"Newest modified first"},
            {L"上一頁", L"上一页", L"Previous page"},
            {L"下一頁", L"下一页", L"Next page"},
            {L"上次更新 ", L"上次更新 ", L"Last updated "},
            {L"共 ", L"共 ", L""},
            {L" 個圖片檔　", L" 个图片文件　", L" images  "},
            {L" 本相冊　", L" 本相册　", L" albums  "},
            {L"正在建立索引…", L"正在建立索引…", L"Indexing…"},
            {L"更新失敗，可重新整理。", L"更新失败，可刷新。", L"Update failed. Try refreshing."},
            {L"無法載入此資料夾", L"无法加载此文件夹", L"Could not load this folder"},
            {L"無法讀取相冊", L"无法读取相册", L"Could not read the album"},
            {L"加入資料夾以建立相冊庫", L"添加文件夹以创建相册库", L"Add a folder to start your library"},
            {L"尚無圖片", L"暂无图片", L"No images yet"},
            {L"無法讀取縮圖", L"无法读取缩略图", L"Could not read the thumbnail"},
            {L"無法更新相冊資料夾", L"无法更新相册文件夹", L"Could not update library folders"},
            {L"相冊更新失敗", L"相册更新失败", L"Could not update the album"},
            {L"無法載入相冊庫", L"无法加载相册库", L"Could not load the library"},
            {L"索引升級未完成，可用名稱降序瀏覽。重開後會重試。", L"索引升级未完成，可用名称降序浏览。重启后会重试。", L"The index upgrade is incomplete. Browse by descending name or reopen the app to retry."},
            {L"無法完成相冊操作。", L"无法完成相册操作。", L"The album operation could not be completed."},
            {L"無法讀取相冊圖片", L"无法读取相册图片", L"Could not read album images"},
            {L"無法儲存排序設定", L"无法保存排序设置", L"Could not save the sort order"},
            {L"無法開始播放", L"无法开始播放", L"Could not start the slideshow"},
            {L"此方向沒有可顯示的圖片", L"此方向没有可显示的图片", L"No viewable images in this direction"},
            {L"無法開啟檔案選擇器", L"无法打开文件选择器", L"Could not open the file picker"},
            {L"無法開啟 ", L"无法打开 ", L"Could not open "},
            {L"無法辨識或解碼圖片，檔案可能已損壞。", L"无法识别或解码图片，文件可能已损坏。", L"Could not decode the image. The file may be damaged."},
            {L"找不到檔案，圖片可能已移動。", L"找不到文件，图片可能已移动。", L"File not found. The image may have moved."},
            {L"沒有讀取這張圖片的權限。", L"没有读取这张图片的权限。", L"Permission to read this image was denied."},
            {L"僅支援 JPG、JPEG、PNG、WebP、GIF、SVG 與 BMP 圖片。", L"仅支持 JPG、JPEG、PNG、WebP、GIF、SVG 和 BMP 图片。", L"Supported images include JPG, JPEG, PNG, WebP, GIF, SVG and BMP."},
            {L"圖片內容的格式不受支援。", L"图片内容的格式不受支持。", L"This image format is unsupported."},
            {L"無效的圖片尺寸。", L"无效的图片尺寸。", L"Invalid image dimensions."},
            {L"目前圖片已移動，請重新選圖。", L"当前图片已移动，请重新选图。", L"The image has moved. Select it again."},
            {L"請選取資料夾。", L"请选择文件夹。", L"Select a folder."},
            {L"無法讀取相冊設定。", L"无法读取相册设置。", L"Could not read the library settings."},
            {L"相冊根目錄設定無效。", L"相册根目录设置无效。", L"Invalid library folder configuration."},
            {L"來源已不是資料夾。", L"源路径已不是文件夹。", L"The source is no longer a folder."},
            {L"索引版本較新，請更新應用程式。", L"索引版本较新，请更新应用。", L"This index requires a newer version of the app."},
            {L"縮圖寫入失敗。", L"缩略图写入失败。", L"Could not write the thumbnail."},
            {L"索引圖片數或封面不一致。", L"索引图片数量或封面不一致。", L"Image counts or covers are inconsistent in the index."},
            {L"找不到相冊封面縮圖。", L"找不到相册封面缩略图。", L"Album cover thumbnail not found."},
            {L"無法保存相冊封面。", L"无法保存相册封面。", L"Could not save the album cover."},
        };
        if (m_settings.language!=album::Language::Traditional)
            for (auto const& entry : strings)
                if (entry.traditional==text)
                    return hstring(m_settings.language==album::Language::English ? entry.english : entry.simplified);
        return hstring(text);
    }

    hstring MainWindow::Seconds(double value) const
    {
        int halves=static_cast<int>(std::lround(value*2));
        return to_hstring(halves/2)+(halves%2 ? L".5" : L"")+Local(L" 秒");
    }

    void MainWindow::ApplyLanguage()
    {
        Shell().Language(album::languageTags[static_cast<int>(m_settings.language)]);
        auto caption=[this](ContentControl const& control, std::wstring_view text) {
            control.Content(box_value(Local(text)));
        };
        auto describe=[this](FrameworkElement const& element, std::wstring_view text) {
            auto label=Local(text);
            Automation::AutomationProperties::SetName(element,label);
            ToolTipService::SetToolTip(element,box_value(label));
        };
        caption(LibraryButton(),L"相冊庫");
        caption(PlayButton(),L"自動播放");
        caption(StartButton(),L"開始");
        caption(CancelPlayButton(),L"取消");
        caption(StopButton(),L"退出自動播放");
        caption(FitButton(),L"適合視窗");
        Automation::AutomationProperties::SetName(Breadcrumb(),Local(L"相冊庫路徑"));
        describe(LocationButton(),L"選擇位置");
        AncestorHeading().Text(Local(L"上層資料夾"));
        Automation::AutomationProperties::SetName(AncestorList(),Local(L"上層資料夾"));
        Automation::AutomationProperties::SetName(ChildList(),Local(L"子資料夾與相冊"));
        caption(AddButton(),L"加入資料夾");
        caption(RefreshButton(),L"重新整理");
        caption(RemoveButton(),L"移除入口");
        caption(ViewerButton(),L"檢視器");
        caption(PrevPage(),L"上一頁");
        caption(NextPage(),L"下一頁");
        caption(AddPathButton(),L"新增路徑");
        caption(SettingsSave(),L"儲存");
        caption(SettingsCancel(),L"取消");
        OpenLabel().Text(Local(L"開啟圖片"));
        PlaybackTimeTitle().Text(Local(L"每張圖片的顯示時間"));
        EmptyTitle().Text(Local(L"開啟圖片以開始檢視"));
        SettingsTitle().Text(Local(L"設置"));
        SettingsCaption().Text(Local(L"設置"));
        RootsHeading().Text(Local(L"相冊庫資料夾"));
        DefaultTimeTitle().Text(Local(L"預設播放時間"));
        CoverSizeTitle().Text(Local(L"封面大小"));
        Automation::AutomationProperties::SetName(CoverSizeSlider(),Local(L"封面大小"));
        CoversPerPageBox().Header(box_value(Local(L"每頁封面數量")));
        AutoCoverPage().Content(box_value(Local(L"依視窗大小自動分頁")));
        describe(SettingsButton(),L"設置");
        describe(MinusButton(),L"縮小");
        describe(PlusButton(),L"放大");
        ToolTipService::SetToolTip(StopButton(),box_value(Local(L"退出自動播放")+L" (Esc)"));
        LanguageChoice().Header(box_value(Local(L"介面語言")));
        ThemeChoice().Header(box_value(Local(L"主題外觀")));
        BlackThemeLabel().Text(Local(L"黑"));
        WhiteThemeLabel().Text(Local(L"白"));
        YellowThemeLabel().Text(Local(L"黃（護眼）"));
        constexpr wchar_t const* themeNames[]{L"黑",L"白",L"黃（護眼）"};
        for (uint32_t i=0;i<std::size(themeNames);++i)
            Automation::AutomationProperties::SetName(ThemeChoice().Items().GetAt(i).as<ComboBoxItem>(),Local(themeNames[i]));
        Automation::AutomationProperties::SetName(SortBox(),Local(L"排序方式"));
        Automation::AutomationProperties::SetName(DurationSlider(),Local(L"每張圖片的顯示秒數"));
        Automation::AutomationProperties::SetName(DefaultTimeSlider(),Local(L"預設播放時間"));
        constexpr wchar_t const* sortNames[]{L"名稱降序",L"名稱升序",L"修改日期升序",L"修改日期降序"};
        for (uint32_t i=0;i<std::size(sortNames);++i)
            caption(SortBox().Items().GetAt(i).as<ComboBoxItem>(),sortNames[i]);
        DurationLabel().Text(Seconds(DurationSlider().Value()));
        DefaultTimeValue().Text(Seconds(DefaultTimeSlider().Value()));
    }
}
