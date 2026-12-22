#!/usr/bin/env python3
"""Draw the picture and play the tune that go on the loader's disc.

    assets.py level.dat music.raw level-sum.hh

level.dat is a picture of 640 by 240 pixels, 16 bits each, whose left and
right edges fit together. That makes 307,200 bytes, 150 sectors exactly.
"""

import array
import math
import pathlib
import sys
import zlib

WIDTH, HEIGHT = 640, 240
RATE = 44100

BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def mix(a, b, amount):
    return [x + (y - x) * amount for x, y in zip(a, b)]


def ridge(x, base, waves):
    """The height of a mountain range. Whole waves, so that it wraps."""
    angle = 2 * math.pi * x / WIDTH
    return base - sum(size * math.sin(count * angle + phase) for count, size, phase in waves)


RANGES = [
    (138, [(2, 14, 0.4), (5, 9, 1.9), (13, 4, 0.2), (29, 2, 2.2)], (120, 70, 120)),
    (166, [(3, 13, 2.1), (7, 8, 0.6), (17, 4, 1.0), (41, 1, 0.1)], (74, 42, 96)),
    (196, [(1, 9, 3.0), (4, 9, 1.2), (11, 5, 2.8), (37, 2, 0.7)], (34, 22, 58)),
]


def picture():
    tops = [[ridge(x, base, waves) for x in range(WIDTH)] for base, waves, _ in RANGES]
    pixels = array.array("H")
    for y in range(HEIGHT):
        sky = mix((24, 20, 70), (250, 130, 70), min(1, y / 150) ** 1.6)
        for x in range(WIDTH):
            color = sky
            away = math.hypot(x - 430, y - 104)
            if away < 30:
                color = (255, 226, 150)
            elif away < 90:
                color = mix((255, 190, 110), sky, ((away - 30) / 60) ** 0.5)
            for top, (base, _, near) in zip(tops, RANGES):
                if y > top[x]:
                    color = mix(near, (12, 10, 26), min(1, (y - top[x]) / 110))
            grain = BAYER[y & 3][x & 3] / 2
            red, green, blue = (min(255, int(c + grain)) >> 3 for c in color)
            pixels.append(red | green << 5 | blue << 10)
    return pixels


def tune():
    """Eight bars of a plucked arpeggio, about 14 seconds."""
    step = RATE * 60 // 135 // 2
    chords = [(57, 60, 64, 69), (53, 57, 60, 65), (48, 55, 60, 64), (55, 59, 62, 67)]
    length = step * 8 * 8
    left, right = [0.0] * length, [0.0] * length
    plucks = {}

    def pluck(note):
        if note not in plucks:
            speed = 2 * math.pi * 440 * 2 ** ((note - 69) / 12) / RATE
            plucks[note] = [
                (math.sin(speed * n) + 0.35 * math.sin(2 * speed * n))
                * min(1, n / 90) * math.exp(-n / 9000) * min(1, (step * 4 - n) / 500)
                for n in range(step * 4)
            ]
        return plucks[note]

    for index in range(8 * 8):
        chord = chords[index // 8 % 4]
        notes = [(chord[(0, 1, 2, 3, 2, 1, 2, 3)[index % 8]] + 12, 0.3, index % 2)]
        if index % 4 == 0:
            notes.append((chord[0] - 12, 0.4, 0.5))
        for note, volume, side in notes:
            start = index * step
            for n, value in enumerate(pluck(note)):
                at = (start + n) % length
                left[at] += value * volume * (1 - 0.6 * side)
                right[at] += value * volume * (0.4 + 0.6 * side)
    samples = array.array("h")
    for pair in zip(left, right):
        samples.extend(int(max(-1, min(1, value * 0.7)) * 32767) for value in pair)
    return samples


def little(values):
    if sys.byteorder == "big":
        values.byteswap()
    return values.tobytes()


def main():
    level, music, header = map(pathlib.Path, sys.argv[1:])
    data = little(picture())
    level.write_bytes(data)
    music.write_bytes(little(tune()))
    header.write_text(
        "// Written by assets.py: the Adler-32 checksum of level.dat.\n"
        "#pragma once\n\n"
        "#include <stdint.h>\n\n"
        f"constexpr uint32_t c_levelSum = 0x{zlib.adler32(data):08x};\n"
    )


if __name__ == "__main__":
    main()
