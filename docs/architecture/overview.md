# Hands-Free-Album 系統架構

Hands-Free-Album 是以 C++/WinRT 與 WinUI 3 開發的 Windows 桌面相冊。使用者可以直接開圖，也可以從已建立索引的資料夾進入相冊。兩個入口共用檢視器，播放時沿用相冊畫面上的圖片順序。

## 三個交付階段

| 階段 | 使用者可完成的操作 | 設計 | 測試 | 驗收 |
| --- | --- | --- | --- | --- |
| 一 · 圖片檢視器 | 開啟一張圖片，檢視全圖、放大後拖曳查看細節、縮小及復原 | [檢視器](phase-1-viewer.md) | [開圖與縮放](../test/phase-1-viewer.md) | [階段一](../acceptance/phase-1-viewer.md) |
| 二 · 相冊庫 | 加入一個或多個根目錄，按原層級瀏覽相冊，依視窗大小分頁顯示封面及冊內縮圖 | [相冊與索引](phase-2-library.md) | [目錄與讀取效能](../test/phase-2-library.md) | [階段二](../acceptance/phase-2-library.md) |
| 三 · 排序與播放 | 改變排序，從正在看的圖開始定時播放，以方向鍵或點擊檢視區邊緣換圖 | [排序與播放器](phase-3-playback.md) | [順序與時序](../test/phase-3-playback.md) | [階段三](../acceptance/phase-3-playback.md) |

執行狀態以根目錄清單為準。開發計劃書列出各階段的實作順序與交付物，需求對照表可由每一項需求查到測試和驗收項。[任務清單](../../TODO.md) · [開發計劃書](../plan/development-plan.md) · [測試基線](../test/test-plan.md) · [需求對照與驗收記錄](../acceptance/coverage.md)

## 元件與資料流

```mermaid
flowchart LR
    UI["WinUI 3 視窗與頁面"] --> Viewer["圖片檢視器"]
    UI --> Library["相冊瀏覽與設定"]
    UI --> Player["播放控制器"]
    Library --> Index["SQLite 索引"]
    Library --> Scan["背景目錄掃描"]
    Scan --> Files["原始圖片與目錄"]
    Scan --> Decode["圖片解碼"]
    Scan --> Index
    Library -->|"進冊時列舉檔名"| Files
    Library -->|"可見位置附近的縮圖"| Decode
    Viewer --> Decode
    Decode --> Files
    Player -->|"取得有序圖片清單"| Library
    Player -->|"要求顯示指定圖片"| Viewer
```

| 元件 | 責任及交界 |
| --- | --- |
| 視窗與頁面 | 提供開圖工具列、相冊根目錄清單、麵包屑與檢視器。UI 執行緒處理輸入與畫面提交，列舉檔案、查詢及解碼交給背景工作。 |
| 圖片檢視器 | 接收圖片路徑與顯示區尺寸，回報「已顯示」或錯誤。單檔開啟、從相冊開圖及播放使用同一套方向、等比縮放與取消規則。 |
| 相冊庫 | 路徑列可跳到任一祖先或直屬子目錄。依索引版本分頁取得子目錄、相冊數及封面，預設按可用空間顯示完整欄列。進冊時在背景建立當冊的有序檔名清單，供分頁、左右鍵與播放共用。可見縮圖優先顯示。 |
| 索引器 | 遞迴列舉檔名及目錄，按目前排序為每冊選取第一張可讀封面。每個根獨立發佈相冊樹與封面快取。 |
| 播放控制器 | 持有本次有序清單、游標與單調時鐘。接收開始、圖片已顯示、到時、手動換圖及停止事件。方向鍵和邊緣點擊共用手動換圖入口。時間計算可以獨立於 WinUI 測試。 |

使用者的圖片以唯讀方式開啟。每位使用者的本機應用資料目錄保存 `settings.json`（根目錄與偏好）和 `library.sqlite3`（可重建的索引與縮圖）。移除根目錄只解除登記並回收該根目錄的索引。

## Windows 技術選型

- 首版以 C++20、MSVC 與 WinUI 3 建置 x64 封裝桌面應用（MSIX），在 Windows 11 驗收。建立專案時固定 Windows SDK、Windows App SDK 和編譯工具版本，記入建置與驗收記錄。[Microsoft 的 C++/WinRT 與桌面專案說明](https://learn.microsoft.com/en-us/windows/apps/develop/cpp-winrt/intro-to-using-cpp-with-winrt)
- 單檔 EXE 以相同 C++ 原始碼另建自足式 x64 桌面程式，隨附 WinUI 資源與 Visual C++ 執行庫。啟動器依版本與發行檔案的雜湊區分快取，首次解壓完成才發佈整個目錄，再啟動相冊。工作階段無需登記 MSIX。[Microsoft 的 WinUI 部署說明](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/unpackage-winui-app)
- 採用 Windows App SDK 1.8 起提供的 `Microsoft.Windows.Storage.Pickers`。從宿主視窗的 `WindowId` 建立 `FileOpenPicker` 或 `FolderPicker`，以選取結果的路徑交給檢視器或索引器。[Microsoft 的檔案與資料夾選擇器文件](https://learn.microsoft.com/en-us/windows/apps/develop/files/using-file-folder-pickers)
- 使用 `Windows.Graphics.Imaging.BitmapDecoder` 讀取方向與解碼像素，轉成 BGRA8、預乘 Alpha 的 `SoftwareBitmap`，由 WinUI 的 `SoftwareBitmapSource` 顯示。相冊縮圖與大圖採同一方向策略。[Microsoft 的點陣圖顯示文件](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/imaging)
- 階段二隨應用嵌入固定版本的 SQLite C 程式庫。本機資料庫使用 WAL、獨立讀取連線及單一寫入佇列。記錄引擎版本，以便重現查詢計畫及效能結果。[SQLite 嵌入方式](https://www.sqlite.org/amalgamation.html) · [SQLite 的 WAL 機制](https://www.sqlite.org/wal.html)

## 跨階段契約

| 名稱 | 契約 |
| --- | --- |
| 支援圖片 | 讀取 JPG／JPEG、PNG、WebP、GIF、SVG 和 BMP，副檔名忽略大小寫。選擇器、目錄掃描、封面、看圖及播放共用格式清單。動圖的封面和縮圖取第一幀。 |
| 相冊 | 直接含至少一張可索引圖片的目錄。顯示名稱取該目錄名稱，身分包含根目錄與相對路徑。只含子目錄的祖先用於導航。 |
| 排序 | 初始依名稱自然降序。每層先列分組資料夾再列相冊，各自套用所選排序。冊內清單、封面與播放共用同一順序定義。使用者登記的根目錄依加入次序排列。 |
| 影像請求 | 開新圖、離開頁面或改變播放目標時更新請求序號。只有符合目前頁面及序號的結果可以更新畫面。 |
| 驗證界線 | 階段一可獨立執行。階段二須回歸檢視器，階段三須回歸檢視器及索引。文件審查、程式測試和使用者操作驗收分別留存證據。 |
