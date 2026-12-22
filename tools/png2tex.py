#!/usr/bin/env python3
"""Turn an indexed PNG of up to 16 colors into a 4-bit PlayStation texture.

    tools/png2tex.py picture.png name > name.hh

Writes a C++ header with two arrays: the texels, packed four to a VRAM pixel,
and the palette in the GPU's 15-bit format. Color 0 becomes transparent. Needs
nothing but Python.
"""

import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path} is not a PNG")
    chunks = {}
    at = 8
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at : at + 8])
        chunks[kind] = chunks.get(kind, b"") + data[at + 8 : at + 8 + size]
        at += size + 12
    header = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
    width, height, depth, color, _, _, interlace = header
    if color != 3 or interlace:
        sys.exit(f"{path} has to be indexed and not interlaced")

    # Undo the PNG filters, one line at a time. Indexed pixels take at most
    # a byte each, so the pixel on the left is always the previous byte.
    raw = zlib.decompress(chunks[b"IDAT"])
    stride = (width * depth + 7) // 8
    above = bytearray(stride)
    rows = []
    for y in range(height):
        line = raw[y * (stride + 1) : (y + 1) * (stride + 1)]
        kind, line = line[0], bytearray(line[1:])
        for x in range(stride):
            a = line[x - 1] if x else 0
            b = above[x]
            c = above[x - 1] if x else 0
            if kind == 1:
                line[x] = (line[x] + a) & 255
            elif kind == 2:
                line[x] = (line[x] + b) & 255
            elif kind == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                best = min((abs(p - v), i, v) for i, v in enumerate((a, b, c)))
                line[x] = (line[x] + best[2]) & 255
        above = line
        # PNG keeps the leftmost pixel in the high bits.
        per_byte = 8 // depth
        rows.append(
            [
                line[x // per_byte] >> (8 - depth * (x % per_byte + 1))
                & (1 << depth) - 1
                for x in range(width)
            ]
        )
    palette = chunks[b"PLTE"]
    colors = [tuple(palette[i : i + 3]) for i in range(0, len(palette), 3)]
    return width, height, rows, colors


def to_15_bits(index, color):
    if index == 0:
        return 0
    r, g, b = (channel >> 3 for channel in color)
    # 0x0000 is never drawn. 0x8000 is a black that an opaque sprite draws.
    return (r | g << 5 | b << 10) or 0x8000


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    path, name = sys.argv[1:]
    width, height, rows, colors = read_png(path)
    if width % 8 or max(map(max, rows)) > 15:
        sys.exit("needs a width that is a multiple of 8, and 16 colors")

    colors = (colors + [(0, 0, 0)] * 16)[:16]
    palette = [to_15_bits(i, c) for i, c in enumerate(colors)]
    print(f"// Made from {path.split('/')[-1]} by tools/png2tex.py.")
    print("\n#pragma once\n\n#include <stdint.h>\n")
    print(f"constexpr unsigned c_{name}Width = {width};   // In texels.")
    print(f"constexpr unsigned c_{name}Height = {height};\n")
    print(f"alignas(4) constexpr uint16_t c_{name}Palette[16] = {{")
    for i in range(0, 16, 8):
        print("    " + " ".join(f"0x{c:04x}," for c in palette[i : i + 8]))
    print("};\n")
    print(f"alignas(4) constexpr uint16_t c_{name}Texels[] = {{")
    for row in rows:
        # Four texels to a pixel, the leftmost in the low bits.
        words = [
            row[x] | row[x + 1] << 4 | row[x + 2] << 8 | row[x + 3] << 12
            for x in range(0, width, 4)
        ]
        for i in range(0, len(words), 8):
            print("    " + " ".join(f"0x{w:04x}," for w in words[i : i + 8]))
    print("};")


main()
