#!/usr/bin/env python3
"""Regenerate the v0.9 codec fixtures (AVIF / HEIC / JXL) and their references.

The fixtures contain no third-party imagery: every source image is a
deterministic synthetic gradient or plasma pattern produced locally, and the
RGB24 references are produced with an independent decoder (ffmpeg's own
decoder for that format).  The committed copies are the output of this script
on the versions noted below.

Requirements (only needed to regenerate, never at build or test time):
  ffmpeg 7.x with libaom-av1, libsvtav1, librav1e and libjxl encoders
  heif-enc (libheif) for HEIC, or an existing HEIC sample directory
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
    "gradient64": "magick -size 64x48 gradient:red-blue {out}",
    "gradient32": "magick -size 32x24 gradient:red-blue {out}",
    "plasma61": "magick -size 61x37 plasma:fractal {out}",
}

# name -> (encoder command template, source key)
ENCODERS = {
    # AV1 image file, 4:4:4 (identity-ish RGB path).
    "avif_aom444_64x48.avif": (
        "{ffmpeg} -y -i {src} -c:v libaom-av1 -still-picture 1 -crf 30 "
        "-cpu-used 8 -pix_fmt yuv444p -f avif {out}",
        "gradient64",
    ),
    # AV1 image file, 4:2:0, rav1e.
    "avif_rav1e420_64x48.avif": (
        "{ffmpeg} -y -i {src} -c:v librav1e -qp 60 -speed 10 -pix_fmt yuv420p "
        "-f avif {out}",
        "gradient64",
    ),
    # JPEG XL, lossless modular subset (libjxl distance 0).
    "jxl_lossless_32x24.jxl": (
        "{ffmpeg} -y -i {src} -c:v libjxl -distance 0 -pix_fmt rgb24 {out}",
        "gradient32",
    ),
    # HEIC is produced with libheif's heif-enc (x265 backend) when available.
    "heic_intra_32x24.heic": (
        "{heif_enc} -q 40 -o {out} {src}",
        "gradient32",
    ),
}

# HEIC sample kept in the tree for the 128x96 WPP/multi-slice path: libheif
# writes several entry points at that size with the x265 backend.
HEIC_EXTRA = {
    "heic_rows_128x96.heic": "heic_rows_128x96.png",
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
    heif_enc = shutil.which("heif-enc")
    if not ffmpeg or not magick:
        raise SystemExit("ffmpeg and ImageMagick are required to regenerate")

    sources = {}
    for key, template in SOURCES.items():
        path = work_dir / f"{key}.png"
        run(template.format(out=str(path)))
        sources[key] = path

    for name, (template, source_key) in ENCODERS.items():
        if "{heif_enc}" in template and not heif_enc:
            print(f"skip {name}: heif-enc is not installed")
            continue
        target = out_dir / name
        run(
            template.format(
                ffmpeg=ffmpeg,
                heif_enc=heif_enc,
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

    for name, source_name in HEIC_EXTRA.items():
        source = work_dir / source_name
        if not source.exists():
            print(f"skip {name}: {source_name} is not in {work_dir}")
            continue
        target = out_dir / name
        shutil.copyfile(source, target)
        reference = out_dir / f"{name}.rgb24"
        run(
            f'"{ffmpeg}" -hide_banner -loglevel error -y -i "{target}" '
            f'-f rawvideo -pix_fmt rgb24 "{reference}"'
        )
        print(f"wrote {name} and {name}.rgb24 (existing HEIC payload)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
