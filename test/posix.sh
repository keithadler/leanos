#!/bin/bash
# Ordinary C on leanos: chello (user/progs/chello.c), built against musl (third_party/musl)
# and the runtime that answers its system calls (user/posix/leanos.c). It checks printf,
# floating point, the heap, globals and files, is refused the files it was not given, reads
# the one it was, and reads a line typed at its terminal.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/chello.elf || fail "chello did not build"
card=$T/sd-posix.img
python3 tools/mksd.py "$card" chello=build/progs/chello.elf >/dev/null || fail "no card"
out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
steps = [mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"]), wait_for("terminal: opened"),
         b"write given.txt hello\r", wait_for("terminal: write"),
         b"run chello given.txt\r", wait_for("chello: opened"), pause(4), snap("before"),
         b"Adx\x7fa\r", pause(0.5), snap("after"), wait_for("chello: exit")]
sys.exit(boot(45, steps=steps, until="chello: exit", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(chello|terminal: run|leanos: slot|leanos: .*stopped)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -qx "chello: exit 0" || fail "chello found something wrong"
echo "ok: a C program with printf, floating point, malloc and files, its own and no other's"
