#!/bin/bash
# Copy and paste, and the rule behind it: text moves between programs only by the user's
# hand. At boot mallory asks the display for the clipboard (there is no such request) and
# puts text on it unasked (refused), so a paste into Terminal finds nothing. Then text typed in
# edit is copied (Ctrl+C on the serial line) and pasted into Terminal (Ctrl+V on the USB
# keyboard), which must receive exactly that text; Terminal's output goes back into
# edit through the Edit menu. The tour's clipboard page asks for what was copied
# and copies unasked, once with no copy asked of it and once 2.5 s after Ctrl+C in its
# window (too late): both refused, and the next paste is still what the user copied.
#
# Then cut (Ctrl+X, or Edit, Cut): the display asks the window in front as for a copy, with
# the cut flag, and the window deletes its own selection. Terminal cuts its command line
# (empty after it) and it is pasted back. In edit, End and Shift+Home select its line, Edit,
# Cut cuts it (and edit saves its file without it), and Ctrl+V pastes it back, where Shift+Left
# four times selects "hand", Ctrl+X cuts it and Ctrl+V into Terminal pastes it. Files, which
# does not know cut, only copies: the name it is renaming is still whole, and kept.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }

rm -f "$T"/paste-*.png "$T"/edit-menu.png "$T"/tour-clipboard.png "$T/screen.png"
out=$(python3 - <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, usb_key, wclick, DOCK, TITLE_H
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
TERM = wclick("Terminal", 364, 100)     # in Terminal's window, where no other window covers it
EDIT = wclick("edit", 300, 200)         # in edit, below its text: the cursor to the last line
FILE = "edit: saved apps/edit/untitled.txt "
keys = lambda s: [c.encode() for c in s]
COPY, PASTE, LEFT, RIGHT = b"\x03", b"\x16", b"\x1b[D", b"\x1b[C"
CUT, END, S_HOME, S_LEFT = b"\x18", b"\x1b[F", b"\x1b[1;2H", b"\x1b[1;2D"
steps = [wait_for("usb: ready"),
         *click(*DOCK["Terminal"]), wait_for("terminal: opened"),
         PASTE, wait_for("display: paste: nothing"),
         *keys("run edit\r"), wait_for("edit: opened a window"),
         *keys("echo copied by hand"), COPY, wait_for("display: copied"), *TERM,
         *usb_key("v", ctrl=True), wait_for("terminal: pasted"), pause(0.5), snap("paste-terminal"),
         b"\r", pause(0.3), *usb_key("c", ctrl=True), wait_for("display: copied", 2),   # what echo printed
         *EDIT, END, b"\r", *click(165, 15), wait_for("display: the Edit menu"), pause(0.3), snap("edit-menu"),
         *click(180, 108), wait_for("edit: pasted"), wait_for(FILE + "(34 bytes)"), pause(0.3), snap("paste-edit"),
         *TERM, *keys("run tour\r"), wait_for("tour: opened"),
         *[b"\r"] * 5, wait_for("tour: What you copy"), pause(0.3), snap("tour-clipboard"),
         COPY, wait_for("display: copy: asked a program"), pause(2.5),
         LEFT, RIGHT, wait_for("tour: What you copy", 2),
         *TERM, *keys("cat apps/edit/untitled.txt\r"), wait_for("terminal: cat apps"),
         PASTE, wait_for("terminal: pasted", 2), COPY, wait_for("terminal: copied the command line"),
         # cut: Terminal's command line, back again; edit's last line, and back (a click low in edit,
         # where no other window covers it); part of it to Terminal
         CUT, wait_for("terminal: cut the command line"), PASTE, wait_for("terminal: pasted", 3),
         *EDIT, END, S_HOME, *click(165, 15), wait_for("display: the Edit menu", 2),
         *click(180, 52), wait_for("edit: cut"), wait_for(FILE + "(20 bytes)"),
         PASTE, wait_for("edit: pasted", 2),
         *[S_LEFT] * 4, CUT, wait_for("edit: cut 4"), wait_for(FILE + "(30 bytes)"), *TERM, PASTE, wait_for("terminal: pasted", 4),
         # a program that does not know cut: Files, renaming, copies its name and deletes nothing
         *click(*DOCK["Files"]), wait_for("files: opened a window"), *wclick("Files", 60, TITLE_H + 50),
         b"r", wait_for("files: renaming "), CUT, wait_for("display: copied", 6), b"\r", wait_for("files: kept the name")]
sys.exit(boot(150, usb=True, steps=steps, until="files: kept the name", settle=0.5))
PY
)
status=$?
echo "$out" > "$T/serial.txt"            # where each window opened, for the pixel checks
echo "$out" | grep -E "^(mallory: (ask|put)|terminal: (copied|cut|pasted|cat|run)|edit: (copied|cut|pasted|saved)|files: (renaming|kept)|tour: What|display: (copy|cut|copied|paste|the Edit|.*(copy|request)))" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"

has() { echo "$out" | grep -qxF "$1" || fail "missing: $1"; }
count() { [ "$(echo "$out" | grep -cxF "$2")" = "$1" ] || fail "not $1 times: $2"; }

