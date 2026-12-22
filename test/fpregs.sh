#!/bin/bash
# The floating-point registers and TPIDR_EL0 are each program's own (arch/boot.S saves and
# loads them on every trap). Four copies of fpregs (user/progs/fpregs.c), on four cores and
# with fuzz busy beside them, each start with all of them zero, whatever ran in the slot or
# on the core before, and find their own pattern there after every call, sleep and timer tick
# for 3 seconds. Then two more start in slots others have left, and find them zero too.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/fpregs.elf build/progs/fuzz.elf || fail "the programs did not build"
card=$T/sd-fpregs.img
E=build/progs/fpregs.elf
python3 tools/mksd.py "$card" fa=$E fb=$E fc=$E fd=$E fe=$E ff=$E fuzz=build/progs/fuzz.elf >/dev/null || fail "no card"
out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, DOCK
run = lambda p: [f"run {p}\r".encode(), wait_for(f"terminal: run {p} ")]
done = lambda n: wait_for("fpregs: slot", n)      # each says two lines: as it starts, as it ends
steps = [mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"]), wait_for("terminal: opened"),
         *run("fa"), *run("fb"), *run("fc"), *run("fd"), *run("fuzz"), done(8),
         mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"]), *run("fe"), *run("ff"), done(11), pause(1.5), b"ps\r"]
sys.exit(boot(60, steps=steps, until="terminal: ps", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(fpregs|terminal: run|leanos: slot)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -qE "PANIC|exception in the kernel" && fail "the kernel stopped"
[ "$(echo "$out" | grep -c ": started with every register zero$")" = 6 ] || fail "a program started with something in its registers"
[ "$(echo "$out" | grep -cE "^fpregs: slot 1[0-5]: kept, [0-9]+ rounds$")" = 6 ] || fail "a program's registers changed under it"
echo "ok: six programs each start with clean floating-point registers and keep their own"
