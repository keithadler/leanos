#!/bin/bash
# ssh (Dropbear's client, third_party/dropbear) to a real server: OpenSSH's sshd on this computer, for
# this run only, on 127.0.0.1, which takes one key and no password. dropbearkey makes the key on
# leanos; its public half goes to the server through the serial log. Then: a host not seen before is
# asked about, and no is no; yes remembers it; a command's output and exit status come back, and a
# file goes and comes whole; a session has a terminal of the window's size; a server whose key is
# not the one remembered is refused; and so is a login without the key.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
T=$(cd "$T" && pwd)
fail() { echo "FAIL: $*"; exit 1; }
sshd=$(PATH=$PATH:/usr/sbin:/sbin command -v sshd) || fail "no sshd on this computer"
D=$(mktemp -d)
P=$((20000 + RANDOM % 20000))
servers=()
trap 'kill "${servers[@]}" 2>/dev/null; wait 2>/dev/null; rm -rf "$D"' EXIT
serve() {       # PORT KEY AUTHORIZED: a server of its own key
  ssh-keygen -q -t ed25519 -N '' -C host -f "$D/$2" || fail "no host key"
  cat > "$D/$2.conf" <<CONF
Port $1
ListenAddress 127.0.0.1
HostKey $D/$2
PidFile none
AuthorizedKeysFile $D/$3
PasswordAuthentication no
KbdInteractiveAuthentication no
UsePAM no
LogLevel VERBOSE
StrictModes no
AllowTcpForwarding no
ForceCommand cd $D; [ -z "\$SSH_ORIGINAL_COMMAND" ] || exec /bin/sh -c "\$SSH_ORIGINAL_COMMAND"; exec env PS1='far> ' /bin/sh
CONF
  "$sshd" -D -e -f "$D/$2.conf" 2> "$T/$2.log" &
  servers+=($!)
}
: > "$D/keys"; : > "$D/none"
serve $P one keys; serve $((P + 1)) two keys; serve $((P + 2)) three none
sleep 1
kill -0 "${servers[@]}" || { cat "$T/one.log"; fail "the servers did not start"; }
out=$(D=$D P=$P WHO=$(id -un) python3 - <<'PY'
import os, sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
D, P, who = os.environ["D"], int(os.environ["P"]), os.environ["WHO"]
def ssh(p, rest=""): return f"ssh -p {P + p} {who}@10.0.2.2 {rest}".encode()
def let_in(line):                # the key leanos made, from the log, to the server's list
    print(line, flush=True)
    if line.startswith("sh: key "): open(D + "/keys", "w").write(line[8:] + "\n")
steps = [wait_for("usb: network"), mouse("d", *DOCK["Shell"]), mouse("u", *DOCK["Shell"]), wait_for("sh: opened"), pause(0.5),
         b"cd; command mkdir -p ~/.ssh; dropbearkey -t ed25519 -f ~/.ssh/id_dropbear > k; log key $(command grep ^ssh- k)\r", wait_for("sh: key"),
         ssh(0, "echo never; log no $?\r"), pause(6), b"n\r", wait_for("sh: no"),
         ssh(0, "'echo far $((6 * 7)); exit 5' > far; log far $? $(command cat far)\r"), pause(6), b"y\r", pause(2), snap("ssh-ask"), wait_for("sh: far"),
         b"seq 20000 > n; " + ssh(0, "'cat > n; cat n' < n > m; cmp n m; log whole $?\r"), wait_for("sh: whole"),
         ssh(0, "; log session $?\r"), pause(7), b"stty size > size; echo $TERM >> size; echo typed\r", pause(1.5), snap("ssh"),
         b"sleep 60\r", pause(1), b"\x03", pause(1), b"echo $? >> size; exit 3\r", wait_for("sh: session"),
         ssh(1, "echo never; log changed $?\r"), wait_for("sh: changed"),
         b"command rm ~/.ssh/known_hosts; " + ssh(2, "-y echo never; log shut $?\r") , wait_for("sh: shut"),
         b"exit 6\r", wait_for("proc: process 2 ended"), pause(0.5)]
sys.exit(boot(280, net=True, on_line=let_in, steps=steps, until="proc: process 2 ended", settle=1))
PY
)
status=$?
echo "$out" | grep -E "^sh: " | sed "s/$P/PORT/g; s/^/  | /"
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
was() { echo "$out" | grep -qx "sh: $1" || fail "$2"; }
was "no 1" "an unknown host was not refused on no"
was "far 5 far 42" "a command's output and exit status did not come back"
was "whole 0" "a file did not go and come whole"
was "session 3" "a session's exit status did not come back"
[ "$(cat "$D/size" 2>/dev/null)" = "24 80
xterm-256color
130" ] || { cat "$D/size"; fail "the session's terminal, or Ctrl-C in it"; }
was "changed 1" "a server with another key was not refused"
grep -q "^Accepted" "$T/two.log" && fail "the login went to a server with another key"
was "shut 1" "a login without its key"
grep -q "^Accepted" "$T/three.log" && fail "a server that knows no key let it in"
echo "ok: ssh asks about a new host and refuses a changed one, logs in with a key made on leanos, runs commands and sessions, and carries a file both ways whole"
