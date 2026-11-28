"""Create isolated Windows album test fixtures. Requires Pillow."""
from argparse import ArgumentParser
from datetime import datetime, timezone
from hashlib import sha256
from pathlib import Path
from random import Random
from shutil import copyfile
from tempfile import mkdtemp
import os

from PIL import Image, ImageDraw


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


def build_small(base):
    view = base / "F-VIEW"
    lib = base / "F-LIB"
    album_hours = {1: 14, 2: 9, 3: 11, 4: 9, 10: 7}
    photo_hours = {1: 12, 2: 8, 3: 13, 4: 10, 10: 10}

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
    Image.new("P", (3, 3)).save(base / "Disguised.jpg", format="GIF")
    return base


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
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--parent", type=Path, required=True)
    parser.add_argument("--perf", action="store_true")
    args = parser.parse_args()
    args.parent.mkdir(parents=True, exist_ok=True)
    base = Path(mkdtemp(dir=args.parent, prefix="HFA-perf-" if args.perf else "HFA-fixture-"))
    print(build_perf(base) if args.perf else build_small(base))
