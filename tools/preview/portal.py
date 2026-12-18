#!/usr/bin/env python3
"""The settings page in a browser, with a pretend display behind it (made-up network and place).

  tools/preview/portal.py [port]     http://localhost:8766, read from portal_page.h on every load
  ?setup on the address              as on the setup hotspot, before it has Wi-Fi
"""
import json, re, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qsl

SRC = Path(__file__).resolve().parents[2] / "firmware/flight_display"
FONTS = {"serif": "FONT_SERIF", "sans": "FONT_SANS", "medium": "FONT_SANS_MEDIUM"}
now = int(time.time())
state = {
    "health": {"on": False}, "nets": ["Example Wi-Fi"], "mode": "online", "ssid": "Example Wi-Fi", "ip": "192.168.1.20", "joining": False, "message": "",
    "lat": 47.6205, "lon": -122.3493, "radius": 6, "tz": "PST8PDT,M3.2.0,M11.1.0", "place": "Space Needle, Seattle",
    "prefs": {"clock24": False, "units": 0, "brightDay": 80, "brightNight": 20, "quietMode": 1, "quietStart": 23, "quietEnd": 7, "notable": True},
    "cloudCover": 95, "version": "0.0.0", "host": "flightdisplay",
    "ota": {"phase": "idle", "pct": 0, "pending": False, "latest": "", "message": "Up to date (newest is 0.0.0)", "history": [
        {"at": now - 900, "ver": "0.0.0", "what": "confirmed"}, {"at": now - 930, "ver": "0.0.0", "what": "boot", "why": "restart"},
        {"at": now - 932, "ver": "0.0.0", "what": "installed"}, {"at": now - 90000, "ver": "0.0.0", "what": "boot", "why": "power on"}]},
}
names = ["Example Wi-Fi", "Neighbour 5G", "Cafe Guest", "A Rather Long Network Name 12345", "Printer Setup", "Upstairs", "Garage", "Blue House", "Linksys", "Flat 4"]
networks = [{"ssid": n, "rssi": -40 - 4 * i, "open": n == "Cafe Guest"} for i, n in enumerate(names)]
scan_at = 0


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass

    def out(self, body, kind="application/json"):
        if not isinstance(body, bytes): body = json.dumps(body).encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        global scan_at
        path, _, query = self.path.partition("?")
        if path == "/":
            if query == "setup": state.update(mode="setup", ssid="", ip="192.168.4.1", place="Seattle")
            elif query == "online": state.update(mode="online", ssid="Example Wi-Fi", ip="192.168.1.20", message="", place="Space Needle, Seattle")
            self.out(re.search(r'R"HTML\((.*)\)HTML"', (SRC / "portal_page.h").read_text(), re.S)[1].encode(), "text/html")
        elif path.startswith("/f/"):
            m = re.search(FONTS[path[3:].split(".")[0]] + r"\[\d+\] PROGMEM = \{(.*?)\}", (SRC / "portal_fonts.h").read_text(), re.S)
            self.out(bytes(int(n) for n in re.findall(r"\d+", m[1])), "font/woff2")
        elif path == "/api/state": self.out(state)
        elif path == "/api/scan":
            if time.time() - scan_at > 30: scan_at = time.time()
            self.out({"scanning": True} if time.time() - scan_at < 1.5 else {"scanning": False, "networks": networks})
        else: self.send_error(404)

    def do_POST(self):
        form = dict(parse_qsl(self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode(), keep_blank_values=True))
        print(self.path, {k: "*" * len(v) if k in ("pass", "url") else v for k, v in form.items()}, flush=True)
        if self.path == "/api/settings":
            state.update(lat=float(form["lat"]), lon=float(form["lon"]), radius=int(form["radius"]), tz=form["tz"], place=form["place"])
        elif self.path == "/api/prefs":
            state["prefs"] = {k: bool(int(v)) if k in ("clock24", "notable") else int(v) for k, v in form.items()}
        elif self.path == "/api/wifi/forget": state["nets"] = [n for n in state["nets"] if n != form["ssid"]]
        elif self.path == "/api/health":
            state["health"] = {"on": True, "host": form["url"][8:].split("/")[0], "at": int(time.time()), "ok": True} if form.get("url") else {"on": False}
        elif self.path == "/api/wifi" and form.get("later"): state["nets"] = [n for n in state["nets"] if n != form["ssid"]] + [form["ssid"]]
        elif self.path == "/api/wifi":
            bad = form["pass"] == "wrongpass"
            state.update(message="Couldn't join. Check the password." if bad else "Connected", **({} if bad else {"mode": "online", "ssid": form["ssid"], "nets": [form["ssid"]] + [n for n in state["nets"] if n != form["ssid"]]}))
        self.out({"ok": True})


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8766
print(f"http://localhost:{port}", flush=True)
ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
