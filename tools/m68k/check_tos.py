#!/usr/bin/env python3
"""Validate Atari ST GEMDOS (.tos/.prg) executable headers and relocation tables."""
import struct
import sys


def check_tos(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 32:
        raise ValueError("%s: file too short (%d bytes)" % (path, len(data)))
    magic, text_sz, data_sz, bss_sz, sym_sz, res1, prgflags, absflag = struct.unpack(
        ">HIIIIIIH", data[:28]
    )
    if magic != 0x601A:
        raise ValueError("%s: bad magic 0x%04X (expected 0x601A)" % (path, magic))
    if absflag != 0:
        raise ValueError("%s: expected absflag=0, got %d" % (path, absflag))
    rel_off = 28 + text_sz + data_sz + sym_sz
    if rel_off + 4 > len(data):
        raise ValueError("%s: truncated before reloc table" % path)

    first = struct.unpack(">I", data[rel_off : rel_off + 4])[0]
    n_rel = 0
    if first != 0:
        img_end = text_sz + data_sz
        pos = first
        if pos + 4 > img_end or (pos & 1):
            raise ValueError("%s: invalid first reloc offset %u" % (path, pos))
        n_rel = 1
        p = rel_off + 4
        while p < len(data):
            b = data[p]
            p += 1
            if b == 0:
                break
            if b == 1:
                pos += 254
            else:
                pos += b
                if pos + 4 > img_end or (pos & 1):
                    raise ValueError("%s: invalid reloc offset %u" % (path, pos))
                n_rel += 1
        else:
            raise ValueError("%s: unterminated reloc table" % path)
    print(
        "OK (TOS): %s text=%uB data=%uB bss=%uB relocs=%u"
        % (path, text_sz, data_sz, bss_sz, n_rel)
    )


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: check_tos.py <file.tos>...")
    for p in sys.argv[1:]:
        check_tos(p)
