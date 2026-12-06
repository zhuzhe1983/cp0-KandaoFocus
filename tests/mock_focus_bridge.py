#!/usr/bin/env python3
"""Realistic mock ESP32 Kandao Focus Bridge HTTP + MJPEG server for testing and screenshots."""
from __future__ import annotations

import http.server
import io
import json
import math
import socketserver
import sys
import threading
import time

try:
    from PIL import Image, ImageDraw
except ImportError:
    Image = None
    ImageDraw = None


def make_demo_jpeg(pan: float = 0.0, tilt: float = 0.0, seq: int = 1) -> bytes:
    """Render a crisp 640x360 synthetic studio room frame with subtle camera reticle cues."""
    w, h = 640, 360
    if Image is None:
        # Minimal valid 1x1 JPEG fallback if Pillow unavailable
        return bytes.fromhex(
            "ffd8ffe000104a46494600010101004800480000ffdb004300030202030202030303030403030405"
            "0805050404050a070706080c0a0c0c0b0a0b0b0d0e12100d0e110e0b0b1016101113141515150c0f"
            "171816141812141514ffc0000b080001000101011100ffc400140001000000000000000000000000"
            "00000009ffc40014100100000000000000000000000000000000ffda0008010100003f00d2cf20ffd9"
        )
    img = Image.new("RGB", (w, h), (18, 25, 36))
    draw = ImageDraw.Draw(img)

    # Studio wall gradient bands
    for y in range(0, 235, 3):
        t = y / 235.0
        r = int(24 + 28 * t)
        g = int(34 + 38 * t)
        b = int(50 + 48 * t)
        draw.rectangle([0, y, w, y + 3], fill=(r, g, b))

    # Desk surface
    for y in range(235, h, 3):
        t = (y - 235) / (h - 235)
        r = int(58 - 22 * t)
        g = int(46 - 16 * t)
        b = int(38 - 14 * t)
        draw.rectangle([0, y, w, y + 3], fill=(r, g, b))

    ox = int(-pan * 45)
    oy = int(tilt * 25)

    # Back wall framed window with warm sunlight glow
    wx0, wy0 = 75 + ox, 38 + oy
    draw.rectangle([wx0, wy0, wx0 + 170, wy0 + 135], fill=(42, 66, 98), outline=(92, 118, 150), width=4)
    draw.line([wx0 + 85, wy0, wx0 + 85, wy0 + 135], fill=(92, 118, 150), width=3)
    draw.line([wx0, wy0 + 68, wx0 + 170, wy0 + 68], fill=(92, 118, 150), width=3)
    draw.ellipse([wx0 + 108, wy0 + 16, wx0 + 146, wy0 + 54], fill=(250, 206, 120))

    # Monitor on desk
    mx0, my0 = 285 + ox, 98 + oy
    draw.rectangle([mx0, my0, mx0 + 185, my0 + 115], fill=(15, 22, 32), outline=(72, 86, 108), width=4)
    draw.rectangle([mx0 + 10, my0 + 10, mx0 + 175, my0 + 105], fill=(22, 42, 66))
    # Code / telemetry bars inside monitor
    for idx in range(5):
        bw = 60 + ((idx * 37 + seq * 7) % 90)
        col = (66, 184, 255) if idx % 2 == 0 else (76, 209, 134)
        draw.rectangle([mx0 + 20, my0 + 22 + idx * 15, mx0 + 20 + bw, my0 + 30 + idx * 15], fill=col)
    # Monitor stand
    draw.rectangle([mx0 + 78, my0 + 115, mx0 + 107, my0 + 148], fill=(64, 74, 88))
    draw.rectangle([mx0 + 55, my0 + 145, mx0 + 130, my0 + 154], fill=(82, 92, 108))

    # Potted plant on right
    px0, py0 = 515 + ox, 165 + oy
    draw.polygon([(px0, py0 + 35), (px0 + 48, py0 + 35), (px0 + 40, py0 + 82), (px0 + 8, py0 + 82)], fill=(176, 98, 62))
    draw.ellipse([px0 - 12, py0 - 8, px0 + 30, py0 + 38], fill=(48, 146, 86))
    draw.ellipse([px0 + 12, py0 - 18, px0 + 58, py0 + 32], fill=(62, 174, 102))

    # Desk lamp accent
    lx0, ly0 = 150 + ox, 180 + oy
    draw.rectangle([lx0, ly0 + 52, lx0 + 44, ly0 + 62], fill=(75, 84, 96))
    draw.line([(lx0 + 22, ly0 + 52), (lx0 + 44, ly0 + 12)], fill=(110, 120, 134), width=4)
    draw.polygon([(lx0 + 32, ly0 + 6), (lx0 + 64, ly0 + 18), (lx0 + 48, ly0 + 34)], fill=(255, 168, 72))

    # Subtle live subject bounding marker (center)
    cx, cy = w // 2 + ox // 2, 160 + oy // 2
    draw.rectangle([cx - 32, cy - 32, cx + 32, cy + 32], outline=(53, 181, 107), width=2)

    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=82)
    return buf.getvalue()


