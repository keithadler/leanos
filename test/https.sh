#!/bin/bash
# https in web (user/tls.h), against servers on the host whose certificates come from a root
# this test makes: a web is built that trusts that root and nothing else. It opens a page over
# TLS whose chain has an intermediate, by elliptic curve and by RSA, in chunks and in one long
# piece, and follows a redirect from http. And it refuses, with nothing of the page shown: a
# certificate for another name, one out of date, one from a root nobody trusts, one from an
# impostor with the trusted root's very name, one the intermediate did not sign, a server that
# speaks only TLS 1.3, a redirect that leaves https, a page cut off, and a roots file with one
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

make -s WEB_ROOTS="$T/root.pem" WEB_DIR="$T/web" "$T/web/web.elf" > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; fail "web did not build"; }
python3 - "$T/web" <<'PY'
import sys
b = bytearray(open(sys.argv[1] + "/roots.bin", "rb").read())
b[-20] ^= 1
open(sys.argv[1] + "/bad.bin", "wb").write(b)
PY
for r in roots bad; do
  python3 tools/mksd.py "$T/$r.img" web="$T/web/web.elf" apps/web/roots.bin="$T/web/$r.bin" > /dev/null || fail "no card"
done

cat > "$T/server.py" <<'PY'
import http.server, socket, ssl, struct, sys, threading, time
T, P = sys.argv[1], int(sys.argv[2])
LONG = b"<title>long</title>" + b"<p>All of this came over TLS, a line at a time.</p>\n" * 1500 + b"<a href=/end>end</a>"

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def do_GET(self):
        to = {"/go": f"https://10.0.2.2:{P}/ok", "/down": f"http://10.0.2.2:{P + 9}/secret"}.get(self.path)
        self.close_connection = True
        if to:
            self.send_response(302)
            self.send_header("Location", to)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        if self.path == "/chunks":
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for part in (b"<title>chu", b"nks</title><p>one <a hr", b"ef='/x'>two</a>"):
                self.wfile.write(b"%x;x=y\r\n%s\r\n" % (len(part), part))
                self.wfile.flush()
                time.sleep(0.05)
            self.wfile.write(b"0\r\n\r\n")
            return
        body = LONG if self.path == "/long" else b"<title>secret page</title><a href=/x>x</a>"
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
    s.tls = None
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
for _ in $(seq 50); do grep -q ready "$T/server.log" && break; sleep 0.1; done
grep -q ready "$T/server.log" || { cat "$T/server.log"; fail "the servers did not start"; }

# both cards at once: the good one, and the one whose roots file was changed
run() {
  P=$P CARD="$T/$1.img" PAGES="$2" python3 - > "$T/$1.txt" <<'PY'
import os, sys
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, DOCK
click = lambda x, y: [mouse("d", x, y), mouse("u", x, y)]
keys = lambda s: [c.encode() for c in s]
P = int(os.environ["P"])
steps = [wait_for("usb: network: address"), *click(*DOCK["Terminal"]), wait_for("terminal: opened"),
         *keys(f"ntp 10.0.2.2:{P}\r"), wait_for("terminal: ntp"),
         *keys("run -net web\r"), wait_for("web: opened")]
pages = os.environ["PAGES"].split()
for i, page in enumerate(pages):
    port, path = page.split("/")
    if path == "BACK":                  # from the long page to the one before it
        steps += [b"\x7f", wait_for("web: done", i + 1)]
        continue
    scheme = "http" if port == "9" else "https"
    steps += [*keys(f"{scheme}://10.0.2.2:{P + int(port)}/{path}\r"), wait_for("web: done", i + 1)]
sys.exit(boot(150, net=True, sd=os.environ["CARD"], steps=steps, until="web: https://10.0.2.2:%d/end ->" % P, settle=0.5))
PY
}
run bad "0/ok 0/end" & bad=$!
run roots "0/ok 1/ok 8/ok 0/chunks 0/long 0/BACK 9/go 2/ok 3/ok 4/ok 5/ok 6/ok 7/ok 0/down 0/cut 0/ok 0/end" & good=$!
wait $good; g=$?
wait $bad; b=$?
grep -h "^web: h" "$T/roots.txt" "$T/bad.txt" | sed "s/^/  | /"
[ $g -eq 0 ] || { tail -5 "$T/roots.txt"; fail "the run did not finish"; }
[ $b -eq 0 ] || { tail -5 "$T/bad.txt"; fail "the run with the changed roots did not finish"; }
grep -q PANIC "$T/roots.txt" "$T/bad.txt" && fail "kernel panicked"
want() { grep -qE "^web: https?://10.0.2.2:$((P + $1))/$2 -> $3" "$T/roots.txt" || fail "$4"; }
want 0 ok "42 bytes, HTTP 200, 1 links, .*: secret page$" "a page over https (elliptic curve, intermediate) did not load"
want 1 ok "42 bytes, HTTP 200" "a page over https (RSA) did not load"
want 8 ok "42 bytes, HTTP 200" "a page over https (AES-GCM) did not load"
want 0 chunks "[0-9]+ bytes, HTTP 200, 1 links, .*: chunks$" "a page in chunks did not load"
want 0 long "[0-9]+ bytes, HTTP 200, .*: long$" "a long page did not load"
[ "$(grep -c "/chunks -> .*: chunks$" "$T/roots.txt")" = 2 ] || fail "Backspace did not go back"
want 9 go "sent on$" "the redirect to https was not followed"
want 2 ok "NOT SAFE: this server's certificate is for another name" "a certificate for another name was not refused"
want 3 ok "NOT SAFE: the server's certificate is out of date" "an expired certificate was not refused"
want 4 ok "NOT SAFE: nobody trusted vouches" "an unknown root was not refused"
want 5 ok "NOT SAFE:" "an impostor with the root's name was not refused"
want 6 ok "NOT SAFE:" "a certificate the intermediate did not sign was not refused"
want 7 ok "the server does not speak TLS 1.2" "a TLS 1.3 server was not explained"
want 0 down "NOT SAFE: it sends us on to a page without https" "a redirect out of https was not refused"
grep -q "10.0.2.2:$((P + 9))/secret" "$T/roots.txt" && fail "web followed a redirect out of https"
want 0 cut "[0-9]+ bytes, HTTP 200" "a page cut short did not show what came"
[ "$(grep -cE "^web: https://10.0.2.2:$P/ok -> 42 bytes" "$T/roots.txt")" -ge 3 ] || fail "https did not go on working after the refusals"
grep -qE "/ok -> the list of root certificates .* was changed" "$T/bad.txt" || fail "a changed roots file was not refused"
echo "ok: web opens https pages whose certificates hold, follows redirects, and refuses wrong names, dates, roots and signatures"
