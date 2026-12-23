#!/bin/bash
# less (third_party/less) in the shell: a file, a page on, a search, what is on the screen sent to a
# command, and what a pipe brings; its screen covers the shell's and gives it back.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/sd-desktop.img || fail "the card did not build"
card=$T/sd-less.img
python3 - "$card" <<'PY' || fail "no card"
import subprocess, sys
spec = subprocess.run(["make", "-s", "shell-card-spec"], capture_output=True, text=True, check=True).stdout.split()
subprocess.run([sys.executable, "tools/mksd.py", sys.argv[1], *spec], check=True, stdout=subprocess.DEVNULL)
PY
out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
# what is on the screen to a file; the shell less starts says when it is there
send = lambda f: [f"|.cat > {f}; echo {f} > /dev/log\r".encode(), wait_for("sh: " + f), pause(0.7), b"\r", pause(0.5)]
steps = [mouse("d", *DOCK["Shell"]), mouse("u", *DOCK["Shell"]), wait_for("sh: opened"), pause(0.5),
         b"cd; seq 500 > n; echo made > /dev/log; less n\r", wait_for("sh: made"), pause(2), snap("less-top"),
         b" ", pause(0.5), *send("two"),                       # the second page
         b"/^3.7\r", pause(0.7), b"n", pause(0.5), *send("found"),
         snap("less-found"), b"q", pause(1), snap("less-after"), b"\recho $? > ended; echo one > /dev/log\r", wait_for("sh: one"),
         b"seq 900 | less\r", pause(3), b"G", pause(1), b"\x1b[A", pause(0.5), *send("pipe"),
         b"q", pause(1), b"\recho $? >> ended; exit 6\r", wait_for("proc: process 2 ended"), pause(0.5)]
sys.exit(boot(240, steps=steps, until="proc: process 2 ended", sd=sys.argv[1], settle=1))
PY
)
status=$?
[ $status -eq 0 ] || { echo "$out" | tail -20; fail "the run did not finish (status $status)"; }
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
file() { python3 test/cardfile.py "$card" "apps/sh/$1"; }
ends() { file "$1" | sed -n '1p;$p' | tr '\n' ' '; }
for f in two found pipe ended; do echo "  | $f: $(ends $f)"; done
[ "$(ends two)" = "24 46 " ] || fail "the second page"
[ "$(ends found)" = "317 339 " ] || fail "a search, and the next one found"
[ "$(ends pipe)" = "877 899 " ] || fail "the end of what a pipe brings, one line up"
[ "$(ends ended)" = "0 0 " ] || fail "how it ended"
echo "ok: less shows a file and a pipe, a page or a line at a time, searches, and sends the screen to a command"