class BridgeState:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.tracking = False
        self.epoch = 3
        self.selected_mode = 0
        self.pan = 0.0
        self.tilt = 0.0
        self.sequence = 100
        self.moves: list[dict] = []
        self.stops = 0
        self.recovers = 0
        self.reboots = 0
        self.wifi_saved: dict | None = None
        self.modes = [
            {"id": 0, "width": 1280, "height": 720, "fps": 30, "codec": "MJPEG"},
            {"id": 1, "width": 640, "height": 360, "fps": 30, "codec": "MJPEG"},
            {"id": 2, "width": 1920, "height": 1080, "fps": 30, "codec": "MJPEG"},
            {"id": 3, "width": 3840, "height": 2160, "fps": 15, "codec": "MJPEG"},
            {"id": 4, "width": 1920, "height": 1080, "fps": 30, "codec": "H264"},
        ]
        self.controls = [
            {"id": "zoom", "label": "Zoom", "kind": "range", "ready": True, "writable": True, "value": 100, "min": 100, "max": 400, "step": 10, "default": 100},
            {"id": "brightness", "label": "Brightness", "kind": "range", "ready": True, "writable": True, "value": 0, "min": -64, "max": 64, "step": 1, "default": 0},
            {"id": "contrast", "label": "Contrast", "kind": "range", "ready": True, "writable": True, "value": 32, "min": 0, "max": 64, "step": 1, "default": 32},
            {"id": "autofocus", "label": "Auto Focus", "kind": "bool", "ready": True, "writable": True, "value": 1, "min": 0, "max": 1, "step": 1, "default": 1},
            {"id": "focus", "label": "Focus", "kind": "range", "ready": True, "writable": False, "blocked_by": "autofocus", "value": 40, "min": 0, "max": 255, "step": 5, "default": 40},
        ]

    def current_mode(self) -> dict:
        return self.modes[self.selected_mode]

    def next_jpeg(self) -> tuple[int, bytes]:
        with self.lock:
            self.sequence += 1
            seq = self.sequence
            pan, tilt = self.pan, self.tilt
        return seq, make_demo_jpeg(pan, tilt, seq)


