#!/usr/bin/env python3
"""unalign_bsp.py <pak0.pak> <out dir> [game dir]

Writes <out dir>/<game dir>/pak1.pak (baseq2 unless said) holding
maps/box.bsp with every lump moved to an odd address - the same level,
as a tool that does not pad its lumps would write it - and links
pak0.pak beside it.  The core must play it as it plays the level it was
made from: the loaders copy such lumps to where they can be read.
"""
import os
import struct
import sys

LUMPS = 19


def unalign(bsp):
    head = bytearray(bsp[:8 + LUMPS * 8])
    body = bytearray()
    at = len(head)
    for i in range(LUMPS):
        ofs, length = struct.unpack_from("<ii", bsp, 8 + i * 8)
        # one, two or three bytes of nothing before each lump: never a
        # multiple of four from the start
        pad = 1 + i % 3
        while (at + pad) & 3 == 0:
            pad += 1
        body += b"\xaa" * pad + bsp[ofs:ofs + length]
        struct.pack_into("<ii", head, 8 + i * 8, at + pad, length)
        at += pad + length
    return bytes(head + body)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    pak, outdir = sys.argv[1], sys.argv[2]
    game = sys.argv[3] if len(sys.argv) > 3 else "baseq2"
    src = open(pak, "rb").read()
    dirofs, dirlen = struct.unpack("<ii", src[4:12])
    bsp = None
    for i in range(dirlen // 64):
        e = src[dirofs + i * 64:dirofs + (i + 1) * 64]
        if e[:56].split(b"\0")[0] == b"maps/box.bsp":
            pos, length = struct.unpack("<ii", e[56:64])
            bsp = src[pos:pos + length]
    if bsp is None:
        print("no maps/box.bsp in", pak)
        return 1
    data = unalign(bsp)
    d = os.path.join(outdir, game)
    os.makedirs(d, exist_ok=True)
    base = os.path.join(d, "pak0.pak")
    if not os.path.exists(base):
        try:
            os.link(pak, base)
        except OSError:
            os.symlink(os.path.abspath(pak), base)
    entry = b"maps/box.bsp".ljust(56, b"\0") + struct.pack("<ii", 12, len(data))
    with open(os.path.join(d, "pak1.pak"), "wb") as f:
        f.write(b"PACK" + struct.pack("<ii", 12 + len(data), 64) + data + entry)
    return 0


if __name__ == "__main__":
    sys.exit(main())
