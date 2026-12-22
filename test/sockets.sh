#!/bin/bash
# Folders, descriptors and sockets for C programs (user/progs/cnet.c, over user/posix/leanos.c):
# first without the network, which it must be refused, then with `run -net`, against a server
# on the host.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
make -s build/progs/cnet.elf || fail "cnet did not build"
port=$((20000 + RANDOM % 20000))
python3 - $port <<'SRV' &
import socketserver, sys, time
class H(socketserver.StreamRequestHandler):
    def handle(self):
        if self.rfile.readline() == b"hello\n":
            time.sleep(0.3)
            self.wfile.write(b"0123456789" * 20000)
class S(socketserver.ThreadingTCPServer):
    allow_reuse_address = daemon_threads = True
S(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
SRV
server=$!
trap 'kill $server 2>/dev/null; wait $server 2>/dev/null' EXIT
echo "10.0.2.2 $port" > "$T/where.txt"
python3 tools/mksd.py "$T/sd-sockets.img" cnet=build/progs/cnet.elf where.txt="$T/where.txt" >/dev/null || fail "no card"
out=$(python3 - "$T/sd-sockets.img" <<'PY'
import sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
keys = lambda s: [c.encode() for c in s]
term = [mouse("d", *DOCK["Terminal"]), mouse("u", *DOCK["Terminal"])]
steps = [wait_for("usb: network: address"), *term, wait_for("terminal: opened"),
         *keys("run cnet where.txt\r"), wait_for("cnet: exit"), pause(0.3), snap("refused"), b"x", pause(0.5),
         *term, *keys("run -net cnet where.txt\r"), wait_for("cnet: exit", 2), pause(0.3), snap("sockets")]
sys.exit(boot(120, net=True, steps=steps + [b"x", pause(0.3), *term, *keys("ls\r")], until="terminal: ls", sd=sys.argv[1], settle=0.5))
PY
)
status=$?
echo "$out" | grep -E "^(cnet|terminal: run|leanos: slot .*stopped|usb: network)" | sed 's/^/  | /'
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
[ "$(echo "$out" | grep -cx "cnet: exit 0")" = 2 ] || fail "cnet found something wrong"
echo "ok: C programs list folders, share descriptors, and reach the network only when allowed"
