"""Turn the frames from `dsnroute --frames PREFIX --svg PREFIXfinal.svg` into a GIF.

usage: python scripts/make_gif.py PREFIX OUT.gif

Needs Pillow and rsvg-convert.
"""

import io
import subprocess
import sys
from pathlib import Path

from PIL import Image

WIDTH = 760


def render(path):
    png = subprocess.run(["rsvg-convert", "-w", str(WIDTH), path], capture_output=True, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGB")


def main():
    prefix = Path(sys.argv[1])
    frames = [render(p) for p in sorted(prefix.parent.glob(f"{prefix.name}[0-9][0-9].svg"))]
    # One palette for all frames prevents flicker.
    palette = frames[-1].quantize(48)
    frames = [f.quantize(palette=palette, dither=Image.Dither.NONE) for f in frames]
    durations = [600] * (len(frames) - 1) + [3000]
    frames[0].save(sys.argv[2], save_all=True, append_images=frames[1:], duration=durations, loop=0, optimize=True)


if __name__ == "__main__":
    main()
