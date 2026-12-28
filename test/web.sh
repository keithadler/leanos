#!/bin/bash
# lynx (third_party/lynx, unchanged), the web browser on the card, and the network by consent.
# From the dock it may use the network, and asks a web server on the host for a page. Started
# with `run lynx`, the USB driver refuses it, and the server hears nothing. Started with
# `run -net lynx`, it loads the page, saves it as text, which `cat` then shows as Lynx laid it
# out (title, heading, list; no script, no style), and follows its first link.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
www=$(mktemp -d)
cat > "$www/index.html" <<'HTML'
<!doctype html><html><head><title>leanos test</title><style>p { color: red }</style></head>
<body><h1>Hello &amp; welcome</h1><p>First the <a href="page2.html">second page</a>, then
<a href="/nowhere">nowhere</a>.</p><script>document.write("never shown")</script>
<ul><li>one</li><li>caf&eacute;</li></ul></body></html>
HTML
printf '<h1>Two</h1><p>You followed the link.</p>\n' > "$www/page2.html"
port=$((20000 + RANDOM % 20000))
(cd "$www" && exec python3 -u -m http.server $port --bind 127.0.0.1 > "$www/log" 2>&1) &
server=$!
trap 'kill $server 2>/dev/null; wait $server 2>/dev/null; rm -rf "$www"' EXIT
# Wait for http.server to bind before starting the guest.
for _ in $(seq 300); do
  grep -q '^Serving HTTP on ' "$www/log" && break
  kill -0 "$server" 2>/dev/null || break
  sleep 0.1
done
grep -q '^Serving HTTP on ' "$www/log" || { cat "$www/log"; fail "HTTP server did not start"; }

out=$(PORT=$port HTTP_LOG="$www/log" python3 - <<'PY'
import os, sys, time
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, pause, snap, DOCK
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [c.encode() for c in s]
url = lambda what: keys(f"ghttp://10.0.2.2:{os.environ['PORT']}/index.html?{what}\r")
quit = lambda n: [*wclick("lynx", 18, 15), wait_for("lynx: window closed", n), *click(*DOCK["Shell"])]
# A loaded host may need more than three seconds to receive the first GET.
def visit_from_dock():
    yield from url("dock")
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        with open(os.environ["HTTP_LOG"]) as log:
            if "GET /index.html?dock " in log.read():
                break
        time.sleep(0.1)
    yield pause(1)

def interactions():
    yield from [wait_for("usb: network: address"),
         *click(*DOCK["Web"]), wait_for("lynx: opened"), pause(2)]
    yield from visit_from_dock()
    yield from [*quit(1), wait_for("sh: opened"),
         *keys("run lynx\r"), wait_for("lynx: opened", 2), pause(1.5), *url("refused"), pause(3), *quit(2),
         *keys("run -net lynx\r"), wait_for("lynx: opened", 3), pause(1.5), *url("allowed"), pause(3), snap("web-page"),
         b"p", pause(1), b"\r", pause(1), b"\x15", *keys("page.txt\r"), pause(3),        # P, "Save to a local file"
         snap("web-saved"), b"\r", pause(2), *quit(3), *keys("cat apps/lynx/page.txt\r")]
sys.exit(boot(95, net=True, steps=interactions(), until="sh: cat apps/lynx/page.txt", settle=0.5))
PY
)
status=$?
echo "$out" > "$T/web.txt"
echo "$out" | grep -E "^(lynx|terminal|usb: network: slot|leanos: slot)" | sed "s/:$port/:PORT/; s/^/  | /"
sed -n 's/.*"\(GET .*\)" \(...\).*/  | the server: \1 \2/p' "$www/log"
[ $status -eq 0 ] || fail "the run did not finish (status $status)"
echo "$out" | grep -q "PANIC" && fail "kernel panicked"
grep -q 'GET /index.html?dock .* 200' "$www/log" || fail "Lynx from the dock did not load the page"
grep -q 'refused' "$www/log" && fail "Lynx reached the network without being allowed"
echo "$out" | grep -qx "usb: network: slot 11 may use the network" || fail "run -net did not allow it"
grep -q 'GET /index.html?allowed .* 200' "$www/log" || fail "Lynx did not load the page"
python3 - "$T/sd-test.img" <<'PY' || fail "the page it saved is not as Lynx should lay it out"
import re, sys
text = open(sys.argv[1], "rb").read()
saved = re.search(rb"Hello & welcome\n\n +First the second page, then nowhere\.\n\s+\* one\n\s+\* cafe\n", text)
assert saved, "not there"
assert b"never shown" not in text and b"color: red" not in text
print("  | on the card: " + repr(saved[0].decode()))
PY
grep -q 'GET /page2.html .* 200' "$www/log" || fail "the first link did not lead to page 2"
echo "ok: Lynx is refused the network until the shell allows it, then shows a page and follows a link; from the dock it may"
