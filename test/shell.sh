#!/bin/bash
# The shell (dash, third_party/dash) and the tools in bin/ (sbase, third_party/sbase): the dock opens
# it; a script tries every tool and what a shell does with programs; then, at the keyboard, Ctrl-C,
# the arrows and a job in the background. It reaches every file on the card; what it `run`s does not.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/sd-desktop.img || fail "the card did not build"
cat > "$T/t.sh" <<'SH'
is() { [ "$2" = "$3" ] || { echo "WRONG $1: <$2>"; bad=1; }; }
w=$(printf 'pear\nfig\napple\nfig\n' | tee w.txt)
is tee "$(cat w.txt)" "$w"
sort w.txt | uniq -c > u; is sort-uniq "$(echo $(cat u))" "1 apple 2 fig 1 pear"
is basename "$(basename /a/b.c .c) $(dirname /a/b.c)" "b /a"
is cut "$(echo a:b:c | cut -d: -f2)" b
is grep "$(grep -c fig w.txt)" 2
grep -q plum w.txt; is grep-none $? 1
is wc "$(wc -l < w.txt | tr -d ' ')" 4
is head "$(head -n 1 w.txt)" pear
is sha256sum "$(printf abc | sha256sum | cut -c1-16)" ba7816bf8f01cfea
is md5sum "$(printf abc | md5sum | cut -c1-8)" 90015098
is cksum "$(printf abc | cksum | cut -d' ' -f1)" 1219131554
is seq "$(echo $(seq 3 -1 1))" "3 2 1"
is expr "$(expr 6 '*' 7)" 42
is arithmetic $((6 * 7)) 42
is nl "$(nl w.txt | sed -n 2p | tr -d ' \t')" 2fig
is od "$(echo $(printf AB | od -An -b))" "101 102"
is paste "$(paste -s -d, w.txt)" pear,fig,apple,fig
is fold "$(echo $(echo abcdef | fold -w 3))" "abc def"
is expand "$(printf 'a\tb' | expand -t 4)" "a   b"
is strings "$(printf '\001\002hello\003' | strings)" hello
is tsort "$(echo $(echo a b b c | tsort))" "a b c"
is uname "$(uname)" leanos
is env "$(env A=1 printenv A)" 1
is which "$(which ls)" /bin/ls
echo 1 2 3 > n; is xargs "$(echo $(xargs -n 1 echo n < n))" "n 1 n 2 n 3"
is date "$(date -u -d 86400 +%Y-%m-%d)" 1970-01-02
is cal "$(cal 2 2027 | head -n 1 | tr -d ' ')" February2027
is dd "$(echo abcdef | dd bs=1 count=3 2> /dev/null)" abc
is yes "$(yes | head -n 2 | wc -l | tr -d ' ')" 2
is ed "$(printf '2s/fig/date/\n1p\nw\nq\n' | ed -s w.txt; sed -n 2p w.txt)" "pear
date"
mkdir -p d/e && cp w.txt d/e/x && mv d/e/x d/e/y && touch d/z
is find "$(find d | sort | tr '\n' ' ')" "d d/e d/e/y d/z "
is cp "$(cmp w.txt d/e/y && echo same)" same
cp -r d f; is cp-r "$(ls f | tr '\n' ' ')" "e z "
is du "$(du -s d | wc -l | tr -d ' ')" 1
rmdir d 2> /dev/null; is rmdir "$(ls -d d)" d
rm -r d f; is rm "$(ls | grep -c '^[df]$')" 0
sort w.txt > s; is comm "$(echo date | comm -12 - s)" date
is join "$(echo 'k 1' > a; echo 'k 2' | join a -)" "k 1 2"
is split "$(split -l 2 w.txt q; echo q*)" "qaa qab"
is here "$(tr a-z A-Z <<END
here
END
)" HERE
printf '#!/bin/sh\necho script $1\n' > s.sh; is script "$(./s.sh x)" "script x"
is subshell "$(cd /bin; pwd) $PWD" "/bin /apps/sh"
is trap "$(trap 'echo t' USR1; kill -USR1 $$ 2> /dev/null; trap 'echo bye' EXIT; echo in)" "in
bye"
trap 'got=yes' USR1; kill -USR1 $$; is signal "$got" yes
(kill -TERM $(sh -c 'echo $PPID') 2> /dev/null); sleep 0
sleep 60 & sleep 1; kill $!; wait $!; is kill $? 143
nosuch 2> /dev/null; is not-found $? 127
is whole-card "$(cut -c1-7 /welcome.txt) $(ls / | grep -c '^welcome.txt$')" "Welcome 1"
echo x > /new; is write "$(cat /new)" x; rm /new
is lua "$(echo 'print(6 * 7)' > a.lua; lua a.lua)" 42
is ps "$(ps | grep -c running)" 9
run nosuch 2> err; is run-none "$? $(cat err)" "1 run: nosuch: no such program"
run w.txt 2> err; is run-text "$? $(cat err)" "1 run: w.txt: not a program leanos can run"
stop 13 2> err; is stop-none "$? $(cat err)" "1 stop: nothing running there"
is full "$(a() { echo 1 | cat | cat | cat | cat; }; a 2>&1 | grep -c -i fork)" 1
SH
card=$T/sd-shell.img
python3 - "$card" "$T/t.sh" <<'PY' || fail "no card"
import subprocess, sys
spec = subprocess.run(["make", "-s", "shell-card-spec"], capture_output=True, text=True, check=True).stdout.split()
subprocess.run([sys.executable, "tools/mksd.py", sys.argv[1], *spec, "apps/sh/t.sh=" + sys.argv[2]], check=True, stdout=subprocess.DEVNULL)
PY
out=$(python3 - "$card" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wait_after, pause, snap, DOCK
started = r"^proc: process (\d+) became another program,"
def interrupt_sleep(marker):
    # Ctrl-C clears queued input. Wait for the foreground sleep to exec, then
    # for that same PID (not a background job) to exit before typing again.
    return [wait_after(marker, started), b"\x03",
            wait_after(marker, started + r"[\s\S]*^proc: process \1 ended,")]

steps = [mouse("d", *DOCK["Shell"]), mouse("u", *DOCK["Shell"]), wait_for("sh: opened"), pause(0.5),
         b"cd; . ./t.sh > out 2> err; echo done ${bad-well} >> out; exec 3> mark; sh -c 'exit 9'\r", wait_for("sh: exit 9"), pause(0.5),
         b"una\t>> keys\r", pause(0.6),
         b"echo /bin/unam\t>> keys\r", pause(0.5),
         b"echo kept\x0c\x1b[5~\x1b[6~ >> keys\r", pause(0.5),
         b"echo foreground > /dev/log; sleep 60\r", *interrupt_sleep("sh: foreground"),
         # The terminal handles EV_COPY as Ctrl-C without sending clipboard data.
         # Let the display's 2 s copy request expire on the guest clock before the next one.
         b"echo $? >> keys; sleep 3; echo recorded > /dev/log\r", wait_for("sh: recorded"),
         b"while :; do echo x; done\r", pause(1), b"\x03", pause(0.7),
         b"echo $? loop >> keys; sleep 3; echo looped > /dev/log\r", wait_for("sh: looped"),
         b"echo one two >> keyx\x1b[D\x7fys\x1b[C\x7f\r", pause(0.7), b"\x1b[A\r", pause(0.7),       # keyx -> keys; again
         b"echo gone\x15echo a b\x17c >> keys\r", pause(0.7),
         # Start the background sleep first so its exec cannot be mistaken for the foreground one.
         b"echo background > /dev/log; sleep 5 && echo late >> keys & echo job > /dev/log\r",
         wait_for("sh: job"), wait_after("sh: background", started),
         b"echo now > /dev/log; sleep 60\r", *interrupt_sleep("sh: now"),
         b"wait; echo waited > /dev/log\r", wait_for("sh: waited"),
         b"sleep 1 & sleep 60 &\r", pause(0.5), b"jobs | wc -l | tr -d ' ' >> keys\r", pause(0.9), b"kill %2; fg %1; echo back >> keys\r", pause(2),
         b"cat >> keys\r", pause(0.7),
         b"typed\r", b"\x04", pause(0.7), snap("shell"), b"exit 6\r", wait_for("proc: process 2 ended"), pause(0.5)]
sys.exit(boot(400, steps=steps, until="proc: process 2 ended", sd=sys.argv[1], settle=1))
PY
)
status=$?
echo "$out" | grep -E "^(sh: (opened|exit [1-9])|proc: run|leanos: .*(stopped|PANIC))" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
python3 test/cardfile.py "$card" apps/sh/out > "$T/shell-out.txt" || fail "no output from the script"
[ "$(cat "$T/shell-out.txt")" = "done well" ] || { cat "$T/shell-out.txt"; fail "the script"; }
keys=$(python3 test/cardfile.py "$card" apps/sh/keys)
[ "$keys" = "leanos
/bin/uname
kept
130
130 loop
one two
one two
a c
late
2
back
typed" ] || { echo "$keys"; fail "what was typed"; }
echo "$out" | grep -qx "sh: exit 6" || fail "exit's status"
echo "ok: the shell runs every tool in bin/, pipes, scripts, traps and jobs; Ctrl-C stops what it runs and not the shell or its jobs; the arrows edit and bring lines back"
