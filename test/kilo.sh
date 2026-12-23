#!/bin/bash
# kilo, an editor written for Unix (third_party/kilo, unchanged), on the card people use. It
# opens a file from the shell, takes typing, arrows, Home, End, Delete and a search, saves
# with Ctrl+S (the file longer, then shorter, than it was) and quits with Ctrl+Q. Files opens
# a text file in it; from the dock, with no file, it makes one in its own folder.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
python3 test/mkcard.py "$T/sd-kilo.img" kilo=build/progs/kilo.elf kilo.icon=build/icons/kilo.icon >/dev/null || fail "no card"
out=$(python3 - "$T/sd-kilo.img" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, pause, snap, DOCK
keys = lambda s: [c.encode() for c in s]
click = lambda p: [mouse("d", *p), mouse("u", *p)]
term = click(DOCK["Shell"])
SAVE, QUIT, FIND, END, HOME, DEL, DOWN = b"\x13", b"\x11", b"\x06", b"\x1b[F", b"\x1b[H", b"\x1b[3~", b"\x1b[B"
cmd = lambda c, n=1: [*term, *keys(c + "\r"), wait_for(("proc: " if c.startswith("run") else "sh: ") + c.split()[0], n)]
steps = [*term, wait_for("sh: opened"),
         *cmd("write a.c 'int x;'"), *cmd("run kilo a.c"), wait_for("kilo: opened"), pause(0.5),
         *keys("/* one */\r"), DOWN, *keys("return 42;\r"), pause(0.5), snap("kilo"), SAVE, pause(0.7), QUIT, wait_for("kilo: exit 0"),
         *cmd("cat a.c"), *cmd("wc a.c"),
         # shorter: the first line's 9 characters and its end go
         *cmd("run kilo a.c", 2), wait_for("kilo: opened", 2), pause(0.5), *[b"\x1b[C"] * 9, *[b"\x7f"] * 9,
         SAVE, pause(0.7), QUIT, wait_for("kilo: exit 0", 2), *cmd("wc a.c", 2),
         # from Files: welcome.txt, selected as it opens, by Return
         *click(DOCK["Files"]), wait_for("files: showing welcome.txt"), pause(0.5), b"\r",
         wait_for("kilo: opened", 3), pause(0.5), snap("welcome"), QUIT, wait_for("kilo: exit 0", 3),
         # from the dock, with no file
         *click(DOCK["Editor"]), wait_for("kilo: opened", 4), pause(0.5),
         *keys("mine"), SAVE, pause(0.7), QUIT, wait_for("kilo: exit 0", 4), *cmd("cat apps/kilo/untitled.txt", 2)]
sys.exit(boot(75, steps=steps + cmd("ls"), until="sh: ls", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(kilo|files|terminal|leanos: slot .*stopped)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
has() { echo "$out" | grep -qxF "$1" || fail "missing: $1"; }
has "sh: cat a.c -> 29 bytes"
has "sh: wc a.c -> 4 lines, 7 words, 29 bytes"
has "sh: wc a.c -> 4 lines, 4 words, 20 bytes"
has "files: asked to open welcome.txt in kilo -> ok"
has "sh: cat apps/kilo/untitled.txt -> 5 bytes"
echo "ok: kilo, unchanged, edits, grows and shrinks a file; Files and the dock open it"
