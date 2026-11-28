# Hands-Free Album

以 C++20、C++/WinRT 和 WinUI 3 開發的 Windows 11 x64 相冊。[開發進度](TODO.md) · [三階段計劃](docs/plan/development-plan.md)

## 建置與啟動

使用 Visual Studio 2022、MSVC v143、Windows 11 SDK 10.0.22621.0 及 MSIX 封裝工具。在儲存庫根目錄執行以下 PowerShell 指令。第一次建置會從 NuGet 還原專案指定版本的 Windows App SDK 與 C++/WinRT。

```powershell
.\scripts\Build.ps1 -Configuration Release
$package = Get-ChildItem build\packages-out -Recurse -Filter *.msix |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
.\scripts\Install-Dev.ps1 -Package $package.FullName
```

建置會產生未簽署的開發用 MSIX。安裝指令適用於已啟用開發人員模式的 Windows，以目前使用者身分登記套件。登記後可從「開始」選單開啟 **Hands-Free Album**。如缺少 Microsoft Visual C++ 執行階段，可從該包旁的 `Dependencies\x64` 安裝對應的 Microsoft 套件。

## 檢視圖片

按「開啟圖片」選 JPEG、PNG 或 BMP。100% 表示整張圖剛好適合目前視窗。用加減按鈕在 25% 與 400% 之間切換，放大後可用捲軸查看邊角。「適合視窗」回到全圖。

## 瀏覽相冊庫

在「相冊庫」按「加入資料夾」，每次選一個根目錄，可重複加入。第一次掃描會遞迴建立縮圖與索引，保留原有資料夾層級。直接含可讀圖片的資料夾以原名成冊，預設按名稱自然降序排列，以冊內第一張圖為封面。沿層級開冊後，按圖片進入檢視器。

原圖有變動時按「重新整理」，新索引完成前仍可翻閱上一次的版本。根資料夾在同一個 NTFS 磁碟區改名或移動後，按「加入資料夾」選取新位置，即可沿用既有索引。「移除入口」解除該根目錄的登記。設定與索引儲存在目前使用者的本機應用資料目錄中。

## 自動播放

在相冊庫的排序選單選擇名稱降序、名稱升序、修改日期升序或修改日期降序。封面、冊內清單與播放會一起改變。日期模式下，同一修改時間的項目按名稱自然升序排列。

開圖後按「自動播放」，拖動滑桿選擇每張 0.5 至 30 秒，再按「開始」。從目前圖片播放，左右鍵切到相鄰圖片並重新計滿設定時長。「停止播放」可隨時結束，播到最後一張時會自動停留。直接開啟庫外圖片也能播放同一資料夾的圖片。

## 執行測試

先完成 Release 建置，並在可執行的 Python 3 環境安裝 Pillow。以下指令建立獨立測試目錄，再用實際的 Windows 解碼器執行原生測試。

```powershell
.\scripts\Test.ps1
```

建置產物與產生的資料位於 `build\`。驗收記錄包含 10,000 張圖片的讀取耗時、三組播放時長的原始數據及視窗錄影。[測試計劃](docs/test/test-plan.md) · [0.3.0.0 驗收記錄](docs/acceptance/phase-3-playback.md#2026-11-25-實測記錄) · [0.3.1.0 審查與回歸](docs/acceptance/review-0.3.1.md)

桌面驗證使用 `scripts/Build.ps1 -DesktopTests`。對已建好的大型測試庫執行 `scripts/Test-Desktop.ps1 -Data <測試庫> -OutputDirectory <新目錄> -Sort 0`，模式 0 到 3 對應上述選單的四個位置。以 `scripts/Test-Playback.ps1 -Data <測試庫副本> -OutputDirectory <新目錄>` 記錄三組實際時長。另加 `-Fixture <小型資料集>` 並指定獨立的 `-Data`，可重現四種排序、跳圖、慢圖與視窗調整的畫面。
