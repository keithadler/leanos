#!/usr/bin/env python3
"""Prints a file off a card image (the file system of user/fs.c), for tests.

Usage: cardfile.py CARD.img PATH
"""
import struct
import sys


def files(path):
    img = open(path, "rb").read()
    start = next(struct.unpack_from("<I", img, 446 + 16 * i + 8)[0] for i in range(4) if img[446 + 16 * i + 4] == 0xDA)
    part = img[start * 512:]
    (magic, version, total, jstart, jblocks, bstart, bblocks, istart, icount, dstart,
     clusters) = struct.unpack_from("<8s10I", part, 0)
    assert magic == b"LEANOSF2", magic
    cl = lambda c: part[(dstart + c * 8) * 512:(dstart + c * 8) * 512 + 4096]
    def read(ino):
        kind, _, size, *rest = struct.unpack_from("<HHI12III", part, istart * 512 + 64 * ino)
        direct, ind = rest[:12], rest[12]
        ptrs = list(direct) + (list(struct.unpack("<1024I", cl(ind))) if ind else [])
        return b"".join(cl(c) for c in ptrs[:(size + 4095) // 4096])[:size]
    def walk(ino, prefix):
        data = read(ino)
        for at in range(0, len(data), 64):
            e, kind = struct.unpack_from("<II", data, at)
            name = data[at + 8:at + 64].split(b"\0")[0].decode()
            if not e:
                continue
            yield prefix + name, e, kind
            if kind == 2:
                yield from walk(e, prefix + name + "/")
    return {name: (read(e) if kind == 1 else None) for name, e, kind in walk(1, "")}


if __name__ == "__main__":
    got = files(sys.argv[1]).get(sys.argv[2])
    if got is None:
        sys.exit(f"no {sys.argv[2]} on the card")
    sys.stdout.buffer.write(got)
