"""Generate deterministic PNG fixtures for the PNG decoder and converter tests.

Hand-rolled (no PIL), so the bytes do not depend on a library version.

  python generate_fixtures.py gradient_rgb.png            # 160 x 120 truecolour gradient + blocks: large enough
                                                          # that the inflate ring matters (height * (rawRowBytes+1)
                                                          # well over the 32 KB ring cap)
  python generate_fixtures.py wide_rgb_1600.png 1600 12   # rows of 4,801 bytes: wider than the 4 KB the
                                                          # warm pass's arena budgets beside the ring
  python generate_fixtures.py thin_lines.png lines        # 600 x 32 grey, white with a 1-px black line every 7 px
                                                          # from x = 3 (the JPEG fixture thin_lines_gray.jpg's lines)
  python generate_fixtures.py thin_hlines.png lines t     # the same transposed: 32 x 600, horizontal lines
  python generate_fixtures.py noise_gray.png noise        # 200 x 150 grey, deterministic noise over a gradient
  python generate_fixtures.py noise_gray_adam7.png noise adam7
                                                          # the same pixels Adam7-interlaced, each pass's rows
                                                          # filtered None, Sub, Up, Average, Paeth in turn
"""
import struct
import sys
import zlib


def chunk(tag, data):
    return (
        struct.pack(">I", len(data))
        + tag
        + data
        + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    )


def png(width, height, color_type, rows):
    """rows: one bytes object of samples per row (filter type 0, None, keeps the fixture reproducible)."""
    raw = bytearray()
    for row in rows:
        raw.append(0)
        raw += row
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    data += chunk(b"IEND", b"")
    return data, len(raw)


ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filtered(kind, row, prev):
    """One 8-bit grey row (1 byte a pixel) under filter `kind`, against `prev` (zeros for a pass's first row)."""
    out = bytearray([kind])
    for i, x in enumerate(row):
        a = row[i - 1] if i else 0
        b = prev[i]
        c = prev[i - 1] if i else 0
        pred = (0, a, b, (a + b) // 2, paeth(a, b, c))[kind]
        out.append((x - pred) & 0xFF)
    return out


def png_adam7(width, height, rows):
    """8-bit grey, interlace method 1: each pass's sub-image, its rows filtered None, Sub, Up, Average, Paeth in turn."""
    raw = bytearray()
    for x0, y0, dx, dy in ADAM7:
        sub = [bytes(rows[y][x0::dx]) for y in range(y0, height, dy)]
        if not sub or not sub[0]:
            continue  # an empty pass has no bytes, not even filter bytes
        prev = bytes(len(sub[0]))
        for k, row in enumerate(sub):
            raw += filtered(k % 5, row, prev)
            prev = row
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 1))
    data += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    data += chunk(b"IEND", b"")
    return data, len(raw)


out = sys.argv[1]
mode = sys.argv[2] if len(sys.argv) > 2 and not sys.argv[2].isdigit() else "gradient"

if mode == "lines":
    LENGTH, BREADTH, PITCH, FIRST = 600, 32, 7, 3
    line = bytes(0 if x % PITCH == FIRST else 255 for x in range(LENGTH))
    if len(sys.argv) > 3:  # transposed: horizontal lines
        data, raw = png(BREADTH, LENGTH, 0, [bytes([line[y]]) * BREADTH for y in range(LENGTH)])
    else:
        data, raw = png(LENGTH, BREADTH, 0, [line] * BREADTH)
elif mode == "noise":
    W, H = 200, 150
    seed = 12345
    rows = []
    for y in range(H):
        row = bytearray()
        for x in range(W):
            seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
            row.append(min(255, (x * 255 // (W - 1)) // 2 + ((seed >> 16) & 0x7F)))
        rows.append(bytes(row))
    data, raw = png_adam7(W, H, rows) if len(sys.argv) > 3 else png(W, H, 0, rows)
else:
    W, H = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 else (160, 120)
    rows = []
    for y in range(H):
        row = bytearray()
        for x in range(W):
            r = (x * 255) // (W - 1)
            g = (y * 255) // (H - 1)
            b = 255 if ((x // 16) + (y // 16)) % 2 == 0 else 0
            row += bytes((r, g, b))
        rows.append(bytes(row))
    data, raw = png(W, H, 2, rows)  # colorType 2 = RGB

with open(out, "wb") as f:
    f.write(data)
print("wrote", out, len(data), "bytes; raw =", raw)
