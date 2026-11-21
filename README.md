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

在「相冊庫」按「加入資料夾」選擇一個或多個入口。第一次掃描會建立縮圖與索引。可沿資料夾層級開冊，按圖片進入檢視器。原圖有變動時按「重新整理」，新索引完成前仍可翻閱上一次的版本。「移除入口」解除該根目錄的登記。設定與索引儲存在目前使用者的本機應用資料目錄中。

## 執行測試

先完成 Release 建置，並在可執行的 Python 3 環境安裝 Pillow。以下指令建立獨立測試目錄，再用實際的 Windows 解碼器執行原生測試。

```powershell
.\scripts\Test.ps1
```

建置產物與產生的資料位於 `build\`。桌面操作、樣本圖四角及各階段效能指標見[測試計劃](docs/test/test-plan.md)。
