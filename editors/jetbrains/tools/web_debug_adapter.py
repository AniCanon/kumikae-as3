"""Local stdio DAP adapter for a Kumikae Web run configuration."""
import argparse
import json
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import threading
import webbrowser

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from web_debug_preview import DebugPreview
from web_debug_session import WebSession


class Adapter:
    def __init__(self, args):
        self.args = args
        self.writer = threading.Lock()
        self.seq = 0
        self.preview = None
        self.process = None
        self.job = None
        self.state = threading.Lock()
        self.stopping = threading.Event()
        self.configured = self.launched = False
        self.session = WebSession(args.project, self.event, self.send)

    def write(self, packet):
        with self.writer:
            self.seq += 1
            packet["seq"] = self.seq
            body = json.dumps(packet).encode()
            sys.stdout.buffer.write(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
            sys.stdout.buffer.flush()

    def event(self, name, body):
        self.write({"type": "event", "event": name, "body": body})

    def send(self, command):
        if self.preview:
            self.preview.send(command)

    def export_preview(self):
        try:
            with tempfile.TemporaryDirectory(prefix="kumikae-web-debug-") as folder:
                command = [sys.executable, "-I", "-u", str(TOOLS / "web_game.py"), self.args.project,
                           self.args.native, self.args.godot, self.args.preset, "--worker-debug-output", folder]
                with self.state:
                    if self.stopping.is_set():
                        return
                    self.process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                                    text=True, errors="replace")
                with self.process as child:
                    for line in child.stdout:
                        self.event("output", {"category": "console", "output": line})
                if self.stopping.is_set():
                    return
                if child.returncode:
                    raise ValueError("Web debug export failed. See the Godot diagnostics above.")
                product = Path(folder) / "index.html"
                preview = DebugPreview(product, self.args.isolated, self.session)
                with self.state:
                    if self.stopping.is_set():
                        preview.server.server_close()
                        return
                    # A launcher can wait for the page to load. Start serving before opening it or publishing the handle.
                    server = threading.Thread(target=preview.server.serve_forever, kwargs={"poll_interval": 0.1})
                    server.start()
                    self.preview = preview
                url = f"{preview.origin}/{product.name}"
                self.event("output", {"category": "console", "output": f"Web worker debugger: {url}\n"})
                try:
                    webbrowser.open(url)
                except (OSError, webbrowser.Error, AttributeError) as error:
                    self.event("output", {"category": "stderr", "output": f"Open {url} in a browser. {error}\n"})
                server.join()
        except (OSError, ValueError) as error:
            if not self.stopping.is_set():
                self.event("output", {"category": "stderr", "output": str(error) + "\n"})
                self.event("terminated", {})

    def stop(self):
        self.stopping.set()
        with self.state:
            if self.process and self.process.poll() is None:
                self.process.terminate()
            preview = self.preview
        if preview:
            preview.close()
        if self.job:
            self.job.join()

    def dispatch(self, packet):
        command = packet["command"]
        args = packet.get("arguments", {})
        result = {"type": "response", "command": command, "request_seq": packet["seq"], "success": True}
        try:
            if command == "initialize":
                result["body"] = {"supportsConfigurationDoneRequest": True, "supportsTerminateRequest": True,
                                  "supportsSingleThreadExecutionRequests": True}
            elif command in ("launch", "configurationDone", "disconnect", "terminate", "setExceptionBreakpoints"):
                result["body"] = {}
            else:
                result["body"] = self.session.request(command, args)
        except (OSError, ValueError) as error:
            result.update(success=False, message=str(error))
        self.write(result)
        if command == "initialize":
            self.event("initialized", {})
        if command == "launch":
            self.launched = True
        if command == "configurationDone":
            self.configured = True
        if self.launched and self.configured and self.job is None:
            self.job = threading.Thread(target=self.export_preview)
            self.job.start()
        if command in ("disconnect", "terminate"):
            self.event("terminated", {})
            return False
        return True


def read_packet(stream):
    size = None
    for line in iter(stream.readline, b""):
        if line == b"\r\n":
            if size is None or not 0 < size <= 8 * 1024 * 1024:
                raise ValueError("Invalid Debug Adapter Protocol packet size.")
            return json.loads(stream.read(size))
        key, _, value = line.partition(b":")
        if key.lower() == b"content-length":
            size = int(value)
    return None


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("project", "native", "godot", "preset"):
        parser.add_argument(name)
    parser.add_argument("--isolated", action="store_true")
    adapter = Adapter(parser.parse_args())
    def stop(signum, frame):
        raise SystemExit(128 + signum)
    signal.signal(signal.SIGTERM, stop)
    try:
        while True:
            packet = read_packet(sys.stdin.buffer)
            if packet is None or not adapter.dispatch(packet):
                break
    finally:
        # The IDE can also signal the subprocess after the DAP disconnect acknowledgement.
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        adapter.stop()
