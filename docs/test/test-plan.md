# 測試基線與共用資料

三階段共用同一批可辨認的圖片、目錄及 UTC 修改時間。以下為實作後要執行的案例與量測方法。每次驗收另記實際結果。[系統架構](../architecture/overview.md) · [需求對照](../acceptance/coverage.md)

## 環境與測試層次

| 層次 | 執行方式 | 觀察值 |
| --- | --- | --- |
| 單元 | 以 C++ 測試排序、視窗尺寸計算與播放控制器。注入單調時鐘、可手動交付的計時回呼與解碼結果 | 比較具體尺寸、圖片身分、有序清單及毫秒時間線 |
| 整合 | 在獨立的本機應用資料目錄，以真實 NTFS 測試樹、圖片解碼器和磁碟上的 SQLite 執行。另注入列舉、寫入及發佈失敗 | 檢查關閉重開後的資料、版本指標、縮圖、讀取計數及查詢計畫 |
| Windows 桌面 | 以一般使用者開啟當次 Release x64 的單檔 EXE 或開發用 MSIX，操作真實 WinUI 視窗、選擇器、拖桿及實體或 UI 自動化鍵盤輸入。計時使用隔離的 WinUI 桌面測試版 | 保存顯示內容、焦點行為、事件時間線及效能原始樣本 |

記錄 Windows 11 版本、CPU、RAM、磁碟、螢幕縮放、建置提交、SDK 與 SQLite 版本。每個會變動檔案或設定的案例使用新建或複製的測試樹，初始設定為空。權限、離線及刪檔測試僅作用於該次測試資料。

## 小型資料集

下列範例使用 Windows、Python 3.12 與 Pillow。每次建立獨立暫存目錄並輸出其路徑。`F-VIEW` 放置可目視辨認方向及四角的圖片，`F-LIB` 用於樹形、排序與播放，`庫外` 用於直接開圖。

```python
from datetime import datetime, timezone
from pathlib import Path
from tempfile import mkdtemp
import os

from PIL import Image, ImageDraw

base = Path(mkdtemp(prefix="HFA-fixture-"))
view = base / "F-VIEW"
lib = base / "F-LIB"
album_hours = {1: 14, 2: 9, 3: 11, 4: 9, 10: 7}
photo_hours = {1: 12, 2: 8, 3: 13, 4: 10, 10: 10}

def picture(path, label, size=(320, 180), transparent=False, exif6=False):
    path.parent.mkdir(parents=True, exist_ok=True)
    mode, background = ("RGBA", (0, 0, 0, 0)) if transparent else ("RGB", "white")
    image = Image.new(mode, size, background)
    draw = ImageDraw.Draw(image)
    w, h = size
    for x, y, color in [(0, 0, "red"), (w-32, 0, "green"),
                        (0, h-32, "blue"), (w-32, h-32, "orange")]:
        draw.rectangle((x, y, x+31, y+31), fill=color)
    cx, cy = w // 2, h // 2
    draw.polygon([(cx, cy-32), (cx-24, cy), (cx+24, cy)], fill="purple")
    draw.text((cx-20, cy+8), label, fill="black")
    if exif6:
        exif = Image.Exif()
        exif[274] = 6
        image.transpose(Image.Transpose.ROTATE_90).save(path, exif=exif)
    else:
        image.save(path)

def set_hour(path, hour):
    stamp = datetime(2025, 1, 2, hour, tzinfo=timezone.utc).timestamp()
    os.utime(path, (stamp, stamp))

picture(view / "Wide.JPG", "WIDE", (1600, 900))
picture(view / "Portrait.jpeg", "UP", (900, 1600), exif6=True)
picture(view / "Alpha.png", "ALPHA", (600, 600), transparent=True)
picture(view / "Grid.bmp", "BMP", (800, 600))
picture(view / "Large.jpg", "LARGE", (6000, 4000))
Image.new("RGB", (8192, 2), "teal").save(view / "Panorama.png")

for number, album_hour in album_hours.items():
    album = lib / "甲" / "行程" / f"卷{number}"
    if number == 3:
        for n, photo_hour in photo_hours.items():
            photo = album / f"P{n}.jpg"
            picture(photo, f"A-P{n}")
            set_hour(photo, photo_hour)
    else:
        photo = album / "Only.png"
        picture(photo, f"A-{number}")
        set_hour(photo, 15)
    set_hour(album, album_hour)

for folder in ["空白", "旁檔", "損壞"]:
    (lib / "甲" / folder).mkdir()
(lib / "甲" / "旁檔" / "說明.txt").write_text("notes", encoding="utf-8")
(lib / "甲" / "損壞" / "Broken.jpg").write_bytes(b"broken image")
picture(lib / "乙" / "行程" / "卷3" / "P3.jpg", "B-P3")
for n in (1, 2):
    picture(base / "庫外" / f"Outside{n}.png", f"OUT-{n}")
print(base)
```

