#!/usr/bin/env python3
"""Serve the measurement page and collect a monotonic-clock JSONL log."""

import argparse
import hashlib
import json
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import secrets
import socket
import threading
import time
from urllib.parse import urlsplit


HERE = Path(__file__).resolve().parent
SLOT_MS = 1000
DITHER_MS = 40
DITHER_LEVELS = 8
EVENTS = {"start", "stop", "pause", "resume", "reconnect", "clock", "visibility",
          "late", "noise", "audio-state", "join"}
FILES = {
    "/": (HERE / "index.html", "text/html; charset=utf-8"),
    "/page.js": (HERE / "page.js", "text/javascript; charset=utf-8"),
    "/clock.js": (HERE.parents[1] / "core/resources/web/sync/clock.js",
                  "text/javascript; charset=utf-8"),
}


def target_ms(schedule, slot):
    code = hashlib.blake2s(f"{schedule['seed']}:{slot}".encode(), digest_size=1).digest()[0]
    dither = code % schedule["ditherLevels"] * schedule["ditherMs"]
    return schedule["epoch"] + slot * schedule["slotMs"] + dither


class Session:
    def __init__(self, count, log):
        self.origin = time.monotonic_ns()
        self.schedule = {
            "devices": count, "epoch": 0, "slotMs": SLOT_MS,
            "ditherMs": DITHER_MS, "ditherLevels": DITHER_LEVELS, "seed": secrets.token_hex(8),
        }
        self.log = log
        self.lock = threading.Lock()
        self.clients = {}
        self.record("schedule", **self.schedule, version=1)

    def now(self):
        return (time.monotonic_ns() - self.origin) / 1e6

    def record(self, event, **data):
        with self.lock:
            print(json.dumps({"event": event, "serverTime": self.now(), **data},
                             allow_nan=False), file=self.log, flush=True)

    def assign(self, token):
        with self.lock:
            if token in self.clients:
                return self.clients[token]
            if len(self.clients) >= self.schedule["devices"]:
                return None
            device = len(self.clients) + 1
            self.clients[token] = device
        self.record("join", device=device)
        return device

    def slots(self, device, now):
        count = self.schedule["devices"]
        slot = int(now // SLOT_MS)
        first = slot + (device - 1 - slot) % count
        return [[slot, target_ms(self.schedule, slot)]
                for slot in range(first, first + 30, count)]


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def setup(self):
        self.request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        super().setup()

    def log_message(self, *_):
        pass

    def reply(self, status, body, content_type):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def json(self, data, status=HTTPStatus.OK):
        self.reply(status, json.dumps(data).encode(), "application/json")

    def do_GET(self):
        received = self.server.session.now()
        path = urlsplit(self.path).path
        if path == "/time":
            self.json({"serverReceive": received, "serverSend": self.server.session.now()})
        elif path in FILES:
            source, mime = FILES[path]
            self.reply(HTTPStatus.OK, source.read_bytes(), mime)
        else:
            self.reply(HTTPStatus.NOT_FOUND, b"", "text/plain")

    def do_POST(self):
        session = self.server.session
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 0 < size <= 8192:
                raise ValueError("Invalid request size")
            data = json.loads(self.rfile.read(size))
            if not isinstance(data, dict):
                raise ValueError("Invalid request body")
            token = data.get("token")
            if not isinstance(token, str) or not 1 <= len(token) <= 100:
                raise ValueError("Invalid page token")

            if self.path == "/join":
                device = session.assign(token)
                if device is None:
                    self.json({"error": "All device slots are reserved. Restart the server for a new run."},
                              HTTPStatus.CONFLICT)
                else:
                    self.json({"device": device, "devices": session.schedule["devices"],
                               "slots": session.slots(device, session.now())})
                return

            with session.lock:
                device = session.clients.get(token)
            if device is None:
                raise ValueError("Unknown page")
            if self.path == "/slots":
                self.json({"slots": session.slots(device, session.now())})
                return
            if self.path == "/event" and data.get("event") in EVENTS - {"join"}:
                details = data.get("details", {})
                if not isinstance(details, dict):
                    raise ValueError("Invalid event details")
                session.record(data["event"], device=device, details=details)
                self.json({})
                return
            self.json({"error": "Unknown endpoint"}, HTTPStatus.NOT_FOUND)
        except (ValueError, TypeError) as error:
            self.close_connection = True
            self.json({"error": str(error)}, HTTPStatus.BAD_REQUEST)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--devices", type=int, choices=range(2, 17), default=2,
                        metavar="2..16")
    parser.add_argument("--log", type=Path, required=True)
    args = parser.parse_args()
    try:
        with ThreadingHTTPServer((args.bind, args.port), Handler) as server:
            with args.log.open("x", encoding="utf-8") as log:
                server.session = Session(args.devices, log)
                print(f"Listening on port {server.server_port} for {args.devices} devices. "
                      f"Log: {args.log}", flush=True)
                server.serve_forever()
    except KeyboardInterrupt:
        pass
    except OSError as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
