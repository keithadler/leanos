#!/bin/bash
# tty-clock and ncurses (third_party, both unchanged), the clock on the card people use. The
# card's settings.txt says UTC+5:30, and a time server on the host (as in test/timezone.sh) says
# it is 2026-12-31 20:00:00 UTC. The dock's Clock must show the time there in its big figures,
# read back here from the screen, go on second by second, and follow Settings to UTC+5:45 while it
# runs. Q closes it.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
printf 'zone UTC+5:30\nbackground Indigo\n' > "$T/settings.txt"
python3 tools/mksd.py "$T/sd-tty-clock.img" clock=build/progs/tty-clock.elf clock.icon=build/icons/clock.icon \
  settings.txt="$T/settings.txt" >/dev/null || fail "no card"
ntp_port=$((20000 + RANDOM % 20000))
python3 - $ntp_port <<'NTP' &
import socket, struct, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", int(sys.argv[1])))
when = 1798747200 + 2208988800           # 2026-12-31 20:00:00 UTC, in NTP's seconds since 1900
while True:
    q, a = s.recvfrom(512)
    if len(q) >= 48 and q[0] & 7 == 3:
        s.sendto(bytes([0x24, 2, 6, 0xec]) + bytes(20) + q[40:48] + struct.pack(">IIII", when, 0, when, 0), a)
NTP
ntp=$!
trap 'kill $ntp 2>/dev/null; wait $ntp 2>/dev/null' EXIT
sleep 1
out=$(NTP=$ntp_port python3 - "$T/sd-tty-clock.img" <<'PY'
import os, sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, pause, snap, DOCK, TITLE_H
keys = lambda s: [c.encode() for c in s]
click = lambda p: [mouse("d", *p), mouse("u", *p)]
steps = [wait_for("usb: network: ", 2), *click(DOCK["Terminal"]), wait_for("terminal: opened"),
         *keys(f"ntp 10.0.2.2:{os.environ['NTP']}\r"), wait_for("terminal: ntp"),
         *click(DOCK["Clock"]), wait_for("clock: opened"), pause(1),
         snap("tick0"), pause(1.5), snap("tick1"), pause(1.5), snap("tick2"), pause(1.5), snap("tick3"),   # past one tick each
         *click(DOCK["Settings"]), wait_for("settings: time zone"), *wclick("Settings", 439, TITLE_H + 62),
         wait_for("display: time zone UTC+5:45, as"), *click(DOCK["Clock"]), pause(2), snap("zone"),
         b"q", wait_for("clock: exit 0"), *click(DOCK["Terminal"]), *keys("ls\r")]
sys.exit(boot(75, net=True, steps=steps, until="terminal: ls", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" > "$T/tty-clock.txt"
echo "$out" | grep -E "^(clock|apps: clock|terminal: ntp|display: time zone|leanos: slot .*stopped)" | sed "s/:$ntp_port/:NTP/; s/^/  | /"
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
python3 - "$T" <<'PY' || fail "the clock's figures"
import os, re, sys
sys.path.insert(0, "test")
from run import window_pos, TITLE_H
T = sys.argv[1]
wx, wy = window_pos(open(os.path.join(T, "tty-clock.txt")).read(), "clock")
# Its figures (ttyclock.h): 3 by 5 squares, each two characters of the 80 by 24 wide, in a frame
# of 54 by 7 in the middle; a character is 7 by 16 pixels, from (6, 5) (user/posix/leanos.c).
SHAPES = ["111101101101111", "001001001001001", "111001111100111", "111001111001111", "101101111001001",
          "111100111001111", "111100111101111", "111001001001001", "111101111101111", "111101111001111"]
def seconds(name):
    w, h, px = 0, 0, open(os.path.join(T, name + ".ppm"), "rb").read()
    _, dims, _, px = px.split(b"\n", 3)
    w, h = map(int, dims.split())
    def lit(col, row):
        x, y = wx + 6 + 7 * col + 7, wy + TITLE_H + 5 + 16 * row + 8
        r, g, b = px[(y * w + x) * 3:(y * w + x) * 3 + 3]
        return "1" if g > 150 and g > r else "0"
    got = [SHAPES.index("".join(lit(80 // 2 - 54 // 2 + at + 2 * c, 24 // 2 - 7 // 2 + 1 + r) for r in range(5) for c in range(3)))
           for at in (1, 8, 20, 27, 39, 46)]
    a, b, c, d, e, f = got
    print(f"  | {name}: {a}{b}:{c}{d}:{e}{f}")
    return (a * 10 + b) * 3600 + (c * 10 + d) * 60 + e * 10 + f
ticks = [seconds(f"tick{i}") for i in range(4)]
base = 1 * 3600 + 30 * 60                       # 20:00 UTC is 01:30 at UTC+5:30
assert base <= ticks[0] <= base + 20, ticks
assert all(1 <= b - a <= 3 for a, b in zip(ticks, ticks[1:])), ticks
assert 900 < seconds("zone") - ticks[3] < 900 + 30, "not the time at UTC+5:45"
PY
echo "ok: tty-clock, unchanged, on ncurses shows the time in the chosen zone, second by second, and follows it"
