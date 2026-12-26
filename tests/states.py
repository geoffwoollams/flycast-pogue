#!/usr/bin/env python3
# Damaged states, whose sums are right: slot 1's, with some bytes changed, in the nine others. Not in the console's large memories,
# where anything may be, but in what is told by a few bytes: sizes, places, which of several.
# usage: tests/states.py FOLDER [SEED]
import ctypes
import random
import re
import struct
import sys

zstd, xxhash = ctypes.CDLL("libzstd.so.1"), ctypes.CDLL("libxxhash.so.0")
size_t, u64 = ctypes.c_size_t, ctypes.c_uint64
for name, given in (("decompress", (ctypes.c_char_p, size_t, ctypes.c_char_p, size_t)), ("compress", (ctypes.c_char_p, size_t, ctypes.c_char_p, size_t, ctypes.c_int)),
                    ("compressBound", (size_t,))):
    getattr(zstd, "ZSTD_" + name).argtypes, getattr(zstd, "ZSTD_" + name).restype = given, size_t
xxhash.XXH64.argtypes, xxhash.XXH64.restype = (ctypes.c_char_p, size_t, u64), u64

folder, seed = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1
file = open(folder + "/slot1.state", "rb").read()
mark, version, size = struct.unpack_from("<8sII", file)
room = ctypes.create_string_buffer(size)
assert zstd.ZSTD_decompress(room, size, file[24:], len(file) - 24) == size
state = room.raw

# what is between long rows of the same byte, but for the picture and the program
parts, at = [], 0
for row in re.finditer(rb"(.)\1{4095,}", state, re.S):
    if 0 < row.start() - at < 16384: parts.append((at, row.start()))
    at = row.end()
if at < size: parts.append((at, size))

chance = random.Random(seed)
for slot in range(2, 11):
    new = bytearray(state)
    for _ in range(chance.choice((1, 4, 16, 64))):
        start, end = chance.choice(parts)
        place, count = chance.randrange(start, end), chance.choice((1, 2, 4, 4, 32))
        count = min(count, end - place)
        new[place:place + count] = chance.choice((b"\xFF" * count, b"\x7F" * count, chance.randbytes(count)))
    new = bytes(new)
    packed = ctypes.create_string_buffer(zstd.ZSTD_compressBound(size))
    length = zstd.ZSTD_compress(packed, len(packed), new, size, 1)
    open(f"{folder}/slot{slot}.state", "wb").write(struct.pack("<8sIIQ", mark, version, size, xxhash.XXH64(new, size, 0)) + packed.raw[:length])
