#!/bin/bash
# The programs on the card, used the way a person would: from the shell, one after another,
# each in its own open slot. The tour must see every attack refused.
set -u
cd "$(dirname "$0")/.."
fail() { echo "FAIL: $*"; exit 1; }

out=$(python3 - <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, DOCK
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [c.encode() for c in s]
UP, DOWN, RIGHT, LEFT = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[D"
term = click(*DOCK["Shell"])         # its dock icon brings the shell to the front
steps = [*click(*DOCK["Shell"]), wait_for("sh: opened"),
         *keys("run tour\r"), wait_for("tour: opened"),
         *[b"\r" for _ in range(11)], wait_for("tour: The difference"),
         *click(*DOCK["Calculator"]), wait_for("bc: opened"),
         *term, *keys("run snake\r"), wait_for("snake: opened"), UP, wait_for("snake: game over"),
         *term, *keys("run life\r"), wait_for("life: 30 generations"),
         *term, *keys("stop 11\r"), wait_for("proc: stop 11"),      # the tour, for its slot
         *term, *keys("run tiles\r"), wait_for("tiles: opened"),
         *[LEFT, UP, RIGHT, DOWN] * 3, wait_for("tiles: 3 moves"),
         *term, *keys("run bc\r"), wait_for("sh: bc is already open"),
         *term, *keys("ps\r"), wait_for("sh: ps"),
         # the sixth, in the slot the shell's own commands had
         *click(*DOCK["Apps"]), wait_for("apps: opened"), *click(*DOCK["Clock"]), wait_for("apps: clock")]
sys.exit(boot(150, steps=steps, until="clock: opened", settle=2))
PY
)
status=$?
echo "$out" | grep -E "^(tour|bc|snake|life|tiles|apps|clock|sh: ps|proc: run|display: (.* already open|open .* from the dock))" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
for page in "Your files" "Other programs' memory" "The disk" "Your keystrokes" "What you copy" "No all-powerful account"; do
  echo "$out" | grep -E "^tour: $page: " | grep -q " -> refused" || fail "the tour's attack was not refused: $page"
done
echo "$out" | grep -qx "tour: Writing, then running code: Ask for memory both writable and executable -> refused, got rw-: never both" || fail "write+execute"
echo "$out" | grep -qE "^tour: Tampered programs: Check every program the manifest names -> [0-9]+ match, 0 refused$" || fail "tamper check"
[ "$(echo "$out" | grep -c "^tour: ")" -ge 12 ] || fail "the tour did not show every page"
echo "$out" | grep -qE "^snake: game over, score [0-9]+$" || fail "snake did not end at the wall"
echo "$out" | grep -qx "life: 30 generations" || fail "life did not run"
echo "$out" | grep -qE "^tiles: 3 moves, score [0-9]+$" || fail "tiles did not move"
echo "$out" | grep -qx "apps: bc started in slot 12" || fail "the dock's Calculator did not start bc through Apps"
echo "$out" | grep -qx "apps: clock started in slot 15" || fail "the dock's Clock did not start clock through the open Apps"
[ "$(echo "$out" | grep -c "^apps: opened")" = 1 ] || fail "Apps showed a window when the dock only asked it to start bc"
echo "$out" | grep -qx "sh: bc is already open" || fail "a second run of bc started another copy"
echo "$out" | grep -qx "display: bc is already open; brought it to the front" || fail "the display did not bring bc forward"
echo "$out" | grep -qx "sh: ps -> 10 running" || fail "ps did not count the running programs"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
echo "ok: the tour sees every attack refused; snake, life and tiles run from the shell, bc and clock from the dock, six at once with the shell, one copy of each"
