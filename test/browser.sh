#!/bin/bash
# Exercise the shipping graphical browser in the guest. Only the HTTP fixture
# runs on the host. Follow a link with the mouse and check both history buttons.
set -eu
cd "$(dirname "$0")/.."
T=$(printenv LEANOS_TEST_DIR || echo build)
mkdir -p "$T"
cp build/sd-desktop.img "$T/browser.img"
python3 - "$T/browser.img" <<'PY'
import http.server, sys, threading
sys.path.insert(0, "test")
from run import boot, mouse, wait_for, wclick, pause, snap, DOCK, TITLE_H

seen = []
class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        seen.append(self.path)
        if self.path == "/go":
            self.send_response(302)
            self.send_header("Location", "/docs/start")
            self.end_headers()
            return
        mime = "text/html"
        if self.path == "/docs/start":
            data = (b'<html><head><title>Field notes</title></head><body>'
                    b'<a href="../next">Read the next page</a>'
                    b'<h1>Field notes &amp; observations</h1>'
                    b'<p>Rendered inside the LeanOS user process.</p>'
                    b'<script>ignored()</script><img src="/globe.png" alt="Globe"></body></html>')
        elif self.path == "/globe.png":
            data = open("assets/icons/web.png","rb").read()
            mime = "image/png"
        elif self.path == "/next":
            data = b"<h1>Second page</h1>" + b"<p>Scroll down to see more.</p>" * 22
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type",mime)
        self.send_header("Content-Length",str(len(data)))
        self.end_headers()
        self.wfile.write(data)

with http.server.HTTPServer(("127.0.0.1",0),Site) as server:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    url = f"http://10.0.2.2:{server.server_port}/go"
    def click(x,y):
        return wclick("web",x,TITLE_H+y)
    steps = [wait_for("usb: network: address"), mouse("d",*DOCK["Web"]),mouse("u",*DOCK["Web"]),
             wait_for("web: opened"),pause(.5),snap("home"),
             *click(205,22),url.encode(),b"\r",wait_for("web: rendered HTTP "),pause(.5),snap("page"),
             *click(49,80),wait_for("web: rendered HTTP ",2),b"\x1b[6~",pause(.6),snap("next"),
             *click(19,20),wait_for("web: rendered HTTP ",3),pause(.5),
             *click(46,23),wait_for("web: rendered HTTP ",4),pause(.4),*wclick("web",18,15)]
    result = boot(100,steps=steps,net=True,sd=sys.argv[1],until="web: closed",settle=.5)
    assert not result, result
    assert seen == ["/go","/docs/start","/globe.png","/next","/docs/start","/globe.png","/next"], seen
PY
grep -q '^web: image decoded' "$T/serial.txt"
echo "ok: Web opened from the dock, followed a redirect, decoded PNG and navigated via mouse and history"
