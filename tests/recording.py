"""Assemble timestamped WinUI test frames while preserving the recorded window sizes."""
import argparse
import csv
from pathlib import Path

from PIL import Image


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    with (args.capture / "frames.csv").open(encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    frames = []
    for row in rows:
        with Image.open(args.capture / "frames" / row["file"]) as frame:
            frames.append(frame.convert("RGB"))
    size = max(frame.width for frame in frames), max(frame.height for frame in frames)
    movie = []
    for frame in frames:
        canvas = Image.new("RGB", size, "#383838")
        canvas.paste(frame, (0, 0))
        movie.append(canvas)
    timestamps = [round(float(row["ms"])) for row in rows]
    durations = [max(1, b - a) for a, b in zip(timestamps, timestamps[1:])]
    durations.append(durations[-1])
    movie[0].save(args.destination, save_all=True, append_images=movie[1:], duration=durations, loop=0, lossless=True)


if __name__ == "__main__":
    main()
