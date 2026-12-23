#!/bin/bash
# More windows waiting than the display has reply slots. The kernel gives a task 8 reply
# slots (maxCallers); the display shows up to 12 windows and holds each waiting window's call
# (OP_WAIT) until it has an event. It used to hold every one: with 8 windows waiting, the
# next call to it (an app asking for a window) made each of its receives fail as full, it
# retried for ever, and no key or click reached anyone again. Now it holds at most 7 and
# answers the one waiting longest with no event; that app asks again a moment later.
#
#   1. The freeze as it was found: the shell and Files open, hog (user/progs/chaos.c) in the five
#      other open slots (Apps starts the fifth: the shell's commands need a slot), each
#      waiting on its window: 8 windows wait. Security, started from the dock, must get its window; a click in it must reach it (it reports again); keys typed
#      into the shell must reach it (it writes a file of 2 bytes and reads it back); a click
#      in Files must reach Files.
#   2. The most windows the display shows: two hogs stopped, Settings, then wins,
#      which opens windows until the display refuses one: 12 windows, 11 waiting.
#      Keys still reach the shell, clicks still reach Security and Files.
#   3. No spinning: the host CPU QEMU uses while 11 windows wait with nothing to do stays
#      near what it uses while 2 wait, and the whole run makes a bounded number of system
#      calls. A parked app asks again every WAIT_AGAIN_MS (app.h), and while the slots are
#      taken the display answers it at once, without letting another go; an app that asked
#      again at once would keep a core busy.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/chaos.elf || fail "chaos did not build"
card=$T/sd-freeze.img
python3 test/mkcard.py "$card" hog=build/progs/chaos.elf wins=build/progs/chaos.elf >/dev/null || fail "no card"

out=$(python3 - "$card" <<'PY'
import os, subprocess, sys, time
from collections import Counter
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, wclick, DOCK
card = sys.argv[1]
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [s.encode()]
front = click(*DOCK["Shell"])       # a new window takes the keys: give them back to the shell
FILES = wclick("Files", 300, 88)       # in Files' window, right of its list, clear of the rest
seen = Counter({"files: showing": 1})   # Files shows its first file as it opens
SECURITY = wclick("Security", 300, 14 + 30)   # beside its heading
def wait(prefix):
    seen[prefix] += 1
    return wait_for(prefix, seen[prefix])
def run(name, ready):
    return [*keys(f"run {name}\r"), wait(ready), *front]

def qemu_cpu():
    """Host CPU seconds QEMU (this script's child) has used so far, or None if the host
    would not say. On a busy host pgrep or ps now and then comes back with nothing (with
    four tests at once, one such reading counted as 0 seconds made the measurement -253% of
    a core, and the test failed with a system that was fine), so a reading that finds no
    QEMU is taken again, for up to a second, and never counted as 0."""
    for _ in range(20):
        total, found = 0.0, False
        kids = subprocess.run(["pgrep", "-P", str(os.getpid())], capture_output=True, text=True).stdout.split()
        for pid in kids:
            t = subprocess.run(["ps", "-o", "time=", "-p", pid], capture_output=True, text=True).stdout.strip()
            if not t:
                continue
            days, _, t = t.rpartition("-")
            secs = sum(float(p) * 60 ** i for i, p in enumerate(reversed(t.split(":"))))
            total += secs + 86400 * int(days or 0)
            found = True
        if found:
            return total
        time.sleep(0.05)
    return None

samples = []
def on_line(line):
    print(line, flush=True)
    if line.startswith("sh: ps"):
        samples.append((time.monotonic(), qemu_cpu()))
        if len(samples) % 2 == 0:
            (t0, c0), (t1, c1) = samples[-2:]
            if c0 is None or c1 is None or c1 < c0:   # CPU time used never goes down
                print(f"freeze: the host did not say how much CPU QEMU used ({c0} s, then {c1} s)", flush=True)
            else:
                print(f"freeze: QEMU used {100 * (c1 - c0) / (t1 - t0):.0f}% of a host core for {t1 - t0:.1f} s", flush=True)

IDLE = [*keys("ps\r"), wait("sh: ps"), pause(6), *keys("ps\r"), wait("sh: ps")]
steps = [*click(*DOCK["Shell"]), wait("sh: opened"),
         *click(*DOCK["Files"]), wait("files: opened"), *front, *IDLE]
# 1. eight windows wait, then Security asks for one
for k in range(11, 15): steps += run("hog", f"chaos: hog in slot {k}:")
# the fifth, in the slot the shell's own commands use, from Apps
steps += [*click(*DOCK["Apps"]), wait("apps: opened"), b"hog", wait('apps: find "hog"'), b"\r", wait("chaos: hog in slot 15:"), *front]
steps += [*click(*DOCK["Security"]), wait("security: opened"), wait("security: 1"),
          *SECURITY, wait("security: 1"),
          *front, *keys("write a.txt Hi\r"), wait("sh: write a.txt"),
          *keys("read -r x < a.txt; log a.txt holds $x\r"), wait("sh: a.txt holds"),
          *click(*DOCK["Files"]), *FILES, wait("files: showing"), *front]
# 2. twelve windows, eleven waiting
ROW5, QUIT = wclick("Apps", 120, 30 + 58 + 34 * 5 + 16), b"\x7f"
steps += [*click(*DOCK["Apps"]), b"\x11", wait("apps: slot 15: hog"), *ROW5, wait("apps: selected hog in slot 15"),
          QUIT, wait("apps: quit hog in slot 15?"), b"\r", wait("apps: quit hog in slot 15 ->"),
          *click(*DOCK["Settings"]), wait("settings: opened"),
          *front, *keys("stop 14\r"), wait("proc: stop 14"),
          *run("wins", "chaos: wins in slot 14:"),
          *click(*DOCK["Security"]), *SECURITY, wait("security: 1"),
          *front, *keys("write a.txt Hi!\r"), wait("sh: write a.txt"),
          *keys("cat a.txt\r"), wait("sh: cat a.txt"),
          *click(*DOCK["Files"]), *FILES, wait("files: showing"), *front, pause(1)]
# 3. idle with eleven waiting, then switch off
steps += [*IDLE, pause(1), *click(40, 15), *click(60, 80), wait("leanos: switched off")]
sys.exit(boot(90, steps=steps, sd=card, on_line=on_line))
PY
)
status=$?
echo "$out" > "$T/serial.txt"                # the whole transcript, for a failure
echo "$out" | grep -E "^(chaos: (hog|wins) |security: |display: more windows|sh: (cat|ps|kill)|files: showing|freeze: |leanos: (switched off|PANIC))" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status): the display froze?"
echo "$out" | grep -qE "PANIC|exception in the kernel" && fail "the kernel stopped"
bad=$(echo "$out" | grep -E "^leanos: [a-z]+ stopped" | grep -vE "^leanos: (mallory|carol) stopped" | head -1)
[ -z "$bad" ] || fail "a server or app stopped: $bad"

