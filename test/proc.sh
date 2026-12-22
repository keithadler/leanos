#!/bin/bash
# Programs that start programs: cproc (user/progs/cproc.c) forks, execs, waits, and talks to its
# children through pipes, by way of the process server (user/proc.c). It checks what a child gets
# and what it does not, that a program can have three at once and no more, and that the terminal is
# shared. It ends leaving a child behind, which must end with it.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/cproc.elf || fail "cproc did not build"
card=$T/sd-proc.img
python3 tools/mksd.py "$card" cproc=build/progs/cproc.elf bin/cproc=build/progs/cproc.elf >/dev/null || fail "no card"
out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
steps = [mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"]), wait_for("terminal: opened"),
         b"run cproc\r", wait_for("cproc: at the terminal"), pause(0.5), b"hello\r", wait_for("cproc: exit 0", 5),
         pause(0.3), b"bye\r", wait_for("cproc: opened"), wait_for("proc: process 18 forked"), pause(0.5),
         snap("proc"), b"x", wait_for("proc: process 18 ended")]
sys.exit(boot(60, steps=steps, until="proc: process 18 ended", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(cproc|proc|terminal: run|leanos: .*(stopped|PANIC))" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
echo "$out" | grep -qx "cproc: all well" || fail "cproc found something wrong: $(echo "$out" | grep '^cproc: WRONG')"
[ "$(echo "$out" | grep -c "^proc: process [0-9]* ended")" = "$(($(echo "$out" | grep -c "^proc: process [0-9]* forked") + 1))" ] ||
  fail "a process did not end"
echo "$out" | grep -q "^fs: refused the program in slot 15 a read of welcome.txt" || fail "a child read what its parent may not"
echo "ok: C programs fork, exec, wait, talk through pipes and share a terminal; a child reaches what its parent does and no more, at most three at once, and all end with the first"
