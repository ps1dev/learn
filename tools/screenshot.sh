#!/bin/bash
# Boot an example in PCSX-Redux and save what is on the screen as a PNG,
# scaled up with hard pixels.
#
#   tools/screenshot.sh <pcsx-redux> <openbios.bin> <example.ps-exe> <out.png> [vblanks]
#
# Needs xvfb-run and Python with Pillow.

set -eu
[ $# -ge 4 ] || { sed -n '2,8p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
HOME="$work" SHOT_OUT="$work/shot" SHOT_FRAME="${5:-400}" timeout 60 xvfb-run -a "$1" \
    -no-ui -run -stdout -interpreter -bios "$2" -loadexe "$3" -dofile "$here/screenshot.lua" > "$work/log" 2>&1 || true
[ -s "$work/shot.raw" ] || { tail -20 "$work/log"; exit 1; }
python3 - "$work/shot" "$4" <<'PY'
import sys
from PIL import Image

base, out = sys.argv[1:]
width, height, bpp = map(int, open(base + ".txt").read().split())
data = open(base + ".raw", "rb").read()
if bpp == 0:
    pixels = bytearray()
    for i in range(0, width * height * 2, 2):
        value = data[i] | data[i + 1] << 8
        for shift in (0, 5, 10):
            channel = value >> shift & 31
            pixels.append(channel << 3 | channel >> 2)
    image = Image.frombytes("RGB", (width, height), bytes(pixels))
else:
    image = Image.frombytes("RGB", (width, height), data)
# The console stretches every mode over the same 4:3 screen.
image.resize((960, 720), Image.NEAREST).quantize(64).save(out, optimize=True)
PY
