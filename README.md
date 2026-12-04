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

按「開啟圖片」選 JPEG、PNG 或 BMP。100% 表示整張圖剛好適合目前視窗。將滑鼠移到圖片區，滾輪向上放大、向下縮小。加減按鈕也能在 25% 至 400% 之間切換，放大後可用捲軸查看邊角。「適合視窗」回到全圖。

| 操作 | 相冊清單 | 一般檢視 | 自動播放 |
| --- | --- | --- | --- |
| ← / → | 上一頁 / 下一頁 | 依排序看上一張 / 下一張，可跨頁 | 同方向換圖，從顯示時重新計滿 |
| Esc | | 關閉圖片。從相冊開啟時返回原頁，直接開檔時回到空白檢視器 | 退出播放，保留眼前的圖片與倍率 |
| 滾輪向上 / 向下 | 捲動清單 | 放大 / 縮小 | 放大 / 縮小，沿用當張的播放期限 |

## 瀏覽相冊庫

在「相冊庫」按「加入資料夾」，可依次加入多個根目錄。匯入時遞迴找出相冊，保留原有層級，並顯示目前資料夾下共有多少本相冊。每冊只讀取目前排序的第一張可讀圖片作封面。預設為名稱自然降序。切換排序時，畫面需要的相冊才會建立該排序的封面。

進入相冊才列出該冊的圖片檔名。縮圖從可見範圍中央向兩側逐張顯示，再預讀前後各最多四張。捲動會更新優先順序，翻頁或離開會取消舊工作。點圖才開啟大圖。

原圖有變動時按「重新整理」，新索引完成前仍可翻閱上一次的版本。首次切到其他排序時，程式會以檔案大小與修改時間檢查能否共用封面。如果替換圖片時保留這兩項資料，也可按「重新整理」更新封面。根資料夾在同一個 NTFS 磁碟區改名或移動後，按「加入資料夾」選取新位置，即可沿用既有索引。「移除入口」解除該根目錄的登記。設定與索引儲存在目前使用者的本機應用資料目錄中。

## 自動播放

在相冊庫的排序選單選擇名稱降序、名稱升序、修改日期升序或修改日期降序。封面、冊內清單與播放會一起改變。日期模式下，同一修改時間的項目按名稱自然升序排列。

開圖後按「自動播放」，拖動滑桿選擇每張 0.5 至 30 秒，再按「開始」。每張新圖都先適合視窗。播到末張後，畫面停在該張，仍可按左鍵回看或用滾輪縮放。按 Esc 或點「退出自動播放」才會離開播放模式。直接開啟庫外圖片也能播放同一資料夾的圖片。

## 執行測試

先完成 Release 建置，並在可執行的 Python 3 環境安裝 Pillow。以下指令建立獨立測試目錄，再用實際的 Windows 解碼器執行原生測試。

```powershell
.\scripts\Test.ps1
```

建置產物與產生的資料位於 `build\`。驗收記錄包含新舊版本的萬圖匯入對照、大型相冊的捲動讀取數，以及播放時長與視窗錄影。[測試計劃](docs/test/test-plan.md) · [0.5.1.0 大型相冊審查回歸](docs/acceptance/phase-2-library.md#大型相冊審查回歸) · [0.5.0.0 大型相冊匯入與按需載入](docs/acceptance/phase-2-library.md#大型相冊匯入與按需載入) · [0.4.1.0 快捷鍵審查](docs/acceptance/phase-3-playback.md#快捷鍵審查回歸) · [0.4.0.0 快捷鍵驗收](docs/acceptance/phase-3-playback.md#快捷鍵驗收) · [0.3.1.0 審查與回歸](docs/acceptance/review-0.3.1.md) · [0.3.0.0 驗收記錄](docs/acceptance/phase-3-playback.md#2026-11-25-實測記錄)

桌面驗證使用 `scripts/Build.ps1 -DesktopTests`。對已建好的大型測試庫執行 `scripts/Test-Desktop.ps1 -Data <測試庫> -OutputDirectory <新目錄> -Sort 0`，模式 0 到 3 對應上述選單的四個位置。以 `scripts/Test-Playback.ps1 -Data <測試庫副本> -OutputDirectory <新目錄>` 記錄三組實際時長。另加 `-Fixture <小型資料集>` 並指定獨立的 `-Data`，可重現四種排序、跳圖、慢圖與視窗調整的畫面。
