#!/usr/bin/env python3
"""Write a simple 512x512 Velocity icon. No third-party image libraries."""
import struct
import sys
import zlib


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def write_png(path, width, height):
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            # Dark field with a brighter center bar, original Velocity mark.
            cx = abs(x - width // 2)
            cy = abs(y - height // 2)
            if cx < 28 or (cy < 18 and cx < 140):
                r, g, b = 232, 196, 74
            elif (x - 256) ** 2 + (y - 256) ** 2 < 190 ** 2:
                r, g, b = 28, 42, 68
            else:
                r, g, b = 12, 16, 24
            row.extend((r, g, b))
        rows.append(bytes(row))
    raw = b"".join(rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "icon0.png"
    write_png(out, 512, 512)
