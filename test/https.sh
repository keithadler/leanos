#!/bin/bash
# https in Lynx (user/posix/tls.c), against servers on the host whose certificates come from a root
# this test makes: a Lynx is built that trusts that root and nothing else. It opens a page over
# TLS whose chain has an intermediate, by elliptic curve and by RSA, in chunks and in one long
# piece, and follows a redirect from http. And it refuses, before it asks for the page: a
# certificate for another name, one out of date, one from a root nobody trusts, one from an
# impostor with the trusted root's very name, one the intermediate did not sign, a server that
# speaks only TLS 1.3, and a roots file with one
# byte changed. The clock comes from a time server here, eleven days ahead, so that a
# certificate good for ten days is out of date.
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build}/https
rm -rf "$T"
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }
SSL=${OPENSSL:-openssl}
P=$(python3 -c 'import random; print(random.randrange(20000, 45000))')

# name, key type, subject, extensions, signer ("" for itself), days
cert() {
  if [ "$2" = rsa ]; then $SSL genrsa -out "$T/$1.key" 2048
  else $SSL ecparam -name "$2" -genkey -noout -out "$T/$1.key"; fi || return 1
  $SSL req -new -key "$T/$1.key" -subj "$3" -out "$T/$1.csr" || return 1
  printf '%b' "$4" > "$T/$1.ext"
  if [ -n "$5" ]; then
    $SSL x509 -req -in "$T/$1.csr" -CA "$T/$5.pem" -CAkey "$T/$5.key" -set_serial "0x$(openssl rand -hex 8)" \
      -days "$6" -sha256 -extfile "$T/$1.ext" -out "$T/$1.pem"
  else
    $SSL x509 -req -in "$T/$1.csr" -signkey "$T/$1.key" -days "$6" -sha256 -extfile "$T/$1.ext" -out "$T/$1.pem"
  fi
}
CA='basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n'
HOST='basicConstraints=CA:FALSE\nsubjectAltName=DNS:10.0.2.2\n'
{
  cert root rsa "/O=leanos test/CN=Root" "$CA" "" 365 &&
  cert impostor rsa "/O=leanos test/CN=Root" "$CA" "" 365 &&
  cert unknown prime256v1 "/O=somebody/CN=Nobody" "$CA" "" 365 &&
  cert mid secp384r1 "/O=leanos test/CN=Intermediate" "$CA" root 365 &&
  cert midfake secp384r1 "/O=leanos test/CN=Intermediate" "$CA" impostor 365 &&
  cert ec prime256v1 "/CN=ec" "$HOST" mid 365 &&
  cert rsa rsa "/CN=rsa" "$HOST" root 365 &&
  cert name prime256v1 "/CN=10.0.2.2" 'basicConstraints=CA:FALSE\nsubjectAltName=DNS:example.com\n' mid 365 &&
  cert old prime256v1 "/CN=old" "$HOST" mid 10 &&
  cert nobody prime256v1 "/CN=nobody" "$HOST" unknown 365 &&
  cert faked prime256v1 "/CN=faked" "$HOST" impostor 365 &&
  cert unsigned prime256v1 "/CN=unsigned" "$HOST" midfake 365
} > "$T/openssl.log" 2>&1 || { tail -5 "$T/openssl.log"; fail "could not make the certificates"; }
for c in ec name old; do cat "$T/$c.pem" "$T/mid.pem" > "$T/$c.chain"; done
cat "$T/rsa.pem" > "$T/rsa.chain"
cat "$T/nobody.pem" "$T/unknown.pem" > "$T/nobody.chain"
cat "$T/faked.pem" "$T/impostor.pem" > "$T/faked.chain"
cat "$T/unsigned.pem" "$T/mid.pem" > "$T/unsigned.chain"     # its real issuer has the same name

