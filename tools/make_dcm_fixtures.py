#!/usr/bin/env python3
"""Builds minimal explicit-VR little-endian DICOM fixtures for decoder tests.

Run from the package root:

    python tools/make_dcm_fixtures.py

It writes `tests/data/formats/dcm-*.dcm` plus the expected RGB24 planes.
The values are synthetic; the 16-bit samples are `v8 * 257` so the 16 -> 8
conversion must reproduce `v8` exactly.
"""

import pathlib
import struct


def element(group, tag, vr, value):
    payload = value if isinstance(value, bytes) else value.encode("latin-1")
    if len(payload) % 2:
        payload += b"\x00" if vr in ("UI", "OB", "OW", "UN") else b" "
    head = struct.pack("<HH", group, tag) + vr.encode("latin-1")
    if vr in ("OB", "OW", "SQ", "UN", "UT"):
        head += b"\x00\x00" + struct.pack("<I", len(payload))
    else:
        head += struct.pack("<H", len(payload))
    return head + payload


def build(rows, cols, samples, bits, photometric, pixels, planar=0):
    out = bytearray(128)
    out += b"DICM"
    out += element(0x0002, 0x0010, "UI", "1.2.840.10008.1.2.1")
    dataset = bytearray()
    dataset += element(0x0028, 0x0002, "US", struct.pack("<H", samples))
    dataset += element(0x0028, 0x0004, "CS", photometric)
    if samples == 3:
        dataset += element(0x0028, 0x0006, "US", struct.pack("<H", planar))
    dataset += element(0x0028, 0x0010, "US", struct.pack("<H", rows))
    dataset += element(0x0028, 0x0011, "US", struct.pack("<H", cols))
    dataset += element(0x0028, 0x0100, "US", struct.pack("<H", bits))
    dataset += element(0x0028, 0x0101, "US", struct.pack("<H", bits))
    dataset += element(0x0028, 0x0102, "US",
                       struct.pack("<H", 7 if bits == 8 else 15))
    dataset += element(0x0028, 0x0103, "US", struct.pack("<H", 0))
    payload = pixels
    if len(payload) % 2:
        payload += b"\x00"
    dataset += element(0x7FE0, 0x0010, "OW", payload)
    out += dataset
    return bytes(out)


def main():
    root = pathlib.Path(__file__).resolve().parent.parent
    out = root / "tests" / "data" / "formats"
    out.mkdir(parents=True, exist_ok=True)
    rows, cols = 4, 5

    gray = bytes(((x * 13 + y * 7) & 0xFF) for y in range(rows)
                 for x in range(cols))
    (out / "dcm-gray8_5x4.dcm").write_bytes(
        build(rows, cols, 1, 8, "MONOCHROME2", gray))
    (out / "dcm-gray8_5x4.rgb24").write_bytes(
        b"".join(bytes([v, v, v]) for v in gray))

    rgb16 = bytearray()
    expected = bytearray()
    for y in range(rows):
        for x in range(cols):
            for channel in range(3):
                value8 = (x * 17 + y * 9 + channel * 60) & 0xFF
                rgb16 += struct.pack("<H", value8 * 257)
                expected.append(value8)
    (out / "dcm-rgb16_5x4.dcm").write_bytes(
        build(rows, cols, 3, 16, "RGB", bytes(rgb16)))
    (out / "dcm-rgb16_5x4.rgb24").write_bytes(bytes(expected))
    print("wrote dcm fixtures to", out)


if __name__ == "__main__":
    main()