[ "$(echo "$out" | grep -c "^chaos: hog in slot 1[0-5]: 64 capabilities, 8192 pages mapped, a window, 100 grants to the display, 0 surprises$")" = 5 ] \
  || fail "not all five hogs reached their limits and waited on a window"
echo "$out" | grep -q "^display: more windows wait than the 7 calls it holds: " \
  || fail "the display never had more windows waiting than it holds"
[ "$(echo "$out" | grep -c "^security: opened a window -> ok$")" = 1 ] \
  || fail "Security did not get its window with 8 windows waiting"
[ "$(echo "$out" | grep -c "^security: [0-9]* verified")" -ge 3 ] || fail "a click in Security did not reach it"
cats=$(echo "$out" | grep "^sh: cat a.txt")
echo "$out" | grep -qx "sh: a.txt holds Hi" || fail "keys typed into the shell did not reach it"
[ "$cats" = "sh: cat a.txt -> 3 bytes" ] || fail "with 12 windows, keys typed into the shell did not reach it: $cats"
[ "$(echo "$out" | grep -c "^files: showing")" -ge 3 ] || fail "a click in Files did not reach it"
echo "$out" | grep -q "^chaos: wins in slot 14: 4 windows, then the display refused one$" \
  || fail "the display did not show exactly 12 windows: $(echo "$out" | grep "^chaos: wins")"
echo "$out" | grep -q "^leanos: switched off" || fail "the machine did not switch off"

# No spinning: 11 windows waiting cost about what 2 do.
cpu=$(echo "$out" | sed -n 's/^freeze: QEMU used \([0-9]*\)% .*/\1/p')
[ "$(echo "$cpu" | wc -l | tr -d ' ')" = 2 ] || fail "no CPU measurement: $(echo "$out" | grep "^freeze: " | tr '\n' ';')"
two=$(echo "$cpu" | sed -n 1p)
eleven=$(echo "$cpu" | sed -n 2p)
[ "$eleven" -le $((two + 40)) ] || fail "with 11 windows waiting QEMU used $eleven% of a host core, with 2 $two%: something spins"
calls=$(echo "$out" | sed -n 's/^leanos: switched off (\([0-9]*\) system calls.*/\1/p')
[ -n "$calls" ] && [ "$calls" -le 150000 ] || fail "$calls system calls in the run: something spins (about 100,000 without: each command the shell runs is a process made, some 1,900)"
echo "ok: Security opened with 8 windows waiting, 12 windows with 11 waiting, keys and clicks still reach apps; idle QEMU at $two% of a core with 2 windows waiting, $eleven% with 11; $calls system calls"
