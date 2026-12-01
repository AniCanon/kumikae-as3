"""Rider stdio DAP adapter for a session-owned Godot mobile game."""
import argparse
import json
import os
from pathlib import Path
import queue
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from mobile_debug_session import MobileSession
from web_debug_adapter import read_packet


class Adapter:
    def __init__(self, args):
        self.args = args
        self.queue = queue.Queue()
        self.session = MobileSession(args.project, self.event, self.reply, self.send)
        self.seq = 0
        self.peer = self.game = self.link = self.listener = None
        self.configured = self.launched = False
        self.deadline = None
        self.host = "127.0.0.1"

    def write(self, packet):
        self.seq += 1
        packet["seq"] = self.seq
        body = json.dumps(packet).encode()
        sys.stdout.buffer.write(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        sys.stdout.buffer.flush()

    def event(self, name, body):
        self.write({"type": "event", "event": name, "body": body})

    def reply(self, req, body=None, error=None):
        self.write({"type": "response", "command": req["command"], "request_seq": req["seq"],
                    "success": error is None, **({"message": error} if error else {"body": body or {}})})

    def send(self, command, thread, data):
        self.link.sendall((json.dumps([command, thread, data]) + "\n").encode())

    def watch_input(self):
        try:
            # A canceled session may leave the daemon blocked on the next DAP header.
            # Keep Python's process-wide stdin buffer free during interpreter shutdown.
            with os.fdopen(os.dup(sys.stdin.fileno()), "rb") as stream:
                while True:
                    req = read_packet(stream)
                    self.queue.put(("request", req))
                    if req is None:
                        break
        except (OSError, ValueError) as exc:
            self.queue.put(("failure", f"Could not read a debugger request: {exc}"))

    def watch_peer(self):
        try:
            link, _ = self.listener.accept()
            with link, link.makefile("rb") as stream:
                self.queue.put(("link", link))
                for line in stream:
                    self.queue.put(("wire", json.loads(line)))
                self.queue.put(("failure", "The Godot debugger transport closed unexpectedly."))
        except (OSError, ValueError) as exc:
            self.queue.put(("failure", f"Godot debugger transport failed: {exc}"))

    def subprocess(self, role, cmd, cwd, env=None):
        proc = subprocess.Popen(cmd, cwd=cwd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, start_new_session=True)
        def watch():
            with proc.stdout:
                for chunk in proc.stdout:
                    self.queue.put(("log", (role, chunk.decode(errors="replace"))))
            self.queue.put(("exit", (role, proc.wait())))
        threading.Thread(target=watch, daemon=True).start()
        return proc

    def start_peer(self, tmp):
        if self.args.device_network:
            from mobile_launch import ios_debug_host
            child = self.args.child
            self.host = ios_debug_host(child[child.index("--device") + 1])
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(1)
        threading.Thread(target=self.watch_peer, daemon=True).start()
        (Path(tmp) / "project.godot").write_text('config_version=5\n[application]\nconfig/name="Kumikae debugger"\n')
        self.peer = self.subprocess("peer", [self.args.godot, "--headless", "--path", tmp, "--max-fps", "120",
                                           "--script", str(TOOLS / "mobile_debug_peer.gd"), "--",
                                           str(self.listener.getsockname()[1]), self.host], tmp)
        self.deadline = time.monotonic() + 15

    def launch_game(self, port):
        self.session.seeded = self.session.breakpoints.copy()
        points = sorted(f"{path}:{line}" for path, line in self.session.seeded)
        env = dict(os.environ, KAS3_MOBILE_DEBUG_PORT=str(port), KAS3_MOBILE_DEBUG_HOST=self.host,
                   KAS3_MOBILE_BREAKPOINTS=json.dumps(points), KAS3_LIVE_INSPECTION="1", PYTHONUNBUFFERED="1")
        self.game = self.subprocess("game", self.args.child, self.args.project, env)
        self.deadline = None

    def request(self, req):
        command = req["command"]
        if command == "initialize":
            args = req.get("arguments", {})
            self.session.line_base = int(args.get("linesStartAt1", True))
            self.session.column_base = int(args.get("columnsStartAt1", True))
            self.session.supports_invalidated = args.get("supportsInvalidatedEvent", False)
            self.reply(req, {"supportsConfigurationDoneRequest": True, "supportsTerminateRequest": True,
                             "supportsEvaluateForHovers": True, "supportsSetVariable": True, "supportsSetExpression": True})
            self.event("initialized", {})
        elif command == "launch":
            self.launched = True
            self.reply(req)
        elif command == "configurationDone":
            self.configured = True
            self.reply(req)
        elif command in ("disconnect", "terminate"):
            self.reply(req)
            return False
        else:
            self.session.request(req)
        return True

    def serve(self, tmp):
        threading.Thread(target=self.watch_input, daemon=True).start()
        while True:
            if self.deadline is not None and time.monotonic() >= self.deadline:
                if self.game:
                    raise RuntimeError("The game launched but did not connect to the AS3 debugger.")
                raise RuntimeError("Godot did not start the mobile debugger transport.")
            try:
                kind, data = self.queue.get(timeout=0.5)
            except queue.Empty:
                continue
            if kind == "request":
                if data is None or not self.request(data):
                    return
                if self.launched and self.configured and self.peer is None:
                    self.start_peer(tmp)
            elif kind == "link":
                self.link = data
                self.listener.close()
            elif kind == "wire":
                command, thread, payload = data
                if command == "listening":
                    self.launch_game(payload[0])
                elif command == "disconnected":
                    return
                else:
                    self.session.receive(command, thread, payload)
                    if command == "connected":
                        self.deadline = None
                        self.event("output", {"category": "console", "output": "AS3 debugger connected.\n"})
            elif kind == "log":
                role, line = data
                self.event("output", {"category": "console", "output": line})
                if role == "game" and line.startswith("Launching AS3 debugger") and not self.session.connected:
                    self.deadline = time.monotonic() + 60
            elif kind == "exit":
                role, code = data
                if role == "peer" or code or not self.session.connected:
                    raise RuntimeError(f"Mobile debugger {role} exited with code {code}.")
                return
            elif kind == "failure":
                raise RuntimeError(data)

    def close(self):
        for proc in (self.game, self.peer):
            if proc and proc.poll() is None:
                # Give the launcher time to stop the target and release its device forwarding.
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    if os.name == "posix":
                        os.killpg(proc.pid, signal.SIGKILL)
                    else:
                        proc.kill()
                    proc.wait()
        if self.link:
            self.link.close()
        if self.listener:
            self.listener.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--godot", required=True)
    parser.add_argument("--device-network", action="store_true")
    parser.add_argument("child", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if not args.child or args.child[0] != "--" or len(args.child) < 2:
        parser.error("provide the platform launcher after --")
    args.child = args.child[1:]
    adapter = Adapter(args)
    def stop(signum, frame):
        raise SystemExit(128 + signum)
    signal.signal(signal.SIGTERM, stop)
    with tempfile.TemporaryDirectory(prefix="kumikae-mobile-debug-") as tmp:
        try:
            adapter.serve(tmp)
        except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
            adapter.event("output", {"category": "stderr", "output": str(exc) + "\n"})
            return 1
        finally:
            signal.signal(signal.SIGTERM, signal.SIG_IGN)
            signal.signal(signal.SIGINT, signal.SIG_IGN)
            adapter.close()
            try:
                adapter.event("terminated", {})
            except BrokenPipeError:
                pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
