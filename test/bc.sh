#!/bin/bash
# bc (third_party/bc, unchanged), the calculator, on the card people use. From Terminal it runs
# a file (test/data/check.bc), which goes on for ever at a wrong answer and halts if all are
# right; from the dock it takes lines at its prompt, with an earlier one brought back by the up
# arrow and changed, and an error, after which it goes on.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
python3 tools/mksd.py "$T/sd-bc.img" bc=build/progs/bc.elf bc.icon=build/icons/bc.icon check.bc=test/data/check.bc \
  >/dev/null || fail "no card"
out=$(python3 - "$T/sd-bc.img" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
keys = lambda s: [c.encode() for c in s]
click = lambda p: [mouse("d", *p), mouse("u", *p)]
UP, LEFT = b"\x1b[A", b"\x1b[D"
steps = [*click(DOCK["Terminal"]), wait_for("terminal: opened"), *keys("run bc check.bc\r"), wait_for("bc: exit"), b"x", pause(0.5),
         *click(DOCK["Calculator"]), wait_for("bc: opened", 2), pause(0.5),
         *keys("2+3*4\r"), pause(0.3), *keys("5/3\r"), pause(0.3), *keys("1/0\r"), pause(0.3), *keys("2^100\r"), pause(0.3),
         *keys("x=41\r"), pause(0.3), UP, pause(0.3), b"\x7f", *keys("2\r"), pause(0.5), snap("bc"),      # x=42
         *keys("while(x==42)halt\r"), wait_for("bc: exit", 2),
         *click(DOCK["Terminal"]), *keys("ls\r")]
sys.exit(boot(45, steps=steps, until="terminal: ls", sd=sys.argv[1], settle=1))
PY
)
status=$?
echo "$out" | grep -E "^(bc|apps: bc|terminal: run|leanos: slot .*stopped)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
[ "$(echo "$out" | grep -cx "bc: exit 0")" = 2 ] || fail "bc did not end both times with every answer right"
echo "$out" | grep -qx "apps: bc started in slot 10" || fail "the dock's Calculator did not start bc"
echo "ok: bc, unchanged, is right about a file of sums and takes lines at its prompt"
