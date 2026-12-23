#!/bin/bash
# Starting an open slot again while the display still knows its last run. The kernel's start
# frees every reply slot held for the last run (the next caller takes the first free one)
# and takes back the pixels it lent the display. If the display kept its records of that run,
# it would answer the new caller with another window's event, or wait on a dead window and
# never deliver the new one's, or draw pixels it no longer has.
#
# restart (user/progs/restart.c), on a card of its own under several names: alpha, beta and
# gamma each open a window, wait on it and print every event they get, with their name.
#
#   1. alpha waits on its window (the display holds its call); `kill 10` stops it, `run beta`
#      starts beta in the same slot. Keys and a click go to beta, and to nobody else.
#   2. blip opens a window in slot 12, then exits by itself while the shell is loading gamma:
#      after the shell has asked the display whether gamma is open, before it starts it, with
#      no message to the display in between (blip watches the file server get slow). gamma
#      starts in slot 12. The old display kept blip's window until its next message and
#      then drew it from pixels the start had taken back: it stopped (a data abort). Where
#      that window was hidden, gamma's wait was held on it instead, and the key typed into
#      gamma's window never reached gamma. Now a launcher calls the display just before it
#      starts a slot, and the display forgets stopped programs' windows before it answers
#      any call.
#   3. Keys and clicks to gamma, beta and the shell reach each, and only it; gamma's close
#      button closes gamma; the display lives on to switch the machine off.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/restart.elf || fail "restart did not build"
card=$T/sd-restart.img
p=build/progs/restart.elf
python3 test/mkcard.py "$card" alpha=$p beta=$p blip=$p gamma=$p >/dev/null || fail "no card"

out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wmouse, wclick, CLOSE, DOCK
card = sys.argv[1]
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [s.encode()]
TERM = wclick("sh", 164, 174)     # in the shell's window, once it is moved to the right
BETA = wclick("beta", 14, 48)           # in slot 11's window: (14, 18) in its pixels
GAMMA = wclick("gamma", 74, 77)         # in slot 12's window: (74, 47) in its pixels
GAMMA_CLOSE = wclick("gamma", *CLOSE)   # that window's close button
steps = [*click(*DOCK["Shell"]), wait_for("sh: opened"),
         wmouse("d", "sh", 164, 12), wmouse("v", "sh", 164 + 220, 12),
         wmouse("v", "sh", 164 + 440, 12), wmouse("u", "sh", 164 + 440, 12),
         wait_for("display: moved sh's window"),
         # 1. kill + run into the slot of a program the display holds a call for
         *keys("run alpha\r"), wait_for("restart: alpha in slot 11: opened"), *TERM,
         *keys("stop 11\r"), wait_for("proc: stop 11"),
         *keys("run beta\r"), wait_for("restart: beta in slot 11: opened"),
         *keys("b"), wait_for("restart: beta in slot 11: event 1 "),
         *BETA, wait_for("restart: beta in slot 11: event 2 "),
         # 2. a program that stops by itself between the shell's question and its start
         *TERM, *keys("run blip\r"), wait_for("restart: blip in slot 12: ready"), *TERM,
         *keys("run gamma\r"), wait_for("proc: run gamma"), wait_for("restart: gamma in slot 12: opened"),
         # 3. every app gets its own events, and only those
         *keys("g"), wait_for("restart: gamma in slot 12: event 1 "),
         *BETA, wait_for("restart: beta in slot 11: event 2 ", 2),
         *GAMMA, wait_for("restart: gamma in slot 12: event 2 "),
         *TERM, *keys("ps\r"), wait_for("sh: ps"),
         *GAMMA_CLOSE, wait_for("restart: gamma in slot 12: event 5 "),
         *TERM, *keys("ps\r"), wait_for("sh: ps", 2),
         *click(40, 15), *click(60, 80), wait_for("leanos: switched off")]
sys.exit(boot(120, steps=steps, sd=card))
PY
)
status=$?
echo "$out" > "$T/serial.txt"                # the whole transcript, for a failure
echo "$out" | grep -E "^(restart: |sh: (run|kill|ps)|display: (a program from the SD card stopped|.*unseen|the kernel dropped)|leanos: (switched off|PANIC)|leanos: .* stopped:)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status): an event went astray, or the display stopped?"
echo "$out" | grep -qE "PANIC|exception in the kernel" && fail "the kernel stopped"
bad=$(echo "$out" | grep -E "^leanos: [a-z ]+ stopped: " | grep -vE "^leanos: (mallory|carol) stopped" | head -1)
[ -z "$bad" ] || fail "a server or app stopped: $bad"

events() { echo "$out" | grep "^restart: $1 in slot" | grep -v ": opened\|: ready\|: the file server"; }
[ -z "$(events alpha)" ] || fail "alpha, stopped while it waited, got events: $(events alpha)"
[ "$(events beta)" = "restart: beta in slot 11: event 1 b 0
restart: beta in slot 11: event 2 14 18
restart: beta in slot 11: event 2 14 18" ] || fail "beta did not get exactly its key and its two clicks: $(events beta)"
[ "$(events gamma)" = "restart: gamma in slot 12: event 1 g 0
restart: gamma in slot 12: event 2 74 47
restart: gamma in slot 12: event 5 0 0" ] || fail "gamma did not get exactly its key, its click and its close: $(events gamma)"
[ -z "$(events blip)" ] || fail "blip got events: $(events blip)"
echo "$out" | grep -q "^restart: blip in slot 12: the file server was busy" || fail "blip did not stop by itself"
echo "$out" | grep -qx "proc: run gamma -> slot 12" || fail "gamma did not start in blip's slot"
[ "$(echo "$out" | grep -c "^display: a program from the SD card stopped; its window is gone")" = 2 ] \
  || fail "the display did not let go of alpha's and blip's windows before their slots started again"
echo "$out" | grep -qE "^display: (.*unseen|the kernel dropped)" && fail "a start got past the display unseen: $(echo "$out" | grep -E "^display: (.*unseen|the kernel dropped)")"
[ "$(echo "$out" | grep -c "^sh: ps -> ")" = 2 ] || fail "the shell did not get its keys"
echo "$out" | grep -q "^leanos: switched off" || fail "the machine did not switch off"
# Whether blip stopped inside the shell's load (the race this test is for) or a little early,
# which only a slow host makes happen: say which.
when=$(echo "$out" | grep -nE "^(restart: blip in slot 12: the file server|display: key return to a program from the SD card)" | tail -2 | head -1)
case "$when" in
  *"key return"*) how="while the shell loaded gamma" ;;
  *) how="before the shell was asked to run gamma (a slow host)" ;;
esac
echo "ok: slot 11 killed while waiting and slot 12 stopped by itself, both started again; blip stopped $how; each program got only its own events"
