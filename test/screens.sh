#!/bin/bash
# Monitors. leanos takes the size the firmware says the monitor has: booted at once with one
# of 1920x1080, one of 1366x768 (its rows are no multiple of 16 bytes) and one of 3840x2160
# (too large: drawn at 1920x1080, which the firmware scales up), it must draw all of the
# screen at that size, put the dock at the bottom center, open a window where a click in the
# far corner of the dock's row asks, and take a USB mouse to the screen's last pixel.
# (Every other test boots with 1024x600, which is what no monitor gives.)
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
fail() { echo "FAIL: $*"; exit 1; }
run() {
  mkdir -p "$T/screen-$1"
  LEANOS_TEST_DIR=$T/screen-$1 python3 - "$@" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, snap, usb_mouse, usb_touch, wait_for, pause, DOCK, SCRATCH
monitor, w, h = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
at = lambda name: (DOCK[name][0] + (w - 1024) // 2, h - 52)
lines = []
steps = [mouse("d", *at("Settings")), mouse("u", *at("Settings")), wait_for("display: Settings opened"), pause(0.5),
         *[usb_mouse(127, 127)] * 20, pause(0.5), snap("end")]
code = boot(40, on_line=lines.append, steps=steps, usb=True, screen=tuple(map(int, monitor.split("x"))))
out = "\n".join(lines)
for want in (f"leanos: the firmware says the screen is {monitor}", f"leanos: framebuffer {w}x{h} at ",
             f"display: desktop drawn on the {w}x{h} framebuffer", "display: Settings opened"):
    assert want in out, (monitor, "no line", want, out[-1500:])
data = open(f"{SCRATCH}/end.ppm", "rb").read()
head = f"P6\n{w} {h}\n255\n".encode()
assert data.startswith(head), (monitor, data[:20])
px = data[len(head):]
row = len(px) // h                 # QEMU may pad a row to 4 bytes (1366 pixels are 4098)
assert row in (3 * w, (3 * w + 3) // 4 * 4), (monitor, "rows of", row)
get = lambda x, y: tuple(px[y * row + 3 * x:y * row + 3 * x + 3])
# the background reaches every edge, each corner its own color, and none is black or white
for x, y in ((2, h - 40), (w - 60, h - 60), (w - 3, h // 2), (w // 2, h - 3)):
    assert 20 < sum(get(x, y)) < 500, (monitor, "not drawn at", x, y, get(x, y))
# the pointer, pushed far right and down, shows its tip in the last pixel
assert get(w - 1, h - 1) != get(w - 3, h - 1) or get(w - 1, h - 1) != get(w - 1, h - 3), (monitor, "no pointer in the corner")
print(f"ok: a {monitor} monitor: {w}x{h}")
PY
}
run 1920x1080 1920 1080 > "$T/screen-a.txt" 2>&1 & a=$!
run 1366x768 1366 768 > "$T/screen-b.txt" 2>&1 & b=$!
run 3840x2160 1920 1080 > "$T/screen-c.txt" 2>&1 & c=$!
bad=
wait $a || bad=1
wait $b || bad=1
wait $c || bad=1
cat "$T"/screen-{a,b,c}.txt
[ -z "$bad" ] || fail "a monitor's size was not used"
echo "ok: the desktop has the monitor's size, and the mouse reaches all of it"