# Nothing reads the clipboard by asking, and nobody puts text on it unasked.
has "mallory: ask the display for what was copied -> refused, it has no such request"
has "mallory: put text on the clipboard without being asked -> refused"
has "display: mallory sent a copy nobody asked for; refused"
has "display: paste: nothing has been copied"

# edit to Terminal: exactly what was typed.
has "edit: copied 19 bytes -> ok"
has "display: copied 19 bytes from a program from the SD card"
has "display: paste: 19 bytes to Terminal"
has "terminal: pasted 19 bytes: echo copied by hand"

# Terminal (what echo printed) to edit, through the Edit menu.
has "terminal: copied the last command's output, 14 bytes -> ok"
has "display: copied 14 bytes from Terminal"
has "terminal: cat apps/edit/untitled.txt -> 34 bytes"
has "display: the Edit menu, for a program from the SD card"
count 2 "display: paste: 14 bytes to a program from the SD card"
count 2 "edit: pasted 14 bytes"          # here, and once more after the cut below
has "edit: saved apps/edit/untitled.txt (34 bytes)"

# The tour: no request reads the clipboard, a copy nobody asked for is refused, and so is
# one that comes after the 2 seconds a copy is open for. The clipboard is still Terminal's.
count 2 "tour: What you copy: Read the clipboard, and write it unasked -> refused, no such request; not asked"
has "display: a program from the SD card sent a copy nobody asked for; refused"
has "display: copy: asked a program from the SD card for its text"
has "display: a program from the SD card answered a copy too late; refused"
has "display: paste: 14 bytes to Terminal"
has "terminal: pasted 14 bytes: copied by hand"
has "terminal: copied the command line, 14 bytes -> ok"
count 2 "display: copied 14 bytes from Terminal"

# Cut: Terminal's command line goes, and comes back with a paste; edit's last line goes
# (and edit saves its file without it) and comes back; four letters of it go to Terminal; Files copies
# the name it is renaming and deletes nothing of it.
has "display: cut: asked Terminal for its text"
has "terminal: cut the command line, 14 bytes -> ok"
has "display: copied 14 bytes from Terminal, for a cut"
count 2 "terminal: pasted 14 bytes: copied by hand"
has "display: cut: asked a program from the SD card for its text"
has "edit: cut 14 bytes -> ok"
has "display: copied 14 bytes from a program from the SD card, for a cut"
has "edit: saved apps/edit/untitled.txt (20 bytes)"
has "edit: cut 4 bytes -> ok"
has "edit: saved apps/edit/untitled.txt (30 bytes)"
has "display: copied 4 bytes from a program from the SD card, for a cut"
has "terminal: pasted 4 bytes: hand"
has "display: cut: asked Files for its text"
name=$(echo "$out" | grep "^files: renaming " | tail -1 | sed 's/^files: renaming //')
has "display: copied ${#name} bytes from Files, for a cut"
has "files: kept the name $name"
[ "$(echo "$out" | grep -c "^display: copied ")" = 7 ] || fail "the clipboard changed more often than the user copied"

# Ctrl+C and Ctrl+V never reach an app as keys, from the serial line or the USB keyboard:
# the only keys the display logs as '?' (not printable) are the tour's two arrows, and in edit
# End twice, Shift+Home and Shift+Left four times. Nor does Ctrl+X.
[ "$(echo "$out" | grep -c "^display: key '?' to")" = 9 ] || fail "a control key reached an app"

python3 - "$T" <<'PYS' || fail "the screens are not what copy and paste drew"
import os, sys
sys.path.insert(0, "test")
from run import window_pos
log = open(os.path.join(sys.argv[1], "serial.txt")).read()
tx, ty = window_pos(log, "Terminal")
ex, ey = window_pos(log, "edit")
def load(name):
    data = open(os.path.join(sys.argv[1], name + ".ppm"), "rb").read()
    _, dims, _, px = data.split(b"\n", 3)
    w, h = map(int, dims.split())
    return lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
# Terminal's prompt line holds the pasted command: light text on its dark window, after "$ "
at = load("paste-terminal")
assert sum(1 for y in range(ty + 98, ty + 116) for x in range(tx + 24, tx + 194) if min(at(x, y)) > 150) > 150, \
    "the pasted command"
# the Edit menu is open under its name: a light panel below the menu bar; edit's
# second line is still empty behind it
at = load("edit-menu")
assert all(min(at(x, 40)) > 220 for x in range(160, 310)), ("the Edit menu", at(200, 40))
edit_text = lambda at: sum(1 for y in range(ey + 59, ey + 74) for x in range(ex + 12, ex + 144) if max(at(x, y)) < 110)
assert edit_text(at) < 5, ("edit's page before the paste", edit_text(at))
# then edit shows the pasted text on its second line: dark text on its light page
assert edit_text(load("paste-edit")) > 100, "edit's pasted line"
print("ok: the pasted command on Terminal's prompt, the Edit menu and edit's pasted line are on screen")
PYS
echo "ok: text moves between Terminal and edit only when the user copies, cuts and pastes; a cut deletes only in the window that knows it; nothing else reads or writes the clipboard"
