"""Generates a spec-derived PDB (Palm ImageViewer) fixture.

Layout used by the reader: 78-byte database header, two record entries
(offset + attribute), then one record with a 32-byte name, version/type/width/
height as big-endian 16-bit values and a 1-bit MSB-first bitmap.
"""

import pathlib
import struct

OUT = pathlib.Path(__file__).resolve().parent.parent / "tests" / "data" / "formats"
WIDTH = 8
HEIGHT = 4
NAME = b"pdb-8x4.pdb"


def build():
    row_bytes = (WIDTH + 7) // 8
    bitmap = bytearray()
    reference = bytearray()
    for y in range(HEIGHT):
        bits = 0
        for x in range(WIDTH):
            # A vertical gradient: left half ink on the upper rows.
            ink = x < (WIDTH // 2) and y < 2
            if ink:
                bits |= 1 << (7 - x)
            reference += b"\x00\x00\x00" if ink else b"\xff\xff\xff"
        bitmap.append(bits)
    assert len(bitmap) == row_bytes * HEIGHT

    header = bytearray(78)
    header[0:len(NAME)] = NAME
    struct.pack_into(">H", header, 32, 0)          # attributes
    struct.pack_into(">H", header, 34, 0)          # version
    header[60:64] = b"vIMG"
    header[64:68] = b"View"
    struct.pack_into(">H", header, 76, 1)          # record count

    record = bytearray()
    record += NAME.ljust(32, b"\x00")
    record += struct.pack(">HHHH", 1, 1, WIDTH, HEIGHT)  # version, type, w, h
    record += bitmap

    record_offset = 78 + 10                        # header + two entries
    entries = bytearray()
    entries += struct.pack(">I", record_offset) + b"\x00"
    entries += struct.pack(">I", record_offset + len(record)) + b"\x00"

    data = bytes(header) + bytes(entries) + bytes(record)
    (OUT / "pdb_8x4.pdb").write_bytes(data)
    (OUT / "pdb_8x4.pdb.rgb24").write_bytes(bytes(reference))
    print("wrote", OUT / "pdb_8x4.pdb", len(data), "bytes")


if __name__ == "__main__":
    build()