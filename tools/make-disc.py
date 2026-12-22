#!/usr/bin/env python3
"""Write a PlayStation disc image: a .bin with every sector, and its .cue.

    make-disc.py out.cue --exe game.ps-exe [--file NAME=path]... [--audio music.raw]

The program becomes PSX.EXE and SYSTEM.CNF points at it. Every --file goes
into the root directory, on consecutive sectors, in the order given. --audio
takes 16-bit stereo samples at 44100 Hz, with no header, for track 2.

The license sectors are left blank, so this is for emulators and for
consoles that boot burned discs. The formats are described in
https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/
"""

import argparse
import pathlib
import struct

RAW = 2352
DATA = 2048
PREGAP = 150  # Sectors: two seconds.
SYNC = b"\0" + b"\xff" * 10 + b"\0"

SYSTEM_CNF = b"BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n"

VOLUME, TERMINATOR, PATHS, ROOT, FIRST_FILE = 16, 17, 18, 22, 23
END_OF_RECORD, DATA_SECTOR, END_OF_FILE = 0x01, 0x08, 0x80


def edc_table():
    table = []
    for value in range(256):
        for _ in range(8):
            value = value >> 1 ^ (0xD8018001 if value & 1 else 0)
        table.append(value)
    return table


EDC = edc_table()

# Multiplication by 2 in the field the error correction works in, and
# division by 3.
DOUBLE = [value << 1 ^ (0x11D if value & 0x80 else 0) for value in range(256)]
THIRD = [0] * 256
for value in range(256):
    THIRD[value ^ DOUBLE[value]] = value


def edc(data):
    """The checksum that tells whether a sector was read correctly."""
    value = 0
    for byte in data:
        value = value >> 8 ^ EDC[(value ^ byte) & 0xFF]
    return struct.pack("<I", value)


def parity(block, count, length, first_step, step):
    """Two correction bytes for each of `count` interleaved groups."""
    size = count * length
    low, high = bytearray(count), bytearray(count)
    for group in range(count):
        index = (group >> 1) * first_step + (group & 1)
        weighted = total = 0
        for _ in range(length):
            byte = block[index]
            index += step
            if index >= size:
                index -= size
            weighted = DOUBLE[weighted ^ byte]
            total ^= byte
        weighted = THIRD[DOUBLE[weighted] ^ total]
        low[group] = weighted
        high[group] = weighted ^ total
    return bytes(low + high)


def bcd(value):
    return value // 10 << 4 | value % 10


