#!/bin/bash
# Real cards are large. On 32 GiB cards (sparse files here), three at once:
#   grow    the image `make pi-image` lays out (a 63 MiB data partition), written to a 32 GiB
#           card: the file system grows to 30 GiB at the first start, once, and works. A 3 GiB
#           file whose clusters lie all over the card is deleted, in as many transactions as
#           that takes, and every cluster is free again; the next start repairs nothing.
#   orphan  what a power cut in the middle of that delete leaves: the file in no folder, its
#           clusters taken. The start frees them all; the next has nothing to repair.
#   wreck   a data partition that is not blank and not ours: nothing on it is written, and
#           files stay in memory.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
run() {
  mkdir -p "$T/big-$1"
  LEANOS_TEST_DIR=$T/big-$1 python3 - "$1" "$T/big-$1/sd-big.img" <<'PY'
import os, struct, sys
sys.path[:0] = ["test", "tools"]
from run import boot, mouse, wait_for, DOCK
from mksd import mbr, file_system, geometry, SECTOR, program_files
from mkcard import shell_spec
kind, card = sys.argv[1:]
START, SMALL, CARD = 65 * 2048, 63 * 2048, 32 * 2 ** 30
BIG = CARD // SECTOR - START
say = lambda s: [c.encode() for c in s]
quiet = lambda _: None

with open(card, "wb") as f:
    f.write(mbr([(0x0E, 2048, 64 * 2048), (0xDA, START, SMALL)]))
    f.truncate(CARD)
    if kind == "wreck":
        f.seek(START * SECTOR)
        f.write(os.urandom(4 * 2 ** 20))
    else:
        f.seek(START * SECTOR)
        f.write(file_system([("small.txt", b"still here\n"), ("huge", b""), *program_files(shell_spec())[1:]], SMALL))


def scatter():
    """`huge` becomes 3 GiB: a cluster in every eight, over the grown card."""
    g = geometry(BIG)
    with open(card, "r+b") as f:
        at = lambda b: f.seek((START + b) * SECTOR)
        at(g["bitmap_start"])
        bitmap = bytearray(f.read(g["bitmap_blocks"] * SECTOR))
        taken = [n for n in range(2048, g["clusters"]) if n % 8 in (0, 1)]
        data, spare = [n for n in taken if n % 8 == 0], iter([n for n in taken if n % 8 == 1])
        def take(n):
            assert not bitmap[n // 8] >> (n % 8) & 1
            bitmap[n // 8] |= 1 << (n % 8)
            return n
        def pointers(ns):
            c = take(next(spare))
            at(g["data_start"] + 8 * c)
            f.write(struct.pack(f"<{len(ns)}I", *ns).ljust(4096, b"\0"))
            return c
        data = [take(n) for n in data[:3 * 2 ** 30 // 4096]]
        mids = [pointers(data[i:i + 1024]) for i in range(12 + 1024, len(data), 1024)]
        inode = struct.pack("<HHI12III", 1, 0, 4096 * len(data), *data[:12], pointers(data[12:12 + 1024]), pointers(mids))
        at(g["bitmap_start"])
        f.write(bitmap)
        at(g["inode_start"])
        f.seek(3 * 64, 1)                        # 1 the top folder, 2 small.txt, 3 huge
        f.write(inode)


def up(steps, until):
    lines = []
    boot(50, on_line=lines.append, sd=card, settle=0.5, until=until,
         steps=[*DOCK_TERMINAL, wait_for("sh: opened"), *steps] if steps else [])
    got = [l for l in lines if l.startswith(("fs:", "sh: ", "leanos: PANIC"))]
    print(kind, *got, sep="\n  ")
    return "\n".join(got) + "\n"


DOCK_TERMINAL = [mouse("d", *DOCK["Shell"]), mouse("u", *DOCK["Shell"])]
FREE = " KiB free of 31457276, journal"          # 30 GiB, less cluster 0
if kind == "wreck":
    with open(card, "rb") as f:
        f.seek(START * SECTOR)
        before = f.read(8 * 2 ** 20)
    out = up([], "leanos: idle")
    assert "fs: the file system on the SD card cannot be read; the card is left as it is" in out
    with open(card, "rb") as f:
        f.seek(START * SECTOR)
        assert f.read(8 * 2 ** 20) == before, "the card was written to"
    sys.exit()
out = up(say("cat small.txt\r"), "sh: cat")
assert "fs: grew to fill the card, from 60 to 30720 MiB" in out, "did not grow"
scatter()
if kind == "grow":
    out = up([*say("rm huge\r"), wait_for("sh: rm"), *say("fill f 200\r")], "sh: fill")
    assert "fs: checked: 69 files" in out and "repaired" not in out and "grew" not in out
    assert "fs: checked: 69 files in 4 folders, 2830" in out, "the 3 GiB are not counted"
    out = up(say("verify f\r"), "sh: verify")
    assert "repaired" not in out and "fs: checked: 69 files in 4 folders, 31452" in out, "not all of it is free again"
else:
    g = geometry(BIG)
    with open(card, "r+b") as f:                 # the top folder's entry for huge, gone
        f.seek((START + g["inode_start"]) * SECTOR + 64 + 8)
        c = struct.unpack("<I", f.read(4))[0]
        f.seek((START + g["data_start"] + 8 * c) * SECTOR + 64)
        f.write(bytes(64))
    out = up(say("cat small.txt\r"), "sh: cat")
    assert "fs: repaired " in out and "fs: checked: 68 files in 4 folders, 31452" in out, "the clusters were not freed"
    out = up(say("cat small.txt\r"), "sh: cat")
    assert "repaired" not in out and "fs: checked: 68 files in 4 folders, 31452" in out, "a second start found more to do"
PY
}
run grow > "$T/big-grow.txt" 2>&1 & a=$!
run orphan > "$T/big-orphan.txt" 2>&1 & b=$!
run wreck > "$T/big-wreck.txt" 2>&1 & c=$!
bad=
wait $a || bad="$bad grow"
wait $b || bad="$bad orphan"
wait $c || bad="$bad wreck"
cat "$T"/big-{grow,orphan,wreck}.txt
rm -f "$T"/big-*/sd-big.img                      # sparse, but copied whole by some tools
[ -z "$bad" ] || fail "$bad"
echo "ok: a 32 GiB card is used to 30 GiB; a scattered 3 GiB file is deleted whole, also after a power cut; a card that cannot be read is left alone"
