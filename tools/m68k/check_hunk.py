#!/usr/bin/env python3
"""Verify AmigaOS HUNK_HEADER / HUNK_CODE / HUNK_DATA / HUNK_RELOC32 / HUNK_END structure."""
import struct
import sys


def check_hunk(path):
    d = open(path, "rb").read()
    u32 = lambda o: struct.unpack(">I", d[o : o + 4])[0]
    assert u32(0) == 0x3F3 and u32(4) == 0 and u32(8) == 2 and u32(12) == 0 and u32(16) == 1
    cl, dl = u32(20), u32(24)
    assert u32(28) == 0x3E9 and u32(32) == cl
    o = 36 + cl * 4
    rc = 0
    if u32(o) == 0x3EC:
        o += 4
        while u32(o) != 0:
            n = u32(o)
            assert u32(o + 4) in (0, 1)
            rc += n
            o += 8 + n * 4
        o += 4
    assert u32(o) == 0x3F2
    o += 4
    assert u32(o) == 0x3EA
    il = u32(o + 4)
    assert il <= dl
    o += 8 + il * 4
    rd = 0
    if u32(o) == 0x3EC:
        o += 4
        while u32(o) != 0:
            n = u32(o)
            assert u32(o + 4) in (0, 1)
            rd += n
            o += 8 + n * 4
        o += 4
    assert u32(o) == 0x3F2 and o + 4 == len(d) and rc > 0
    print(f"OK (HUNK): {path} code={cl * 4}B data={dl * 4}B relocs=({rc},{rd})")


for p in sys.argv[1:]:
    check_hunk(p)