def sector(lba, data, submode=DATA_SECTOR):
    """One Mode 2 Form 1 sector: 2048 bytes in, 2352 out."""
    assert len(data) == DATA
    time = lba + PREGAP
    header = bytes((bcd(time // 75 // 60), bcd(time // 75 % 60), bcd(time % 75), 2))
    body = bytes((0, 0, submode, 0)) * 2 + data
    body += edc(body)
    # The header doesn't take part in the correction codes: it counts as 0.
    block = bytes(4) + body
    block += parity(block, 86, 24, 2, 86)
    block += parity(block, 52, 43, 86, 88)
    return SYNC + header + block[4:]


def both16(value):
    return struct.pack("<H", value) + struct.pack(">H", value)


def both32(value):
    return struct.pack("<I", value) + struct.pack(">I", value)


def record(name, lba, size, directory=False, extra=True):
    """One directory entry."""
    entry = both32(lba) + both32(size) + bytes(7)
    entry += bytes((2 if directory else 0, 0, 0)) + both16(1)
    entry += bytes((len(name),)) + name
    if len(name) % 2 == 0:
        entry += b"\0"
    if extra:
        entry += struct.pack(">HHH", 0, 0, 0x8D55 if directory else 0x0D55)
        entry += b"XA" + bytes(6)
    return bytes((len(entry) + 2, 0)) + entry


def volume_descriptor(sectors, path_size):
    root = record(b"\0", ROOT, DATA, directory=True, extra=False)
    text = b"PLAYSTATION".ljust(32)
    volume = b"\x01CD001\x01\0" + text + b"LEARN".ljust(32) + bytes(8)
    volume += both32(sectors) + bytes(32) + both16(1) + both16(1)
    volume += both16(DATA) + both32(path_size)
    volume += struct.pack("<II", PATHS, PATHS + 1)
    volume += struct.pack(">II", PATHS + 2, PATHS + 3)
    volume += root + b" " * 128 * 3 + b"PLAYSTATION".ljust(128) + b" " * 37 * 3
    volume += (b"0" * 16 + b"\0") * 4 + b"\x01"
    return volume.ljust(0x400, b"\0") + b"CD-XA001"


def split(data):
    """Cut into sectors, the last one filled up with zeros."""
    for start in range(0, max(len(data), 1), DATA):
        yield data[start : start + DATA].ljust(DATA, b"\0")


def build(files, audio):
    """The content of the .bin and the sector each file starts at."""
    places = {}
    lba = FIRST_FILE
    for name, data in files:
        places[name] = lba
        lba += (len(data) + DATA - 1) // DATA
    data_end = lba + PREGAP

    directory = record(b"\0", ROOT, DATA, directory=True)
    directory += record(b"\x01", ROOT, DATA, directory=True)
    for name, data in sorted(files):
        directory += record(name.encode() + b";1", places[name], len(data))
    if len(directory) > DATA:
        raise SystemExit("too many files for a directory of one sector")

    image = []

    def put(data, submode=DATA_SECTOR):
        image.append(sector(len(image), data.ljust(DATA, b"\0"), submode))

    last = DATA_SECTOR | END_OF_RECORD | END_OF_FILE
    for _ in range(VOLUME):
        put(b"")
    little = struct.pack("<BBIH", 1, 0, ROOT, 1) + b"\0\0"
    big = struct.pack(">BBIH", 1, 0, ROOT, 1) + b"\0\0"
    put(volume_descriptor(data_end, len(little)), DATA_SECTOR | END_OF_RECORD)
    put(b"\xffCD001\x01", last)
    for table in (little, little, big, big):
        put(table, last)
    put(directory, last)
    for name, data in files:
        assert len(image) == places[name]
        pieces = list(split(data))
        for piece in pieces[:-1]:
            put(piece)
        put(pieces[-1], last)
    for _ in range(PREGAP):
        put(b"")

    if audio:
        image.append(bytes(PREGAP * RAW))
        image.append(audio + bytes(-len(audio) % RAW))
    return b"".join(image), data_end, places


def cue_time(sectors):
    return f"{sectors // 75 // 60:02}:{sectors // 75 % 60:02}:{sectors % 75:02}"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("cue", type=pathlib.Path)
    parser.add_argument("--exe", type=pathlib.Path, required=True)
    parser.add_argument("--file", action="append", default=[], metavar="NAME=path")
    parser.add_argument("--audio", type=pathlib.Path)
    args = parser.parse_args()

    files = [("SYSTEM.CNF", SYSTEM_CNF), ("PSX.EXE", args.exe.read_bytes())]
    for item in args.file:
        name, _, path = item.partition("=")
        stem, _, extension = name.partition(".")
        if not 1 <= len(stem) <= 8 or len(extension) > 3 or name != name.upper():
            raise SystemExit(f"{name}: names are 8.3, in capitals")
        files.append((name, pathlib.Path(path).read_bytes()))

    audio = args.audio.read_bytes() if args.audio else b""
    image, data_end, places = build(files, audio)
    binary = args.cue.with_suffix(".bin")
    binary.write_bytes(image)
    cue = f'FILE "{binary.name}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
    if audio:
        cue += "  TRACK 02 AUDIO\n"
        cue += f"    INDEX 00 {cue_time(data_end)}\n"
        cue += f"    INDEX 01 {cue_time(data_end + PREGAP)}\n"
    args.cue.write_text(cue)
    for name, data in files:
        print(f"{places[name]:7}  {len(data):8}  {name}")


if __name__ == "__main__":
    main()
