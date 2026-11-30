"""Serve one local debug preview and relay the page's worker events to the IDE."""
from functools import partial
from http.server import ThreadingHTTPServer
import json
from pathlib import Path
import secrets
import threading
import time

from web_game import PreviewHandler


class DebugPreview:
    def __init__(self, product, isolated, session):
        self.product = product
        self.session = session
        self.lock = threading.Lock()
        self.token = None
        self.commands = []
        self.ping = float("-inf")
        self.closing = threading.Event()
        self.disconnected = threading.Event()
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), partial(DebugHandler, preview=self,
                                          directory=str(product.parent), isolated=isolated))
        self.origin = f"http://127.0.0.1:{self.server.server_port}"

    def send(self, command):
        with self.lock:
            if self.token:
                self.commands.append(command)

    def page(self):
        with self.session.lock:
            for key in list(self.session.workers):
                self.session.receive({"kind": "exited", "worker": key})
            with self.lock:
                self.token = secrets.token_urlsafe(32)
                self.commands.clear()
                # Encode '<' to keep source paths from ending the inline script.
                seed = json.dumps(self.session.seed()).replace("<", "\\u003c")
                script = Path(__file__).with_suffix(".js").read_text()
                script = script.replace("SESSION_TOKEN", json.dumps(self.token)).replace("INITIAL_BREAKPOINTS", seed)
        html = self.product.read_text()
        marker = html.lower().find("<head>")
        if marker < 0:
            raise ValueError("The Godot HTML template needs a <head> element.")
        position = marker + len("<head>")
        return (html[:position] + "<script>" + script + "</script>" + html[position:]).encode()

    def exchange(self, token, events):
        with self.session.lock:
            with self.lock:
                if not self.token or not secrets.compare_digest(token, self.token):
                    raise PermissionError()
                pending, self.commands = self.commands, []
                if self.closing.is_set():
                    pending.append({"kind": "disconnect"})
                    self.disconnected.set()
                elif time.monotonic() - self.ping >= 2:
                    pending.append({"kind": "ping"})
                    self.ping = time.monotonic()
            for event in events:
                self.session.receive(event)
        return pending

    def close(self):
        self.closing.set()
        if self.token:
            self.disconnected.wait(timeout=0.5)
        self.server.shutdown()
        self.server.server_close()


class DebugHandler(PreviewHandler):
    def __init__(self, *args, preview, **kwargs):
        self.preview = preview
        super().__init__(*args, **kwargs)

    def local_origin(self):
        return "http://" + self.headers.get("Host", "") == self.preview.origin

    def payload(self, data, mime):
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if not self.local_origin():
            self.send_error(403)
        elif self.path.partition("?")[0] in ("/", "/" + self.preview.product.name):
            self.payload(self.preview.page(), "text/html; charset=utf-8")
        else:
            super().do_GET()

    def do_POST(self):
        if (not self.local_origin() or self.headers.get("Origin") != self.preview.origin or
                self.path != "/__kas3_worker_debug"):
            self.send_error(403)
            return
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if size < 1 or size > 4 * 1024 * 1024:
                raise ValueError()
            events = json.loads(self.rfile.read(size))
            if not isinstance(events, list) or not all(isinstance(e, dict) for e in events):
                raise ValueError()
            result = self.preview.exchange(self.headers.get("X-Kumikae-Session", ""), events)
        except PermissionError:
            self.send_error(403)
        except (ValueError, TypeError):
            self.send_error(400)
        else:
            self.payload(json.dumps(result).encode(), "application/json")
