#!/usr/bin/env python3
"""damaged_save.py <good file> <n> <out file>

Writes the n-th damaged copy of one file of a saved game, as a build
before the seal wrote it (the eight bytes of seal taken off, so that the
server gives it to the game and the game's own checks are all it has):
in turn cut short, a few bytes changed near its start, a number set to
an extreme, bytes changed anywhere, and a run of 0xff.  The same n gives
the same file.  The core must refuse the save or load it; no frame of it
may fail to end.
"""
import random
import struct
import sys


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    src = open(sys.argv[1], "rb").read()
    if src[-8:-4] == b"Q2SL":
        src = src[:-8]
    k = int(sys.argv[2])
    rnd = random.Random(1000 + k)
    b = bytearray(src)
    kind = k % 5
    if kind == 0:
        b = b[:rnd.randrange(len(b))]
    elif kind == 1:
        for _ in range(rnd.randint(1, 8)):
            b[rnd.randrange(min(len(b), 512))] = rnd.randrange(256)
    elif kind == 2:
        o = rnd.randrange(0, len(b) - 4) & ~3
        b[o:o + 4] = struct.pack("<i", rnd.choice(
            [-1, 0x7fffffff, -0x80000000, 0x40000000, 65536, len(b) + 1]))
    elif kind == 3:
        for _ in range(rnd.randint(1, 60)):
            b[rnd.randrange(len(b))] = rnd.randrange(256)
    else:
        o = rnd.randrange(len(b))
        b[o:o + 64] = b"\xff" * min(64, len(b) - o)
    open(sys.argv[3], "wb").write(bytes(b))
    return 0


if __name__ == "__main__":
    sys.exit(main())
