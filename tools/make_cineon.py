"""Generates a spec-correct Cineon fixture (10-bit packed RGB)."""

import pathlib
import struct

OUT = pathlib.Path(__file__).resolve().parent.parent / "tests" / "data" / "formats"

WIDTH = 8
HEIGHT = 4


def build():
    header = bytearray(1024)
    struct.pack_into(">I", header, 0, 0x802A5FD7)     # magic
    struct.pack_into(">I", header, 4, 4)              # version 4
    name = b"cin-10bit.cin"
    header[8:8 + len(name)] = name
    struct.pack_into(">I", header, 132, 1024)         # file header size
    struct.pack_into(">I", header, 136, 0)            # industry header size
    struct.pack_into(">I", header, 140, 0)            # user header size
    header[144] = 0                                   # orientation
    header[145] = 3                                   # channels
    # Channel info: two-byte designator + two-byte bit depth, one per channel.
    for index, designator in enumerate((b"\x00\x00", b"\x00\x01", b"\x00\x02")):
        base = 146 + index * 4
        header[base:base + 2] = designator
        struct.pack_into(">H", header, base + 2, 10)
    # Image data section.
    struct.pack_into(">I", header, 192, 0)            # min data value
    struct.pack_into(">I", header, 196, 1023)         # max data value
    struct.pack_into(">f", header, 200, 0.0)          # min quantity
    struct.pack_into(">f", header, 204, 1.0)          # max quantity
    struct.pack_into(">I", header, 208, WIDTH)
    struct.pack_into(">I", header, 212, HEIGHT)

    # Pixel words: three 10-bit samples MSB-aligned in one 32-bit word.
    words = bytearray()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            r = (x * 1023) // max(WIDTH - 1, 1)
            g = (y * 1023) // max(HEIGHT - 1, 1)
            b = 1023 - r
            word = (r << 22) | (g << 12) | (b << 2)
            words += struct.pack(">I", word)

    # Independent reference: the same formulas in 8-bit form.
    ref = bytearray()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            r = (x * 1023) // max(WIDTH - 1, 1)
            g = (y * 1023) // max(HEIGHT - 1, 1)
            b = 1023 - r
            ref += bytes([(r >> 2) & 0xFF, (g >> 2) & 0xFF, (b >> 2) & 0xFF])
    (OUT / "cineon_10bit_8x4.cin.rgb24").write_bytes(bytes(ref))

    path = OUT / "cineon_10bit_8x4.cin"
    path.write_bytes(bytes(header) + bytes(words))
    print("wrote", path, 1024 + len(words), "bytes")


if __name__ == "__main__":
    build()