#!/usr/bin/env python3
"""Makes small disc images for tests/run.sh, so that no game is needed: images.py PROGRAM FOLDER

PROGRAM is tests/disc.c, compiled (scripts/build.sh)."""
import os
import struct
import sys

program = open(sys.argv[1], "rb").read().ljust(8192, b"\0")
out = sys.argv[2]
HIGH = 45000  # where the part of a GD-ROM that holds the game starts


def both(value): return struct.pack("<I", value) + struct.pack(">I", value)


def entry(name, sector, size, folder=False):
    data = bytes([0, 0]) + both(sector) + both(size) + bytes(7) + bytes([2 if folder else 0, 0, 0, 1, 0, 0, 1])
    data += bytes([len(name)]) + name
    data += bytes(len(data) % 2)
    return bytes([len(data)]) + data[1:]


def about(serial, title, areas="JUE", disc="GD-ROM1/1", boot="1ST_READ.BIN", needs="0799A10"):
    """The first 16 sectors: what the disc is, and what starts its program"""
    page = b"".join(text.encode().ljust(size)[:size] for text, size in (
        ("SEGA SEGAKATANA", 16), ("POGUE TESTS", 16), ("0000 " + disc, 16), (areas, 8), (needs, 8), (serial, 10), ("V1.000", 6),
        ("20000101", 16), (boot, 16), ("POGUE TESTS", 16), (title, 128)))
    start = struct.pack("<HHHHI", 0xD001, 0x402B, 0x0009, 0x0009, 0x8C010000)  # mov.l @(4,pc),r0; jmp @r0; nop
    return (page.ljust(0x300, b"\0") + start).ljust(16 * 2048, b"\0")


