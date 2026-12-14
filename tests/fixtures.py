"""Create isolated Windows album test fixtures. Requires Pillow."""
from argparse import ArgumentParser
from datetime import datetime, timezone
from hashlib import sha256
from io import BytesIO
from struct import pack
from pathlib import Path
from random import Random
from shutil import copyfile
from tempfile import mkdtemp
from xml.sax.saxutils import quoteattr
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


def build_formats(base):
    albums = base / "F-FORMATS"
    mixed = albums / "Mixed"
    mixed.mkdir(parents=True)
    svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 160 80">'
           '<rect x="40" y="20" width="80" height="40" fill="red"/></svg>')
    (mixed / "P1.SvG").write_text(svg, encoding="utf-8")
    alpha = Image.new("RGBA", (640, 320), (0, 0, 0, 0))
    ImageDraw.Draw(alpha).rectangle((160, 80, 479, 239), fill=(255, 0, 0, 128))
    alpha.save(mixed / "P2.WeBp", lossless=True)
    frames = [Image.new("RGB", (320, 160), color) for color in ("red", "blue")]
    frames[0].save(mixed / "P3.GiF", save_all=True, append_images=frames[1:], duration=200, loop=0)
    for name in ("P2-extra.JPG", "P4.jpeg", "P5.BmP", "P6.jpg", "P6.png", "P10.PNG"):
        picture(mixed / name, name)
    for name, hour in (("P1.SvG", 7), ("P2.WeBp", 9), ("P2-extra.JPG", 4), ("P3.GiF", 1),
                       ("P4.jpeg", 6), ("P5.BmP", 5), ("P6.jpg", 2), ("P6.png", 6), ("P10.PNG", 3)):
        set_hour(mixed / name, hour)
    (mixed / "P99.txt").write_text("ignore")
    for name in ("P1.SvG", "P2.WeBp", "P3.GiF"):
        single = albums / (Path(name).suffix[1:].lower() + "-only")
        single.mkdir()
        copyfile(mixed / name, single / name)
    fallback = albums / "Fallback"
    fallback.mkdir()
    (fallback / "P9.svg").write_bytes(b"not an svg")
    (fallback / "P10.gif").write_bytes(b"GIF89a" + b"\0" * 15)
    (fallback / "P11.svg").write_text(svg[:-6])
    (fallback / "P8.webp").write_bytes(b"bad webp")
    frames[0].save(fallback / "P7.webp", quality=90)
    probes = base / "F-CODECS"
    probes.mkdir()
    frames[0].save(probes / "animated.webp", save_all=True, append_images=frames[1:], duration=200, lossless=True)
    frames[0].save(probes / "static.gif")
    (probes / "external.svg").write_text(
        '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="80" height="40">'
        f'<image width="80" height="40" xlink:href={quoteattr((mixed / "P10.PNG").resolve().as_posix())}/></svg>',
        encoding="utf-8")
    (probes / "entity.svg").write_text('<!DOCTYPE svg [<!ENTITY e "test">]>' + svg)
    (probes / "bom.svg").write_text(svg, encoding="utf-8-sig")
    (probes / "comment.svg").write_text('<!-- <!ENTITY text "not a declaration"> -->' + svg)
    (probes / "nested.svg").write_text('<svg width="1" height="1">' + '<g>' * 256 + '</g>' * 256 + '</svg>')
    (probes / "cycle.svg").write_text('<svg width="16" height="16"><g id="r"><use href="#r"/></g></svg>')
    (probes / "expanded.svg").write_text(
        '<svg width="16" height="16"><defs><g id="g0"><rect width="4" height="4"/></g>' +
        ''.join(f'<g id="g{i}"><use href="#g{i-1}"/><use href="#g{i-1}"/></g>' for i in range(1, 16)) +
        '</defs><use href="#g15"/></svg>')
    (probes / "doctype.svg").write_text('<!DOCTYPE svg PUBLIC "-//W3C//DTD SVG 1.1//EN" '
                                        '"http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd">' + svg)
    (probes / "reuse.svg").write_text('<svg width="160" height="80"><defs><rect id="r" width="80" '
                                      'height="40" fill="red"/></defs><use href="#r" x="40" y="20"/></svg>')
    # The first GIF rectangle occupies only part of the logical screen.
    frame = BytesIO()
    Image.new("RGB", (120, 60), "red").save(frame, format="GIF")
    raw = bytearray(frame.getvalue())
    raw[6:10] = pack("<HH", 240, 180)
    descriptor = 13 + 3 * 2 ** ((raw[10] & 7) + 1)
    assert raw[descriptor] == 0x2c
    raw[descriptor+1:descriptor+5] = pack("<HH", 60, 30)
    (probes / "offset.gif").write_bytes(raw)
    photo = Image.new("RGB", (400, 200), "red")
    draw = ImageDraw.Draw(photo)
    for x, y, color in ((200, 0, "lime"), (0, 100, "blue"), (200, 100, "white")):
        draw.rectangle((x, y, x+199, y+99), fill=color)
    for orientation in range(1, 9):
        exif = Image.Exif()
        exif[274] = orientation
        photo.save(probes / f"orientation{orientation}.webp", exif=exif, lossless=True)
    # A little-endian TIFF header with the optional JPEG-style Exif prefix.
    tiff = b"II" + pack("<HIHHHIHHI", 42, 8, 1, 274, 3, 1, 6, 0, 0)
    photo.save(probes / "little.webp", exif=b"Exif\0\0" + tiff, lossless=True)
    photo.save(probes / "bad-offset.webp", exif=b"II*\x00\xf0\xff\xff\xff", lossless=True)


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
    # Each 5 x 5 source block has one black column. At fit size it should
    # contribute 20% of the output regardless of the column's position.
    stripes = Image.frombytes("L", (4000, 1), bytes(0 if x % 5 == (x // 5) % 5 else 255 for x in range(4000)))
    stripes = stripes.resize((4000, 3000), Image.Resampling.NEAREST)
    stripes.save(view / "FineLines.png")
    stripes.save(view / "FineLines.jpg", quality=98)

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
    build_formats(base)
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
