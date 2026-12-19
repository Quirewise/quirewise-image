#!/usr/bin/env python3
"""Regenerate the in-tree JPEG XL fixture and its reference.

The fixtures contain no third-party imagery: every source image is a
deterministic synthetic gradient or plasma pattern produced locally, and the
RGB24 references are produced with an independent decoder (ffmpeg's own
decoder for that format).  The committed copies are the output of this script
on the versions noted below.

AVIF and HEIC fixtures are no longer produced here: their codecs and fixtures
live in the standalone quirewise-av1/quirewise-hevc/quirewise-heif repositories
(see tests/data/PROVENANCE.md and tests/data/heif/). This script only keeps
the JPEG XL fixture that is decoded through the standalone JXL package.

Requirements (only needed to regenerate, never at build or test time):
  ffmpeg 7.x with the libjxl encoder
  ImageMagick (to make the source patterns)

Usage:
  python tools/make_codec_fixtures.py --out tests/data/formats --work .codec-work
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
from pathlib import Path

SOURCES = {
    "gradient32": "magick -size 32x24 gradient:red-blue {out}",
}

# name -> (encoder command template, source key)
ENCODERS = {
    # JPEG XL, lossless modular subset (libjxl distance 0).
    "jxl_lossless_32x24.jxl": (
        "{ffmpeg} -y -i {src} -c:v libjxl -distance 0 -pix_fmt rgb24 {out}",
        "gradient32",
    ),
}


def run(cmd: str) -> None:
    subprocess.run(cmd, shell=True, check=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default="tests/data/formats")
    parser.add_argument("--work", default=".codec-work")
    args = parser.parse_args()

    out_dir = Path(args.out).resolve()
    work_dir = Path(args.work).resolve()
    work_dir.mkdir(parents=True, exist_ok=True)
    out_dir.mkdir(parents=True, exist_ok=True)

    ffmpeg = shutil.which("ffmpeg")
    magick = shutil.which("magick") or shutil.which("convert")
    if not ffmpeg or not magick:
        raise SystemExit("ffmpeg and ImageMagick are required to regenerate")

    sources = {}
    for key, template in SOURCES.items():
        path = work_dir / f"{key}.png"
        run(template.format(out=str(path)))
        sources[key] = path

    for name, (template, source_key) in ENCODERS.items():
        target = out_dir / name
        run(
            template.format(
                ffmpeg=ffmpeg,
                src=sources[source_key],
                out=target,
            )
        )
        reference = out_dir / f"{name}.rgb24"
        run(
            f'"{ffmpeg}" -hide_banner -loglevel error -y -i "{target}" '
            f'-f rawvideo -pix_fmt rgb24 "{reference}"'
        )
        print(f"wrote {name} and {name}.rgb24")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