`甲` 應有 5 冊、9 張圖片，`乙` 應有 1 冊、1 張圖片。「行程」是分組。兩個「卷3」同名，其中的 `P3.jpg` 分別顯示 `A-P3` 與 `B-P3`。甲／行程各目錄及冊內圖片的最後寫入時間均在同一個 UTC 日。目錄時間於建立內容後獨立設定。卷2 與卷4 的目錄時間相同，P4 與 P10 的檔案時間相同。這組資料可檢出混用目錄與圖片時間、截掉時分或平手順序錯誤。

| 模式 | 甲／行程的目錄順序（卷號） | 甲／行程／卷3 的圖片順序（P 號） | 卷3 封面 |
| --- | --- | --- | --- |
| 名稱降序 | 10、4、3、2、1 | 10、4、3、2、1 | P10.jpg |
| 名稱升序 | 1、2、3、4、10 | 1、2、3、4、10 | P1.jpg |
| 修改日期升序 | 10、2、4、3、1 | 2、4、10、1、3 | P2.jpg |
| 修改日期降序 | 1、3、2、4、10 | 3、1、4、10、2 | P3.jpg |

## 混合格式資料集

用 `python tests/fixtures.py --parent build/qa` 建立隔離測試資料。Pillow 需能寫入 WebP。`F-FORMATS` 有五冊，分別為 Mixed、三個只含一種新格式的相冊，以及優先候選檔損壞的 Fallback。另用 `F-CODECS` 檢查動畫 WebP、單幀 GIF、外部圖片與 XML 實體。原有的 `F-LIB` 冊數及張數保持不變。

| Mixed 排序 | 冊內順序，最前一張為封面 |
| --- | --- |
| 名稱升序 | P1.SvG、P2.WeBp、P2-extra.JPG、P3.GiF、P4.jpeg、P5.BmP、P6.jpg、P6.png、P10.PNG |
| 名稱降序 | P10.PNG、P6.png、P6.jpg、P5.BmP、P4.jpeg、P3.GiF、P2-extra.JPG、P2.WeBp、P1.SvG |
| 修改日期升序 | P3.GiF、P6.jpg、P10.PNG、P2-extra.JPG、P5.BmP、P4.jpeg、P6.png、P1.SvG、P2.WeBp |
| 修改日期降序 | P2.WeBp、P1.SvG、P4.jpeg、P6.png、P5.BmP、P2-extra.JPG、P10.PNG、P6.jpg、P3.GiF |

兩種日期排序下，同時間的 `P4.jpeg` 都排在 `P6.png` 前面。名稱升序時 `P2.WeBp` 必須在 `P2-extra.JPG` 前面，可驗證副檔名前的句點沒有影響主檔名順序。旁檔 `P99.txt` 不入列。

## 大型資料集

以下程式可獨立執行，會在新的暫存目錄中產生 100 張可重現的 JPEG 母圖、SHA-256 清單與 `F-PERF`。每冊 100 張、共 100 冊。測試前記錄 Python、Pillow 版本及資料大小，使用同一組母圖複測。