STATE = BridgeState()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        pass

    def send_json(self, code: int, payload: dict) -> None:
        data = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def read_json(self) -> dict | None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b""
        if not raw:
            return {}
        return json.loads(raw.decode("utf-8"))

    def do_GET(self) -> None:
        if self.path == "/api/status":
            with STATE.lock:
                m = STATE.current_mode()
                payload = {
                    "ok": True,
                    "camera": {
                        "connected": True,
                        "streaming": True,
                        "control_ready": True,
                        "maintenance": False,
                        "usb_host_port": "stamp_p4_hs",
                        "settings_pending": False,
                        "parameter_probe_enabled": True,
                        "codec": m["codec"],
                        "width": m["width"],
                        "height": m["height"],
                        "fps": m["fps"],
                        "sequence": STATE.sequence,
                        "tracking": STATE.tracking,
                        "last_error": "ESP_OK",
                        "position_feedback": False,
                        "usb": {"detected": True, "timeouts": 0, "recoveries": STATE.recovers, "recovering": False},
                    },
                    "network": {
                        "sta_connected": True,
                        "sta_ssid": "Studio-5G",
                        "sta_ip": "127.0.0.1",
                        "ap_ssid": "Focus-demo01",
                        "ap_ip": "192.168.4.1",
                    },
                    "firmware": {"version": "0.2.15+stamp_p4", "profile": "stamp_p4"},
                    "system": {"uptime_ms": 428000, "internal_free_bytes": 182000, "psram_free_bytes": 24800000},
                    "debug": {"moves": STATE.moves, "stops": STATE.stops, "recovers": STATE.recovers, "wifi": STATE.wifi_saved},
                }
            self.send_json(200, payload)
            return

        if self.path == "/api/camera/options":
            with STATE.lock:
                payload = {
                    "ok": True,
                    "usb_recovering": False,
                    "probe_enabled": True,
                    "epoch": STATE.epoch,
                    "video": {
                        "modes": STATE.modes,
                        "selected": STATE.selected_mode,
                        "requested": STATE.selected_mode,
                        "revision": 1,
                        "error": "ESP_OK",
                        "pending": False,
                    },
                    "controls": STATE.controls,
                    "control_revision": 1,
                    "control_error": "ESP_OK",
                    "control_pending": False,
                }
            self.send_json(200, payload)
            return

        if self.path == "/api/wifi/scan":
            self.send_json(200, {
                "ok": True,
                "networks": [
                    {"ssid": "Studio-5G", "rssi": -46, "auth": "WPA2"},
                    {"ssid": "Lab-Guest", "rssi": -68, "auth": "OPEN"},
                ],
            })
            return

        if self.path == "/snapshot.jpg":
            seq, jpg = STATE.next_jpeg()
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(jpg)))
            self.send_header("X-Frame-Sequence", str(seq))
            self.end_headers()
            self.wfile.write(jpg)
            return

        if self.path == "/stream.mjpg":
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=focusframe")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                for _ in range(120):
                    seq, jpg = STATE.next_jpeg()
                    hdr = (
                        f"--focusframe\r\n"
                        f"Content-Type: image/jpeg\r\n"
                        f"Content-Length: {len(jpg)}\r\n"
                        f"X-Frame-Sequence: {seq}\r\n\r\n"
                    ).encode("ascii")
                    self.wfile.write(hdr)
                    self.wfile.write(jpg)
                    self.wfile.write(b"\r\n")
                    self.wfile.flush()
                    time.sleep(0.12)
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            return

        self.send_json(404, {"ok": False, "error": "Not found"})

    def do_POST(self) -> None:
        if self.path == "/api/stop":
            with STATE.lock:
                STATE.stops += 1
            self.send_json(200, {"ok": True})
            return

        if self.path == "/api/camera/recover":
            if self.headers.get("X-Focus-USB") != "1":
                self.send_json(403, {"ok": False, "error": "X-Focus-USB: 1 required"})
                return
            with STATE.lock:
                STATE.recovers += 1
            self.send_json(200, {"ok": True})
            return

        if self.path == "/api/reboot":
            if self.headers.get("X-Focus-OTA") != "1":
                self.send_json(403, {"ok": False, "error": "X-Focus-OTA: 1 required"})
                return
            with STATE.lock:
                STATE.reboots += 1
            self.send_json(200, {"ok": True})
            return

        body = self.read_json()
        if self.path == "/api/ptz":
            pan = float(body.get("pan", 0))
            tilt = float(body.get("tilt", 0))
            dur = int(body.get("duration_ms", 0))
            if not (abs(pan) <= 1 and abs(tilt) <= 1 and 1 <= dur <= 1000):
                self.send_json(400, {"ok": False, "error": "Invalid PTZ parameters"})
                return
            with STATE.lock:
                if STATE.tracking:
                    self.send_json(503, {"ok": False, "error": "Tracking prevents manual movement"})
                    return
                STATE.pan = max(-1.0, min(1.0, STATE.pan + pan * 0.35))
                STATE.tilt = max(-1.0, min(1.0, STATE.tilt + tilt * 0.35))
                STATE.moves.append({"pan": pan, "tilt": tilt, "duration_ms": dur})
            self.send_json(200, {"ok": True})
            return

        if self.path == "/api/tracking":
            enabled = body.get("enabled")
            if not isinstance(enabled, bool):
                self.send_json(400, {"ok": False, "error": "enabled bool required"})
                return
            with STATE.lock:
                STATE.tracking = enabled
            self.send_json(200, {"ok": True})
            return

        if self.path == "/api/camera/video":
            epoch = body.get("epoch")
            mode = body.get("mode")
            with STATE.lock:
                if epoch != STATE.epoch or not isinstance(mode, int) or not (0 <= mode < len(STATE.modes)):
                    self.send_json(400, {"ok": False, "error": "Invalid epoch or mode"})
                    return
                STATE.selected_mode = mode
            self.send_json(200, {"ok": True})
            return

        if self.path == "/api/camera/control":
            epoch = body.get("epoch")
            cid = body.get("id")
            val = body.get("value")
            with STATE.lock:
                if epoch != STATE.epoch:
                    self.send_json(409, {"ok": False, "error": "Epoch mismatch"})
                    return
                for c in STATE.controls:
                    if c["id"] == cid:
                        if not c["writable"]:
                            self.send_json(503, {"ok": False, "error": "Control is blocked by auto mode"})
                            return
                        c["value"] = int(val)
                        if cid == "autofocus":
                            for fc in STATE.controls:
                                if fc["id"] == "focus":
                                    fc["writable"] = (int(val) == 0)
                                    fc["blocked_by"] = "" if int(val) == 0 else "autofocus"
                        self.send_json(200, {"ok": True})
                        return
            self.send_json(422, {"ok": False, "error": "Unknown control"})
            return

        if self.path == "/api/wifi":
            with STATE.lock:
                STATE.wifi_saved = {"ssid": body.get("ssid", ""), "password_len": len(body.get("password", ""))}
            self.send_json(200, {"ok": True})
            return

        self.send_json(404, {"ok": False, "error": "Not found"})


class ReusableTCPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def main() -> int:
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18821
    srv = ReusableTCPServer(("127.0.0.1", port), Handler)
    print(f"Mock Focus Bridge listening on http://127.0.0.1:{port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
