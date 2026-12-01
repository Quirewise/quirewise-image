#!/usr/bin/env python3
"""Generates deterministic 16-bit PSD/PSB/SGI fixtures for the image tests.

The source image is a fixed 16x16 RGB gradient. Each 16-bit sample is
``v8 * 257`` so that the correct 16 -> 8 conversion is exactly ``v8`` and the
tests can compare against the reference plane byte for byte.

Run from the package root:

    python tools/make_format_fixtures.py
"""

import hashlib
import pathlib
import struct

WIDTH = 16
HEIGHT = 16


def gradient():
    rows = []
    for y in range(HEIGHT):
        row = []
        for x in range(WIDTH):
            row.append((x * 17, y * 17, 255 - x * 17))
        rows.append(row)
    return rows


def reference(rows):
    out = bytearray()
    for row in rows:
        for r, g, b in row:
            out.extend((r, g, b))
    return bytes(out)


def samples(rows):
    """Planar 16-bit big-endian samples, ``v8 * 257``."""
    planes = [bytearray(), bytearray(), bytearray()]
    for row in rows:
        for channel in range(3):
            for value in row:
                sample = value[channel] * 257
                planes[channel].extend(struct.pack(">H", sample))
    return b"".join(bytes(plane) for plane in planes)


def psd(version):
    header = bytearray()
    header += b"8BPS"
    header += struct.pack(">H", version)
    header += b"\x00" * 6
    header += struct.pack(">H", 3)          # channels
    header += struct.pack(">I", HEIGHT)
    header += struct.pack(">I", WIDTH)
    header += struct.pack(">H", 16)         # depth
    header += struct.pack(">H", 3)          # RGB color mode
    if version == 1:
        header += struct.pack(">I", 0)      # color mode data
        header += struct.pack(">I", 0)      # image resources
        header += struct.pack(">I", 0)      # layer and mask info
    else:
        header += struct.pack(">I", 0)      # color mode data
        header += struct.pack(">I", 0)      # image resources
        header += struct.pack(">Q", 0)      # layer and mask info (64-bit)
    header += struct.pack(">H", 0)          # compression: raw
    header += samples(gradient())
    return bytes(header)


def sgi():
    header = bytearray(512)
    struct.pack_into(">H", header, 0, 474)   # magic
    header[2] = 0                            # storage: raw
    header[3] = 2                            # bytes per channel
    struct.pack_into(">H", header, 4, 3)     # dimension
    struct.pack_into(">H", header, 6, WIDTH)
    struct.pack_into(">H", header, 8, HEIGHT)
    struct.pack_into(">H", header, 10, 3)    # channels
    struct.pack_into(">I", header, 16, 65535)
    name = b"synthetic-16bit"
    header[24:24 + len(name)] = name
    payload = bytearray()
    for channel in range(3):
        for source_row in range(HEIGHT):
            y = HEIGHT - 1 - source_row
            for x in range(WIDTH):
                payload.extend(struct.pack(">H", gradient()[y][x][channel] * 257))
    return bytes(header) + bytes(payload)


def main():
    root = pathlib.Path(__file__).resolve().parent.parent
    out = root / "tests" / "data" / "formats"
    out.mkdir(parents=True, exist_ok=True)

    rows = gradient()
    ref = reference(rows)
    (out / "rgb16_16x16.rgb24").write_bytes(ref)
    (out / "psd16_16x16.psd").write_bytes(psd(1))
    (out / "psb16_16x16.psb").write_bytes(psd(2))
    (out / "sgi16_16x16.sgi").write_bytes(sgi())
    print("reference sha256:", hashlib.sha256(ref).hexdigest())
    for name in ("rgb16_16x16.rgb24", "psd16_16x16.psd",
                 "psb16_16x16.psb", "sgi16_16x16.sgi"):
        data = (out / name).read_bytes()
        print("%-22s %6d bytes  sha256=%s" % (name, len(data),
                                              hashlib.sha256(data).hexdigest()[:16]))


if __name__ == "__main__":
    main()