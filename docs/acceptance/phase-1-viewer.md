# 階段一驗收 · 圖片檢視器

**驗收起點**　在 Windows 11 x64 安裝待驗 MSIX，以一般使用者開啟空白視窗，備妥 `F-VIEW` 與壞圖。驗收者須從畫面上的「開啟圖片」進入。[對應測試](../test/phase-1-viewer.md) · [資料集](../test/test-plan.md) · [結果記錄格式](coverage.md#執行與簽收)

| 驗收項 | 驗收者操作 | 通過條件與證據 |
| --- | --- | --- |
| A1-01 | 依次選 JPEG、PNG、BMP，開一張新圖前先取消一次，再選壞圖，最後選一張有效圖片。快速重複開圖 | 可辨認每張圖的標記與檔名。取消不動目前圖，壞圖有原因且可繼續，最後一次成功選擇與畫面一致。附選檔與錯誤畫面、遲到回呼測試記錄。 |
| A1-02 | 在 800 × 600 DIP 內容區開橫圖、EXIF 直圖及透明 PNG，再改變視窗尺寸 | 橫圖為 800 × 450 DIP，直圖約 338 × 600 DIP，容許 1 DIP。箭頭向上，四角可見，透明區顯示底色。尺寸改變後保持比例。附兩種視窗尺寸截圖。 |
| A1-03 | 用工具列放大至 200%，平移巡視四角，測試 400% 與 25%，再按「適合視窗」及開新圖 | 百分比及畫面同步改變，四角可到達，端點不越界。復原與開新圖均為 100% 並顯示全圖。附倍率、邊角與復原畫面。 |

**交付判準**　A1-01 至 A1-03 與 T1-01 至 T1-05 均須通過，結果可由安裝包重現。依共用欄位記錄實測後簽收 DEV-001。

## 2026-11-21 實測記錄

驗證者為 Codex。Release x64 在 Windows 11 build 26200、Ryzen 5 5600X、32 GB 級記憶體上建置及測試。工具鏈為 Visual Studio 2022 17.11、MSVC v143、Windows SDK 10.0.22621.0 與 Windows App SDK 1.8.260921001。原始碼基於 `138670e` 加上工作區的檢視器實作。開發用 MSIX 版本 **0.1.1.0**，大小 43,132,157 位元組，SHA-256 為 `D24764BCCF6A36F9BEE25A42FA5D697AEDF149CFB7357DFAB16979A3D5C044E5`。已在啟用開發人員模式的目前帳戶登記並啟動。

| 項目 | 實際觀察與證據 |
| --- | --- |
| A1-01、T1-01、T1-02、T1-05 | 經 Windows 選檔器顯示 JPEG、含 EXIF 的 JPEG、PNG 及 BMP。在 150% 取消後仍顯示 Wide.JPG。首輪開啟壞圖時系統訊息只提及解碼元件，修正後清楚列出 Broken.jpg 與可能損壞的原因，保留舊圖與 150%。接著開有效圖片可恢復。背景完成順序由原生測試控制，先提交 BMP，遲到的大圖與關閉後的回傳均不得提交。[修正後的壞圖畫面](evidence/phase-1/error-final.png) · [開回有效 BMP](evidence/phase-1/bmp-recovered.png) |
| A1-02、T1-03 | 在 800 × 600 DIP 內容區，橫圖為 800 × 450，EXIF 直圖取整後為 338 × 600。實際調整至 600 × 800 後，直圖為 450 × 800，四角色塊可見且箭頭向上。透明 PNG 顯示檢視區底色。[橫圖](evidence/phase-1/baseline-wide.png) · [直圖](evidence/phase-1/baseline-portrait.png) · [調整後的直圖](evidence/phase-1/portrait-resize.png) · [透明圖](evidence/phase-1/alpha.png) |
| A1-03、T1-04 | 200% 時分別捲到紅色左上、綠色右上、藍色左下及橙色右下。25% 停用縮小，400% 停用放大。按適合視窗或開新圖回到 100%。[左上](evidence/phase-1/corner-tl.png) · [右上](evidence/phase-1/corner-tr.png) · [左下](evidence/phase-1/corner-bl.png) · [右下](evidence/phase-1/corner-br.png) · [復原全圖](evidence/phase-1/wide-reset.png) |

四角、透明圖、BMP 與復原全圖取自首次桌面操作（0.1.0.0）。雙尺寸及錯誤提示取自 0.1.1.0。兩版共用圖片縮放計算。

2026-11-21 以 Python 3.12.0、Pillow 12.1.1 重新生成獨立樣本，執行 `scripts\Test.ps1`。五組原生測試通過，包含檔案移走（`0x80070002`）、拒絕讀取（`0x80070005`）、損壞（`0x88982F50`）、副檔名為 JPEG 的 GIF、取消讀取及較舊請求遲到。[測試程式](../../tests/NativeTests.cpp) · [重現方式](../../README.md)

**DEV-001 已通過工程驗收。** 以同一個 0.1.1.0 安裝版先開 Large.jpg，再由選檔器開 Grid.bmp。視窗保留最後選擇的 BMP。將檢視器設為 150% 後把視窗寬度由 802 縮至 651 像素，倍率維持。回到適合視窗、按最小化並還原後，畫面仍為 Grid.bmp、100%，可見全部四角。故意延遲舊請求的交付順序另由 T1-05 原生測試驗證。[調整後的 150%](evidence/phase-1/resized-150.png) · [最小化還原後](evidence/phase-1/restored.png)
