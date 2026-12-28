#!/usr/bin/env python3
"""Run leanos in a browser.

Serves a page on http://127.0.0.1:8796. "Boot" starts QEMU's Raspberry Pi 4 on this
machine with no window of its own (`-display none`); its screen is published over VNC on a
localhost-only WebSocket and drawn live in the page by noVNC, while the serial console
streams alongside. Keys and mouse on the screen are sent into the Pi's serial line, where
leanos's input driver reads them (the emulated Pi 4 has no USB). QEMU keeps running until
"Stop", the next "Boot", or the page going away.

Each boot runs `make` first, so after a change to the source, refreshing the page is all it
takes to see it; if it does not build, the page says why. --no-build boots what is there.
"""
import hashlib
import http.server
import json
import shutil
import sys
import os
import secrets
import signal
import socketserver
import subprocess
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8796
VNC_DISPLAY = 1           # TCP 5901, localhost only
WS_PORT = 5701            # the WebSocket noVNC connects to
IMAGE = os.path.join(ROOT, "build", "kernel8.img")
SD_IMAGE = os.path.join(ROOT, "build", "sd.img")   # the Pi's SD card; kept, so files survive
# the monitor the emulated Pi has: LEANOS_SCREEN=1920x1080, for one (1024x600 to 1920x1200)
SCREEN_W, SCREEN_H = (int(v) for v in os.environ.get("LEANOS_SCREEN", "1280x720").split("x"))
QEMU = ["qemu-system-aarch64", "-M", "raspi4b", "-display", "none",
        "-vnc", f"127.0.0.1:{VNC_DISPLAY},websocket=127.0.0.1:{WS_PORT}",
        "-serial", "stdio", "-semihosting", "-kernel", IMAGE,
        "-global", f"bcm2835-fb.xres={SCREEN_W}", "-global", f"bcm2835-fb.yres={SCREEN_H}",
        "-drive", f"if=sd,format=raw,file={SD_IMAGE}",
        # a USB network adapter on QEMU's user network: DHCP, the time, and web reach the internet
        "-device", "usb-net,netdev=n0", "-netdev", "user,id=n0"]

lock = threading.Lock()
building = threading.Lock()  # one make at a time
current = {"proc": None, "id": ""}


