"""Generates the layered PSD fixture used by the image tests.

The file is spec-correct (RGB, 8 bit, RLE): a merged composite plus two layer
records (a red 8x4 strip and a blue 4x4 block). ImageMagick reads it as three
frames, which is what the fixture is checked against in the test notes.
"""

import pathlib
import struct

WIDTH = 8
HEIGHT = 8
OUT = pathlib.Path(__file__).resolve().parent.parent / "tests" / "fixtures"


def packbits_row(row):
    out = bytearray()
    i = 0
    n = len(row)
    while i < n:
        run = 1
        while i + run < n and row[i + run] == row[i] and run < 128:
            run += 1
        if run >= 2:
            out.append(257 - run)
            out.append(row[i])
            i += run
        else:
            start = i
            while i < n and (i - start) < 128:
                if i + 1 < n and row[i] == row[i + 1]:
                    break
                i += 1
            length = i - start
            if length == 0:
                length = 1
                i += 1
            out.append(length - 1)
            out += row[start:start + length]
    return bytes(out)


def rle_channel(rows):
    packed = [packbits_row(bytes(row)) for row in rows]
    data = bytearray(struct.pack(">H", 1))
    for row in packed:
        data += struct.pack(">H", len(row))
    for row in packed:
        data += row
    return bytes(data)


def layer_record(top, left, bottom, right, name, channels):
    record = bytearray()
    record += struct.pack(">iiii", top, left, bottom, right)
    record += struct.pack(">H", len(channels))
    for channel_id, data in channels:
        record += struct.pack(">hI", channel_id, len(data))
    record += b"8BIM" + b"norm" + bytes([255, 0, 0, 0])
    extra = bytearray()
    extra += struct.pack(">I", 0)
    extra += struct.pack(">I", 0)
    pascal = bytes([len(name)]) + name.encode("latin-1")
    if len(pascal) % 4 != 0:
        pascal += b"\x00" * (4 - len(pascal) % 4)
    extra += pascal
    record += struct.pack(">I", len(extra)) + extra
    return bytes(record)


def build():
    red_rows = [[(255, 0, 0)] * WIDTH for _ in range(4)]
    blue_rows = [[(0, 0, 255)] * 4 for _ in range(4)]

    red_channels = []
    alpha = rle_channel([[255] * WIDTH for _ in range(4)])
    red_channels.append((-1, alpha))
    for channel in range(3):
        red_channels.append((channel, rle_channel(
            [[px[channel] for px in row] for row in red_rows])))

    blue_channels = []
    alpha = rle_channel([[255] * 4 for _ in range(4)])
    blue_channels.append((-1, alpha))
    for channel in range(3):
        blue_channels.append((channel, rle_channel(
            [[px[channel] for px in row] for row in blue_rows])))

    layer1 = layer_record(0, 0, 4, WIDTH, "red", red_channels)
    layer2 = layer_record(4, 0, 8, 4, "blue", blue_channels)
    layer_info = struct.pack(">h", 2) + layer1 + layer2
    for channels in (red_channels, blue_channels):
        for channel_id, data in channels:
            layer_info += data
    layer_info = struct.pack(">I", len(layer_info)) + layer_info
    layer_and_mask = layer_info + struct.pack(">I", 0)
    layer_and_mask = struct.pack(">I", len(layer_and_mask)) + layer_and_mask

    composite = [[(0, 128, 0)] * WIDTH for _ in range(HEIGHT)]
    for y in range(4):
        for x in range(WIDTH):
            composite[y][x] = (255, 0, 0)
    for y in range(4, 8):
        for x in range(4):
            composite[y][x] = (0, 0, 255)

    image_data = struct.pack(">H", 1)
    packed_rows = []
    for channel in range(3):
        for row in composite:
            packed_rows.append(packbits_row(bytes(px[channel] for px in row)))
    for packed in packed_rows:
        image_data += struct.pack(">H", len(packed))
    for packed in packed_rows:
        image_data += packed

    header = (b"8BPS" + struct.pack(">H", 1) + b"\x00" * 6 +
              struct.pack(">HIIHH", 3, HEIGHT, WIDTH, 8, 3))
    data = (header + struct.pack(">I", 0) + struct.pack(">I", 0) +
            layer_and_mask + image_data)
    path = OUT / "psd-layered.psd"
    path.write_bytes(data)
    print("wrote", path, len(data), "bytes")


if __name__ == "__main__":
    build()