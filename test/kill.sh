#!/bin/bash
# Stopping a program: the shell runs clock from the card, then `kill 10` stops it (the kernel's
# stop, through the shell's launch capability for slot 11), whether it answers or not; the
# display server takes its window back. Killing it again finds nothing, and the shell cannot
# stop anything but the open slots.
set -u
cd "$(dirname "$0")/.."
fail() { echo "FAIL: $*"; exit 1; }
out=$(python3 - <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, DOCK
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [c.encode() for c in s]
steps = [*click(*DOCK["Shell"]), wait_for("sh: opened"),
         *keys("run clock\r"), wait_for("clock: opened"), *wclick("sh", 230, 150),
         *keys("stop 11\r"), wait_for("proc: stop"), *keys("stop 11\r"), wait_for("proc: stop", 2),
         *keys("stop 3; log stop 3 gives $?\r"), wait_for("sh: stop 3 gives"), *keys("ps\r"), wait_for("sh: ps")]
sys.exit(boot(90, steps=steps, until="sh: ps", settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(sh: (run|stop|ps)|proc: (run|stop)|clock: opened|display: .*gone)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
echo "$out" | grep -qx "proc: stop 11 -> stopped" || fail "kill did not stop clock"
echo "$out" | grep -qx "display: a program from the SD card stopped; its window is gone" || fail "the window stayed"
echo "$out" | grep -qx "proc: stop 11 -> nothing running" || fail "a stopped slot was stopped again"
echo "$out" | grep -qx "sh: stop 3 gives 2" || fail "kill reached past the open slots"
echo "$out" | grep -qx "sh: ps -> 6 running" || fail "ps still counts the stopped program"
echo "ok: kill stops a program from the card, and its window goes with it"
