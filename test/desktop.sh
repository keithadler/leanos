#!/bin/bash
# The shipping card, with its real dock and startup files. A calculation typed
# and clicked in one process must reach a saved file only through copy/paste.
set -eu
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
make -s build/sd-desktop.img
card=$T/sd-apps.img
cp build/sd-desktop.img "$card"
python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, pause, snap, DOCK, TITLE_H

def dock(name):
    return [mouse(k, *DOCK[name]) for k in ("d", "u")]

steps = [*dock("Calculator"), wait_for("display: calc opened"), b"12.5",
         *wclick("calc", 271, TITLE_H + 131 + 58), b"4\r", pause(.4), snap("calculator"),
         b"\x03", wait_for("display: copied"), *dock("Editor"), wait_for("edit: opened"),
         b"\x16", wait_for("edit: pasted"), wait_for("edit: saved"), pause(.3)]
for n, expr in enumerate([b"c1/3=", b"c1/0=7-9=", b"c2.5+4.75="], 2):
    steps += [*dock("Calculator"), expr, b"\x03", wait_for("display: copied", n),
              *dock("Editor"), b" ", b"\x16", wait_for("edit: pasted", n), pause(.6)]
steps += [b"\x13", wait_for("edit: saved apps/edit/untitled.txt (19 bytes)"), snap("desktop"), *dock("Apps"), wait_for("apps: opened"),
          b"photos\r", wait_for("view: drew"), pause(.5), snap("photos")]
sys.exit(boot(100, steps=steps, until="view: drew", sd=sys.argv[1], settle=1))
PY
value=$(python3 test/cardfile.py "$card" apps/edit/untitled.txt)
[ "$value" = "50 0.333333 -2 7.25" ] || { echo "FAIL: editor saved <$value>"; exit 1; }
echo "ok: desktop calculator, clipboard, editor, saved results and photos"