```python
from hashlib import sha256
from pathlib import Path
from random import Random
from shutil import copyfile
from tempfile import mkdtemp

from PIL import Image

def build_perf(base, albums=100, photos=100):
    masters = base / "masters"
    masters.mkdir()
    manifest = []
    for number in range(1, 101):
        pixels = Random(number).randbytes(320 * 180 * 3)
        image = Image.frombytes("RGB", (320, 180), pixels)
        master = masters / f"M{number:03d}.jpg"
        image.resize((1920, 1080), Image.Resampling.BILINEAR).save(master, quality=85)
        manifest.append(f"{sha256(master.read_bytes()).hexdigest()}  {master.name}")
    (base / "SHA256.txt").write_text("\n".join(manifest) + "\n", encoding="ascii")
    root = base / "F-PERF"
    root.mkdir()
    for a in range(1, albums + 1):
        album = root / f"A{a:03d}"
        album.mkdir()
        for p in range(1, photos + 1):
            number = 1 + ((a + p - 2) % 100)
            copyfile(masters / f"M{number:03d}.jpg", album / f"P{p:03d}.jpg")
    return root

if __name__ == "__main__":
    print(build_perf(Path(mkdtemp(prefix="HFA-perf-"))))
```

## 讀取效能量測

基準機為 Windows 11 x64、至少 4 個實體核心、16 GB RAM、本機 NTFS SSD、1920 × 1080、100% 縮放、60 Hz。使用 Release x64、接上電源，記錄實際硬體。以下數字為本設計採用的驗收預算，須由實作量測。

1. 建立 `F-PERF`，根下為 `A001` 至 `A100` 共 100 冊，每冊直接放 `P001.jpg` 至 `P100.jpg`，共 10,000 張。使用同一組 100 張 1920 × 1080 JPEG 母圖。第 `a` 冊第 `p` 張取母圖 `1 + ((a + p − 2) mod 100)`，使用實體檔案複本。保存母圖 SHA-256 清單、總位元組及副本產生方式供重測。
2. 完成一次建庫，另記冷建庫時間與資料庫大小。所有根均有成功版本且沒有待處理更新時退出再開。在相冊初始化前啟用 I/O 計數，從啟動到根清單可用，來源目錄列舉及原圖開啟均須為零。保留背景工作的計數至本輪結束。正式量測前先走一次相同路徑，暖機耗時排除。
3. 每個動作測 30 次，依次從 `A001` 到 `A030`。每輪從已有索引的新程序開始，讓作業系統保留暖檔案快取，預先開啟相冊庫並停在根清單。開大圖前先將該圖捲入可見範圍。記錄下表起訖的單調時間戳與計數，排除安裝、定位、輸入等待或背景建庫的時間。P95 為每組 30 筆由小到大第 29 筆。

| 動作 | 起訖事件 | P95 預算 | 每次熱讀的來源 I/O |
| --- | --- | --- | --- |
| 選 `F-PERF` 根 | 選取根 → 首屏 12 個相冊的名稱與快取封面皆顯示。此項基準測試使用手動每頁 12 個，測試視窗須能完整容納。自動分頁另依 T2-14 量測 | ≤ 300 ms | 來源目錄列舉 0、開啟原圖 0 |
| 進入指定相冊 | 選取相冊 → 依可用網格計算的首頁圖片中繼資料完成繫結，逐輪以 `page_size` 記錄數量 | ≤ 100 ms | 僅列舉該冊一次。清單就緒後依可見位置讀縮圖，翻完所有頁後仍只列舉一次 |
| 開啟 `P050.jpg` | 按圖片 → 大圖首次提交到顯示畫面 | ≤ 350 ms | 來源目錄列舉 0，讀當張及依排序緊接的一張。首屏計時不等預讀，開檔統計等預讀完成後須為 2 |

各階段分別記錄來源目錄列舉與開檔數，縮圖讀取與檢視器的大圖讀取分開計算。v3 以 `EXPLAIN QUERY PLAN` 核對同層節點、相冊路徑及封面查詢。對首次匯入另記封面讀取數、資料庫內圖片項目數及位元組數。有效測試圖的讀取數應等於相冊數。新舊版本使用同一組來源及獨立空索引。

## 播放量測

`shown` 記錄當張開始計時的單調時間。新圖在繫結後第一個繪製回呼計時，已在畫面的圖則在開始播放或方向鍵重設時記錄。日誌另存工作階段、請求序號、檔名、按鍵、到期換圖 `expired` 及末張待命 `held`。

假時鐘可以精確檢查到期前 1 ms、到期時和已取消的舊回呼。桌面測試另以錄影辨認圖片及視覺切換。對預解碼已就緒的圖片，從當張計時起點到下張 `shown`（末張到 `held`）不得提早，額外延遲 P95 預算為 150 ms。慢速解碼案例單獨驗證每張獲得完整時長。