def sectors(first, files, at_start, more=300):
    """An ISO 9660 disc of these files that starts at a sector of its own, as sectors of 2048 bytes"""
    at, places, bodies = at_start + 20, [], []
    for name, data in files:
        places.append(entry(name + b";1", at, len(data)))
        count = max(1, -(-len(data) // 2048))
        bodies.append(data.ljust(count * 2048, b"\0"))
        at += count
    root = entry(b"\0", at_start + 18, 2048, True)
    descriptor = bytearray(2048)
    descriptor[:8] = b"\1CD001\1\0"
    descriptor[8:40] = b"SEGA SEGAKATANA".ljust(32)
    descriptor[40:72] = b"TEST".ljust(32)
    descriptor[80:88] = both(at + 150)
    descriptor[128:132] = struct.pack("<H", 2048) + struct.pack(">H", 2048)
    descriptor[156:156 + len(root)] = root
    end = bytearray(2048)
    end[:7] = b"\xffCD001\1"
    data = first + bytes(descriptor) + bytes(end)
    data += (root + entry(b"\1", at_start + 18, 2048, True) + b"".join(places)).ljust(2048, b"\0") + bytes(2048)
    data += b"".join(bodies) + bytes(2048 * more)
    return [data[i:i + 2048] for i in range(0, len(data), 2048)]


def raw(data, start):
    """As a .bin has them: 2352 bytes, mode 1"""
    def bcd(n): return n // 10 << 4 | n % 10
    whole = b""
    for n, sector in enumerate(data):
        lba = n + start + 150
        whole += b"\0" + b"\xff" * 10 + b"\0" + bytes([bcd(lba // 4500), bcd(lba // 75 % 60), bcd(lba % 75), 1]) + sector + bytes(288)
    return whole


def scramble(data):
    """As programs on a CD are"""
    seed, at, result = len(data) & 0xFFFF, 0, b""
    chunk = 2048 * 1024
    while chunk >= 32:
        while len(data) - at >= chunk:
            index = list(range(chunk // 32))
            order = []
            for i in reversed(range(chunk // 32)):
                seed = (seed * 2109 + 9273) & 0x7FFF
                x = ((seed + 0xC000) & 0xFFFF) * i >> 16
                index[i], index[x] = index[x], index[i]
                order.append(index[i])
            result += b"".join(data[at + 32 * i:at + 32 * i + 32] for i in order)
            at += chunk
        chunk >>= 1
    return result + data[at:]


def write(name, data):
    path = os.path.join(out, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as file:
        file.write(data)


def tracks(name, serial, title, program=program, **more):
    """The three of a GD-ROM, and the name of each file"""
    data = sectors(about(serial, title, **more), [(b"1ST_READ.BIN", program)], HIGH)
    low = [bytes(2048)] * 300
    return [(f"{name} (Track {n}).bin", content) for n, content in ((1, raw(low, 0)), (2, bytes(2352 * 300)), (3, raw(data, HIGH)))], data


def gdi(name, serial, title, flat=False, **more):
    files, data = tracks(name, serial, title, **more)
    if flat:
        files[2] = (files[2][0], b"".join(data))
    base = os.path.basename
    write(name + ".gdi", ("3\n1 0 4 2352 \"%s\" 0\n2 450 0 2352 \"%s\" 0\n3 45000 4 %d \"%s\" 0\n"
                          % (base(files[0][0]), base(files[1][0]), 2048 if flat else 2352, base(files[2][0]))).encode())
    for file, content in files:
        write(file, content)


def cue(name, serial, title, **more):
    files, _ = tracks(name, serial, title, **more)
    base = os.path.basename
    write(name + ".cue", ("REM SINGLE-DENSITY AREA\nFILE \"%s\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"
                          "FILE \"%s\" BINARY\n  TRACK 02 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n"
                          "REM HIGH-DENSITY AREA\nFILE \"%s\" BINARY\n  TRACK 03 MODE1/2352\n    INDEX 01 00:00:00\n"
                          % tuple(base(file) for file, _ in files)).encode())
    for file, content in files:
        write(file, content)


def cdi(name, serial, title):
    """A CD of two sessions: a little music, and then the game"""
    start = 11702
    data = sectors(about(serial, title, disc="CD-ROM1/1"), [(b"1ST_READ.BIN", scramble(program))], start)
    mark = bytes([0, 0, 1, 0, 0, 0, 255, 255, 255, 255])

    def track(mode, lba, length, size):
        there = struct.pack("<I", 0) + mark * 2 + bytes(4) + b"\1x" + bytes(19) + struct.pack("<I", 0) + bytes(2)
        there += struct.pack("<II", 150, length) + bytes(6) + struct.pack("<I", mode) + bytes(12)
        there += struct.pack("<II", lba, length + 150) + bytes(16) + struct.pack("<I", size) + bytes(29)
        return there + bytes(5) + bytes(4)

    end = struct.pack("<H", 2)
    end += struct.pack("<H", 1) + track(0, 0, 302, 2) + bytes(13)
    end += struct.pack("<H", 1) + track(2, start, len(data), 0) + bytes(13)
    end += struct.pack("<I", 0x80000006)
    write(name, bytes(2352 * 452) + bytes(2048 * 150) + b"".join(data) + end + struct.pack("<I", len(end) + 4))


def old_chd(name, serial, title, same):
    """In the format before that, where a part can be the same as another: `same` says for some which one"""
    data = raw(sectors(about(serial, title), [(b"1ST_READ.BIN", program)], HIGH), HIGH)
    hunk, before = 8 * 2448, HIGH // 8
    body = b"".join(data[i:i + 2352] + bytes(96) for i in range(0, len(data), 2352))
    count = -(-len(body) // hunk)
    lines = ["TRACK:%d TYPE:%s SUBTYPE:NONE FRAMES:%d PAD:0 PREGAP:0 PGTYPE:MODE1 PGSUB:RW POSTGAP:0" % (n + 1, kind, length)
             for n, (kind, length) in enumerate((("MODE1_RAW", 304), ("AUDIO", HIGH - 304), ("MODE1_RAW", count * 8)))]
    start = 108 + 16 * (before + count) + 16
    at = start + count * hunk
    header = b"MComprHD" + struct.pack(">IIIIIQQI", 108, 4, 0, 0, before + count, (before + count) * hunk, at, hunk) + b"\1" * 60
    places = [(0, 3)] * before + [(start + i * hunk, 2) for i in range(count)]  # 3: these eight bytes over and over, 2: as it is
    for n, other in same.items():
        places[before + n] = (before + other, 4)
    table = b"".join(struct.pack(">QIHBB", offset, 0, hunk & 0xFFFF, 0, kind | 16) for offset, kind in places)
    notes = b""
    for n, line in enumerate(lines):
        text = line.encode() + b"\0"
        after = at + len(notes) + 16 + len(text) if n + 1 < len(lines) else 0
        notes += b"CHGD" + struct.pack(">IQ", 1 << 24 | len(text), after) + text
    write(name, header + table + b"EndOfListCookie\0" + body.ljust(count * hunk, b"\0") + notes)


def chd(name, serial, title, names=("MODE1_RAW", "AUDIO", "MODE1_RAW"), more=0):
    """A GD-ROM packed as one file, but not compressed"""
    data = raw(sectors(about(serial, title), [(b"1ST_READ.BIN", program)], HIGH), HIGH)
    frames = [data[i:i + 2352] + bytes(96) for i in range(0, len(data), 2352)]
    hunk, before = 8 * 2448, HIGH // 8
    body = b"".join(frames)
    count = -(-len(body) // hunk)
    lines = ["TRACK:%d TYPE:%s SUBTYPE:NONE FRAMES:%d PAD:0 PREGAP:0 PGTYPE:MODE1 PGSUB:RW POSTGAP:0" % (n + 1, kind, length)
             for n, (kind, length) in enumerate(list(zip(names, (304, HIGH - 304, count * 8))) + [("AUDIO", 8)] * more)]
    map_at = 124
    start = -(-(map_at + 4 * (before + count)) // hunk)
    at = (start + count) * hunk
    header = b"MComprHD" + struct.pack(">II4IQQQII", 124, 5, 0, 0, 0, 0, (before + count) * hunk, map_at, at, hunk, 2448) + bytes(60)
    places = struct.pack(">%dI" % (before + count), *([0] * before + list(range(start, start + count))))
    notes = b""
    for n, line in enumerate(lines):
        text = line.encode() + b"\0"
        after = at + len(notes) + 16 + len(text) if n + 1 < len(lines) else 0
        notes += b"CHGD" + struct.pack(">IQ", 1 << 24 | len(text), after) + text
    write(name, (header + places).ljust(start * hunk, b"\0") + body.ljust(count * hunk, b"\0") + notes)


gdi("Test Game (Europe)/Test Game (Europe)", "T-99901", "TEST GAME", areas="  E")
gdi("flat/Flat", "T-99902", "FLAT GAME", flat=True)
cue("sheet/Sheet (Japan)", "T-99903", "SHEET GAME", areas="J")
cdi("home.cdi", "T-99904", "HOME GAME")
for n in (1, 2):
    gdi(f"set/Two Discs (USA) (Disc {n})/Two Discs (USA) (Disc {n})", "T-99905", "TWO DISCS", areas=" U", disc=f"GD-ROM{n}/2")
write("list/both.m3u", b"".join(b"../set/Two Discs (USA) (Disc %d)/Two Discs (USA) (Disc %d).gdi\n" % (n, n) for n in (1, 2)))
gdi("net/Net", "T-9990N", "NET GAME")
gdi("net/Other Net", "T-9991N", "OTHER NET GAME")
gdi("asks/Asks", "T-9990B", "ASKS TOO MUCH")
gdi("draws/Draws", "T-9990P", "DRAWS")
gdi("small/Small", "T-99906", "SMALL GAME", needs="0799A11", program=b"\0" * 100)
chd("whole.chd", "T-99907", "PACKED GAME")
old_chd("old.chd", "T-99908", "OLD PACKED GAME", {9: 8, 10: 9})
gdi("known/x", "MK-51035", "A NAME OF ITS OWN")

files, _ = tracks("odd/x", "T-99901", "TEST GAME")
line = "3\n1 0 4 2352 a.bin 0\n2 450 0 2352 a.bin 0\n3 45000 4 2352 %s 0\n"
write("odd/a.bin", files[0][1])
for name, content in (("cut", files[2][1][:2352 * 18 + 100]), ("short", files[2][1][:2352 * 21]), ("empty", b""),
                      ("other", bytes(2352 * 100)), ("noise", bytes(i * 7919 >> 5 & 255 for i in range(2352 * 40)))):
    write(f"odd/{name}.bin", content)
    write(f"odd/{name}.gdi", (line % (name + ".bin")).encode())
write("odd/gone.gdi", (line % "gone.bin").encode())
write("odd/gone.cue", b'FILE "gone.bin" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n')
write("odd/cd.cue", b'FILE "a.bin" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n')
write("odd/many.gdi", b"99\n1 0 4 2352 a.bin 0\n")
write("odd/noise.chd", b"MComprHD" + bytes(i * 7919 >> 5 & 255 for i in range(5000)))
write("odd/noise.cdi", bytes(i * 7919 >> 5 & 255 for i in range(5000)) + struct.pack("<II", 0x80000006, 3000))
write("odd/loop.m3u", b"loop.m3u\n")
write("odd/text.gdi", b"hello")
write("nothing/readme.txt", b"hello")
write("odd/open.gdi", b"3\n1 0 4 2352 a.bin 0\n2 450 0 2352 a.bin 0\n3 45000 4 2352 \"a.bin 0\n")
write("odd/open.cue", b'FILE "a.bin BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n')
write("odd/bare.cue", b'FILE "a.bin" BINARY\n  TRACK 01 MODE1/2352\nREM HIGH-DENSITY AREA\n    INDEX 01 00:00:00\n')
chd("odd/names.chd", "T-99901", "TEST GAME", names=("MODE1_RAW", "A" * 400, "MODE1_RAW"))
chd("odd/tracks.chd", "T-99901", "TEST GAME", more=120)
old_chd("odd/itself.chd", "T-99901", "TEST GAME", {0: 0})
old_chd("odd/circle.chd", "T-99901", "TEST GAME", {0: 1, 1: 0})