make -s ROOTS="$T/root.pem" LYNX_DIR="$T/lynx" "$T/lynx/lynx.elf" > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; fail "lynx did not build"; }
python3 - "$T/lynx" <<'PY'
import sys
b = bytearray(open(sys.argv[1] + "/roots.bin", "rb").read())
b[-20] ^= 1
open(sys.argv[1] + "/bad.bin", "wb").write(b)
PY
(cat user/posix/lynx/lynx.cfg; echo ALERTSECS:1; echo MESSAGESECS:0; echo INFOSECS:0) > "$T/lynx.cfg"
for r in roots bad; do
  python3 test/mkcard.py "$T/$r.img" lynx="$T/lynx/lynx.elf" apps/lynx/roots.bin="$T/lynx/$r.bin" apps/lynx/lynx.cfg="$T/lynx.cfg" \
    apps/lynx/start.html=user/posix/lynx/start.html > /dev/null || fail "no card"
done

cat > "$T/server.py" <<'PY'
import http.server, socket, ssl, struct, sys, threading, time
T, P = sys.argv[1], int(sys.argv[2])
LONG = b"<title>long</title><a href=/long-link>first</a>" + b"<p>All of this came over TLS, a line at a time.</p>\n" * 1500

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def do_GET(self):
        print(f"asked {self.server.name}{self.path}", flush=True)
        to = {"/go": f"https://10.0.2.2:{P}/went"}.get(self.path)
        self.close_connection = True
        if to:
            self.send_response(302)
            self.send_header("Location", to)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        if self.path == "/chunks":
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for part in (b"<title>chu", b"nks</title><p>one <a hr", b"ef='/chunked'>two</a>"):
                self.wfile.write(b"%x;x=y\r\n%s\r\n" % (len(part), part))
                self.wfile.flush()
                time.sleep(0.05)
            self.wfile.write(b"0\r\n\r\n")
            return
        body = LONG if self.path == "/long" else b"<title>secret page</title><a href={self.path}-link>x</a>".replace(b"{self.path}", self.path.encode())
        self.send_header("Content-Length", str(len(body) + (500 if self.path == "/cut" else 0)))
        self.end_headers()
        self.wfile.write(body)

class S(http.server.ThreadingHTTPServer):
    daemon_threads = True
    def handle_error(self, *a): pass
    def finish_request(self, request, addr):
        if self.tls: request = self.tls.wrap_socket(request, server_side=True)
        self.RequestHandlerClass(request, addr, self)
        if self.tls:
            try: request.unwrap()
            except (OSError, ValueError): pass

for i, name in enumerate(["ec", "rsa", "name", "old", "nobody", "faked", "unsigned", "only13", "aes", "http"]):
    s = S(("127.0.0.1", P + i), H)
    s.tls, s.name = None, name
    if name != "http":
        c = "ec" if name in ("only13", "aes") else name
        s.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        s.tls.load_cert_chain(f"{T}/{c}.chain", f"{T}/{c}.key")
        if name == "only13": s.tls.minimum_version = ssl.TLSVersion.TLSv1_3
        if name == "aes": s.tls.set_ciphers("ECDHE-ECDSA-AES256-GCM-SHA384")
    threading.Thread(target=s.serve_forever, daemon=True).start()
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.bind(("127.0.0.1", P))
print("ready", flush=True)
while True:
    q, a = u.recvfrom(512)
    if len(q) >= 48 and q[0] & 7 == 3:
        now = int(time.time()) + 11 * 86400 + 2208988800
        u.sendto(bytes([0x24, 2, 6, 0xec]) + bytes(20) + q[40:48] + struct.pack(">IIII", now, 0, now, 0), a)
PY
python3 "$T/server.py" "$T" "$P" > "$T/server.log" 2>&1 &
server=$!
trap 'kill $server 2>/dev/null; wait $server 2>/dev/null' EXIT
for _ in $(seq 300); do
  grep -q ready "$T/server.log" && break
  kill -0 "$server" 2>/dev/null || break
  sleep 0.1
done
grep -q ready "$T/server.log" || { cat "$T/server.log"; fail "the servers did not start"; }