def build():
    """What `make` said if it failed, or None. Quick when nothing changed."""
    if "--no-build" in sys.argv:
        return None
    jobs = max(1, (os.cpu_count() or 2) // 3)
    r = subprocess.run(["nice", "-n", "10", "make", "-s", f"-j{jobs}"], cwd=ROOT, text=True, errors="replace",
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return None if r.returncode == 0 else r.stdout


def ready_card():
    """The card to boot: the one there, files and all, unless the programs changed. Then a fresh
    one, and the old one is kept beside it (build/sd-old-TIME.img). A line about it, or None."""
    template = os.path.join(ROOT, "build", "sd-desktop.img")
    made_from = SD_IMAGE + ".from"           # the hash of the template it was copied from
    with open(template, "rb") as f:
        now = hashlib.sha256(f.read()).hexdigest()
    try:
        with open(made_from) as f:
            same = f.read() == now
    except OSError:
        same = False
    said = None
    if os.path.exists(SD_IMAGE):
        if same:
            return None
        old = os.path.join(ROOT, "build", time.strftime("sd-old-%Y%m%d-%H%M%S.img"))
        shutil.move(SD_IMAGE, old)
        said = f"the programs changed: a fresh SD card; the old one is build/{os.path.basename(old)}"
    shutil.copyfile(template, SD_IMAGE)
    with open(made_from, "w") as f:
        f.write(now)
    return said


def log(*parts):
    print(time.strftime("%H:%M:%S"), *parts, flush=True)


def stop_qemu(why):
    proc = current["proc"]
    if proc and proc.poll() is None:
        log("stopping QEMU:", why)
    current["proc"] = None
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>leanos</title>
<style>
:root { --bg:#f6f5f1; --panel:#ffffff; --ink:#1d1d1b; --dim:#6b6a64; --line:#dddbd3;
        --kernel:#2f5d8a; --display:#1f6f78; --mallory:#9a5b13; --carol:#7a3f8f; --bad:#b3261e; }
@media (prefers-color-scheme: dark) {
  :root { --bg:#141412; --panel:#1c1c1a; --ink:#e9e7e1; --dim:#9b998f; --line:#33322e;
          --kernel:#8ab4e0; --display:#7fd3dc; --mallory:#e0a95c; --carol:#c99ad8; --bad:#f28b82; }
}
* { box-sizing: border-box; }
body { margin:0; background:var(--bg); color:var(--ink); font: 15px/1.5 -apple-system, system-ui, sans-serif; }
main { max-width: 1400px; margin: 0 auto; padding: 20px 16px 40px; }
h1 { font-size: 20px; margin: 0 0 4px; }
p.sub { margin: 0 0 14px; color: var(--dim); }
.bar { display:flex; gap:10px; align-items:center; margin-bottom:12px; flex-wrap:wrap; }
button { font: inherit; padding: 6px 16px; border-radius: 6px; border: 1px solid var(--line);
         background: var(--panel); color: var(--ink); cursor: pointer; }
button:disabled { opacity: .5; cursor: default; }
#status { color: var(--dim); }
.panes { display: grid; grid-template-columns: minmax(0, 1fr); gap: 16px; align-items: start; }
.viewport { overflow: auto; max-width: %SCREEN_W%px; }
.viewport.native .screen { width: %SCREEN_W%px; height: %SCREEN_H%px; }
.screen { background: #000; outline: 1px solid var(--line); border-radius: 8px; overflow: hidden;
          aspect-ratio: %SCREEN_W% / %SCREEN_H%; position: relative; max-width: %SCREEN_W%px; }
#vnc { position: absolute; inset: 0; }
#input { position: absolute; inset: 0; width: 100%; height: 100%; margin: 0; padding: 0; border: 0;
         resize: none; outline: none; cursor: none; opacity: 0; caret-color: transparent; }
.screen .off { position: absolute; inset: 0; display: grid; place-items: center; color: #9b998f; font-size: 14px; }
.screen .off[hidden] { display: none; }
pre { background: var(--panel); border: 1px solid var(--line); border-radius: 8px; padding: 12px 14px; margin: 0;
      height: 280px; overflow: auto; font: 12.5px/1.55 ui-monospace, SFMono-Regular, Menlo, monospace; white-space: pre-wrap; }
.t { color: var(--dim); user-select: none; }
.kernel { color: var(--kernel); } .display { color: var(--display); }
.mallory { color: var(--mallory); } .carol { color: var(--carol); } .bad { color: var(--bad); font-weight: 600; }
</style></head>
<body><main>
<h1>leanos</h1>
<p class="sub">QEMU's Raspberry Pi 4 running build/kernel8.img on this Mac, with no window of its own.
The screen is live: click it, then type or drag windows. Refresh the page to build and boot the newest leanos.</p>
<div class="bar"><button id="boot">Boot</button><button id="stop" disabled>Stop</button><button id="zoom">Actual size</button><span id="status">Ready</span></div>
<div class="panes">
  <div class="viewport"><div class="screen"><div id="vnc"></div><textarea id="input" aria-label="The Pi's screen: click it to type" autocomplete="off" autocorrect="off" autocapitalize="off" spellcheck="false"></textarea><div class="off" id="off">Not running</div></div></div>
  <pre id="out"></pre>
</div>
</main>
<script type="module">
import RFB from 'https://cdn.jsdelivr.net/npm/@novnc/novnc@1.7.0/core/rfb.js';
const out = document.getElementById('out'), status = document.getElementById('status');
const bootBtn = document.getElementById('boot'), stopBtn = document.getElementById('stop');
const off = document.getElementById('off'), vncEl = document.getElementById('vnc');
let es = null, rfb = null, bootId = '';

function cls(line) {
  if (/PANIC|SHOULD NOT|CHANGED/.test(line)) return 'bad';
  const m = line.match(/^(\w+):/);
  return m ? ({leanos:'kernel', display:'display', mallory:'mallory', carol:'carol'}[m[1]] || '') : '';
}
function connectScreen(tries) {
  if (rfb) { try { rfb.disconnect(); } catch (e) {} rfb = null; }
  const r = new RFB(vncEl, 'ws://127.0.0.1:%WS_PORT%');
  r.scaleViewport = true;
  r.viewOnly = true;       /* input goes over the serial line instead: see below */
  r.addEventListener('connect', () => { off.hidden = true; });
  r.addEventListener('disconnect', () => {
    if (rfb !== r) return;
    rfb = null;
    if (es && tries > 0) setTimeout(() => connectScreen(tries - 1), 300); else off.hidden = false;
  });
  rfb = r;
}
function finish(text) {
  if (es) { es.close(); es = null; }
  if (rfb) { const r = rfb; rfb = null; try { r.disconnect(); } catch (e) {} }
  off.hidden = false; off.textContent = 'Not running';
  bootBtn.disabled = false; stopBtn.disabled = true; status.textContent = text;
}
function boot() {
  if (es) es.close();
  out.textContent = ''; bootBtn.disabled = true; stopBtn.disabled = false;
  status.textContent = 'Booting…'; off.hidden = false; off.textContent = 'Starting…';
  es = new EventSource('/boot');
  es.onmessage = (e) => {
    const d = JSON.parse(e.data);
    if (d.building) { status.textContent = 'Building…'; return; }
    if (d.started) { bootId = d.id; status.textContent = 'Running'; setTimeout(() => connectScreen(20), 200); return; }
    if (d.done) { finish(d.why ? d.why : d.code === 0 ? 'The machine powered itself off' : 'Stopped'); return; }
    const row = document.createElement('div');
    const t = document.createElement('span'); t.className = 't';
    t.textContent = (d.t * 1000).toFixed(0).padStart(5) + ' ms  ';
    const s = document.createElement('span'); s.className = d.bad ? 'bad' : cls(d.line); s.textContent = d.line;
    row.append(t, s); out.append(row); out.scrollTop = out.scrollHeight;
    if (d.line.startsWith('leanos: idle')) status.textContent = 'Running, idle';
  };
  es.onerror = () => finish('Stopped');
}
/* Keys and mouse on the screen become bytes on the Pi's serial line: plain bytes for keys,
   ESC 'm' kind xxx yyy for the mouse (see user/input.c). Sent in order, one request at a time. */
const inputEl = document.getElementById('input');
const viewport = document.querySelector('.viewport'), zoom = document.getElementById('zoom');
zoom.onclick = () => {
  const native = viewport.classList.toggle('native');
  zoom.textContent = native ? 'Fit to window' : 'Actual size';
  viewport.scrollLeft = 0;  // the first window opens at the top left
  inputEl.focus({preventScroll: true});
};
let sendQueue = Promise.resolve();
function sendBytes(str) {
  const id = bootId;
  sendQueue = sendQueue.then(() => fetch('/input?id=' + id, {method: 'POST', body: str}).catch(() => {}));
}
function pad4(n) { return String(Math.max(0, n)).padStart(4, '0'); }
function mouse(kind, e) {
  const r = inputEl.getBoundingClientRect();
  const x = Math.round((e.clientX - r.left) * %SCREEN_W% / r.width), y = Math.round((e.clientY - r.top) * %SCREEN_H% / r.height);
  sendBytes('\x1bM' + kind + pad4(Math.min(%SCREEN_W% - 1, x)) + pad4(Math.min(%SCREEN_H% - 1, y)));
}
let lastMove = 0, pendingMove = null;
inputEl.addEventListener('mousedown', (e) => { inputEl.focus({preventScroll: true}); mouse('d', e); e.preventDefault(); });
inputEl.addEventListener('mouseup', (e) => mouse('u', e));
inputEl.addEventListener('mousemove', (e) => {
  const now = performance.now();
  if (now - lastMove >= 30) { lastMove = now; mouse('v', e); }
  else { clearTimeout(pendingMove); pendingMove = setTimeout(() => { lastMove = performance.now(); mouse('v', e); }, 30); }
});
/* Text arrives through the field's input events, so typing, pasting and input methods all
   work; Enter, Backspace and Tab come from the key events. A line break inside text (pasted
   lines) is a Return too. Ctrl+letter sends its control byte. Ctrl+C and Ctrl+V are copy and paste, and Ctrl+O the next
   window (bytes 3, 22 and 15, as a serial terminal sends them); the host's own paste (Cmd+V
   on a Mac) types its text. */
inputEl.addEventListener('keydown', (e) => {
  /* the arrows, Home, End, Delete (forward), Page Up and Page Down, as a terminal sends them */
  const moves = {ArrowUp: '[A', ArrowDown: '[B', ArrowRight: '[C', ArrowLeft: '[D', Home: '[H', End: '[F',
                 Delete: '[3~', PageUp: '[5~', PageDown: '[6~'};
  const k = e.key.toLowerCase();
  if (e.ctrlKey && !e.metaKey && !e.altKey && !e.shiftKey && /^[a-z]$/.test(k)) {
    sendBytes(String.fromCharCode(k.charCodeAt(0) - 96)); e.preventDefault();
  }
  else if (moves[e.key]) { sendBytes('\x1b' + moves[e.key]); e.preventDefault(); }
  else if (e.key === 'Enter') { sendBytes('\r'); e.preventDefault(); }
  else if (e.key === 'Backspace') { sendBytes('\x7f'); e.preventDefault(); }
  else if (e.key === 'Tab' && !e.ctrlKey && !e.metaKey && !e.altKey) { sendBytes('\t'); e.preventDefault(); }
});
inputEl.addEventListener('input', () => {
  const text = [...inputEl.value].map(c => c === '\n' ? '\r' : c)
    .filter(c => c === '\r' || (c >= ' ' && c.charCodeAt(0) < 127)).join('');
  inputEl.value = '';
  if (text) sendBytes(text);
});
bootBtn.onclick = boot;
stopBtn.onclick = () => { fetch('/stop?id=' + bootId, {method: 'POST'}); finish('Stopped'); };
/* A stop from a page that is going away names its own boot, so it can never stop a newer one. */
window.addEventListener('pagehide', () => { if (bootId) navigator.sendBeacon('/stop?id=' + bootId); });
boot();
</script></body></html>
""".replace("%WS_PORT%", str(WS_PORT)).replace("%SCREEN_W%", str(SCREEN_W)).replace("%SCREEN_H%", str(SCREEN_H))


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/":
            body = PAGE.encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/boot":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.stream_boot()
        else:
            self.send_error(404)

    def boot_id(self):
        """The boot a request names. Boot ids are random, so a page left over from an
        earlier server can never name the current boot."""
        query = self.path.partition("?")[2]
        for part in query.split("&"):
            key, _, value = part.partition("=")
            if key == "id" and value:
                return value
        return None

    def do_POST(self):
        path = self.path.partition("?")[0]
        if path == "/input":
            data = self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
            with lock:
                proc = current["proc"]
                if proc and proc.poll() is None and proc.stdin and self.boot_id() == current["id"]:
                    try:
                        proc.stdin.write(data)
                        proc.stdin.flush()
                    except OSError:
                        pass
            self.send_response(204)
            self.end_headers()
        elif path == "/stop":
            self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
            with lock:
                log("stop request for boot", self.boot_id(), "current", current["id"])
                if self.boot_id() == current["id"]:
                    stop_qemu("the page asked")
            self.send_response(204)
            self.end_headers()
        else:
            self.send_error(404)

    def send_event(self, obj):
        self.wfile.write(b"data: " + json.dumps(obj).encode() + b"\n\n")
        self.wfile.flush()

    def stream_boot(self):
        try:
            self.send_event({"building": True})
            with building:
                failed = build()
            for line in (failed or "").splitlines()[-60:]:
                self.send_event({"t": 0, "line": line, "bad": True})
            if failed is not None:
                self.send_event({"done": True, "code": 1, "why": "It does not build: see below"})
                return
        except (BrokenPipeError, ConnectionResetError):
            return
        with lock:
            stop_qemu("a new boot")
            said = ready_card()
            if said:
                log(said)
            proc = subprocess.Popen(QEMU, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT)
            current["proc"] = proc
            my_id = secrets.token_hex(8)
            current["id"] = my_id
        start = time.monotonic()
        try:
            self.send_event({"started": True, "id": my_id})
            for raw in proc.stdout:
                line = raw.decode(errors="replace").rstrip("\r\n")
                if line:
                    self.send_event({"t": time.monotonic() - start, "line": line})
            self.send_event({"done": True, "code": proc.wait()})
        except (BrokenPipeError, ConnectionResetError) as e:
            log("event stream closed:", repr(e))
        finally:
            with lock:
                if current["proc"] is proc:
                    stop_qemu("its page went away")
                elif proc.poll() is None:
                    proc.kill()


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


if __name__ == "__main__":
    try:
        server = Server(("127.0.0.1", PORT), Handler)
    except OSError as e:
        import errno
        if e.errno != errno.EADDRINUSE:
            raise
        raise SystemExit(f"port {PORT} is in use: leanos is probably running already, so open "
                         f"http://127.0.0.1:{PORT} in a browser (or stop the other serve.py first)")
    print(f"leanos in the browser on http://127.0.0.1:{PORT}", flush=True)
    # Stopped with a signal (as the preview pane stops it), still take QEMU down with it:
    # otherwise the emulator keeps running, and keeps the SD card image open.
    def leave(*_):
        raise SystemExit(0)
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, leave)
    try:
        server.serve_forever()
    finally:
        stop_qemu("?")
