#!/bin/bash
# Lua (third_party/lua, unchanged), a program of about 220 KiB: its code runs from the slot's
# second code run. It runs a script given to it from Terminal (test/data/check.lua: the
# language, floating point, files, 5,000 calls deep, running out of memory), which writes its
# result to a file, and then takes lines at its prompt.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
python3 tools/mksd.py "$T/sd-lua.img" lua=build/progs/lua.elf lua.icon=build/icons/lua.icon check.lua=test/data/check.lua \
  >/dev/null || fail "no card"
out=$(python3 - "$T/sd-lua.img" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
keys = lambda s: [c.encode() for c in s]
term = [mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"])]
steps = [*term, wait_for("terminal: opened"), *keys("run lua check.lua\r"), wait_for("lua: exit"), pause(0.3), snap("lua"), b"x", pause(0.5),
         *term, *keys("cat apps/lua/result.txt\r"), wait_for("terminal: cat"),
         *keys("run lua\r"), wait_for("lua: opened", 2), pause(0.5),
         *keys('io.open("typed.txt", "w"):write(6 * 7):close()\r'), pause(0.3), *keys('print("hi", 1 / 3)\r'), pause(0.5), snap("prompt"),
         *keys("os.exit(true, true)\r"), wait_for("lua: exit 0", 2), b"x", pause(0.5),
         *term, *keys("wc apps/lua/typed.txt\r"), wait_for("terminal: wc")]
sys.exit(boot(45, steps=steps, until="terminal: wc", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(lua|terminal: (run|cat|wc)|leanos: slot .*stopped|fs: refused)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
has() { echo "$out" | grep -qxF "$1" || fail "missing: $1"; }
has "terminal: cat apps/lua/result.txt -> $(printf '14 passed, 0 failed\n' | wc -c | tr -d ' ') bytes"
has "fs: refused the program in slot 10 a read of apps/kilo/x.txt: not given to it"
has "terminal: wc apps/lua/typed.txt -> 0 lines, 1 word, 2 bytes"
echo "ok: Lua, unchanged, runs a script and takes lines at its prompt"