# Three at once: the good card's pages that load, the ones that do not, and the card whose roots
# file was changed. A page that loads shows its first link, followed by Enter: the server hears
# of it only if Lynx read the page over https and laid it out.
run() {
  P=$P CARD="$T/$1.img" OUT="$2" PAGES="$3" python3 - > "$T/$2.txt" <<'PY'
import os, shutil, sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, pause, snap, DOCK
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [c.encode() for c in s]
P = int(os.environ["P"])
card = os.environ["CARD"].replace(".img", "-" + os.environ["OUT"] + ".img")
shutil.copy(os.environ["CARD"], card)
steps = [wait_for("usb: network: address"), *click(*DOCK["Shell"]), wait_for("sh: opened"),
         *keys(f"ntp 10.0.2.2:{P}\r"), wait_for("sh: ntp"),
         *keys("run -net lynx\r"), wait_for("lynx: opened"), pause(2)]
# A page is there once Lynx says it is done with the connection; one refused, once it says why.
done = bad = 0
def loaded(path, port):
    global done, bad
    if port in "234567" or path == "changed":
        bad += 1
        return [wait_for("lynx: https: 10.0.2.2:", bad), pause(2.5)]
    done += 1
    return [wait_for("lynx: https: done", done), pause(1)]
for page in os.environ["PAGES"].split():
    follow = page.endswith("+")
    port, path = page.rstrip("+").split("/")
    scheme = "http" if port == "9" else "https"
    steps += [*keys(f"g{scheme}://10.0.2.2:{P + int(port)}/{path}\r"), *loaded(path, port)]
    if follow:
        steps += [b"\r", *loaded("", port)]
    if path == "cut": steps += [snap("cut")]
sys.exit(boot(150, net=True, sd=card, steps=[*steps, b"q", b"y"], until="lynx: exit", settle=0.5))
PY
}
run roots loads "0/ok+ 1/ok+ 8/ok 0/chunks+ 0/long+ 9/go+" & a=$!
run roots refuses "2/ok 3/ok 4/ok 5/ok 6/ok 7/ok 0/after+ 0/cut" & b=$!
run bad changed "0/changed" & c=$!
wait $a; a=$?; wait $b; b=$?; wait $c; c=$?
sed -n '/https: done/d; s/^lynx: https: /  | /p' "$T/loads.txt" "$T/refuses.txt" "$T/changed.txt" | sed "s/10.0.2.2:/port /"
sed 's/^/  | the servers: /' "$T/server.log" | grep asked
for r in "$a loads" "$b refuses" "$c changed"; do
  [ "${r% *}" = 0 ] || { tail -5 "$T/${r#* }.txt"; fail "the run \"${r#* }\" did not finish"; }
done
grep -q PANIC "$T/loads.txt" "$T/refuses.txt" "$T/changed.txt" && fail "kernel panicked"
asked() { grep -qx "asked $1" "$T/server.log" || fail "$2"; }
asked ec/ok-link "a page over https (elliptic curve, intermediate) did not load"
asked rsa/ok-link "a page over https (RSA) did not load"
asked aes/ok "a page over https (AES-GCM) did not load"
asked ec/chunked "a page in chunks did not load"
asked ec/long-link "a long page did not load"
asked ec/went-link "the redirect to https was not followed"
refused() {
  grep -qF "lynx: https: 10.0.2.2:$((P + $1)): $2" "$T/refuses.txt" || fail "$4"
  grep -q "^asked $3/" "$T/server.log" && fail "$4: Lynx asked it for the page"
}
refused 2 "NOT SAFE: this server's certificate is for another name" name "a certificate for another name was not refused"
refused 3 "NOT SAFE: the server's certificate is out of date" old "an expired certificate was not refused"
refused 4 "NOT SAFE: nobody trusted vouches" nobody "an unknown root was not refused"
refused 5 "NOT SAFE:" faked "an impostor with the root's name was not refused"
refused 6 "NOT SAFE:" unsigned "a certificate the intermediate did not sign was not refused"
refused 7 "the server does not speak TLS 1.2" only13 "a TLS 1.3 server was not explained"
asked ec/after-link "https did not go on working after the refusals"
asked ec/cut "a page cut short was not asked for"
grep -q "list of root certificates .* was changed" "$T/changed.txt" || fail "a changed roots file was not refused"
grep -q "^asked ec/changed" "$T/server.log" && fail "a page was asked for with a changed roots file"
echo "ok: Lynx opens https pages whose certificates hold, follows a redirect, and refuses wrong names, dates, roots and signatures"
