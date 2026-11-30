"""Map an opted-in Web worker session to Debug Adapter Protocol threads and frames."""
import json
from pathlib import Path
import threading


class WebSession:
    def __init__(self, project, emit, send):
        self.project = Path(project).resolve()
        self.emit = emit
        self.send = send
        self.lock = threading.RLock()
        self.breakpoints = {}
        self.workers = {}
        self.frames = {}
        self.scopes = {}
        self.next_id = 0

    def allocate(self):
        self.next_id += 1
        return self.next_id

    def source(self, uri):
        if not isinstance(uri, str) or not uri.startswith("res://"):
            return {}
        path = (self.project / uri[6:]).resolve()
        if not path.is_relative_to(self.project) or path.suffix.lower() != ".as":
            return {}
        return {"name": path.name, "path": str(path)}

    def seed(self):
        with self.lock:
            return {"kind": "breakpoints", "breakpoints": [
                {"source": uri, "line": line} for uri, lines in self.breakpoints.items() for line in lines]}

    def set_breakpoints(self, args):
        path = Path(args.get("source", {}).get("path", "")).resolve()
        valid = path.is_relative_to(self.project) and path.suffix.lower() == ".as" and path.is_file()
        lines = len(path.read_text(encoding="utf-8-sig", errors="replace").splitlines()) if valid else 0
        requested = [bp.get("line", 0) for bp in args.get("breakpoints", [])]
        verified = [isinstance(n, int) and 1 <= n <= lines for n in requested]
        if valid:
            uri = "res://" + path.relative_to(self.project).as_posix()
            self.breakpoints[uri] = sorted({n for n, ok in zip(requested, verified) if ok})
        self.send(self.seed())
        return {"breakpoints": [{"verified": ok, "line": n} for n, ok in zip(requested, verified)]}

    def clear_frames(self, worker):
        for frame in worker["frames"]:
            self.frames.pop(frame["id"], None)
            for scope in frame["scopes"]:
                self.scopes.pop(scope["variablesReference"], None)
        worker["frames"] = []

    def make_frame(self, data):
        frame = {"id": self.allocate(), "name": data.get("function", "?"), "source": self.source(data.get("source")),
                 "line": data.get("line", 1), "column": 1, "scopes": []}
        for key in ("locals", "members"):
            ref = self.allocate()
            self.scopes[ref] = data.get(key, {})
            frame["scopes"].append({"name": key.title(), "presentationHint": key,
                                    "variablesReference": ref, "expensive": False})
        self.frames[frame["id"]] = frame
        return frame

    def receive(self, event):
        with self.lock:
            kind, key = event.get("kind"), event.get("worker")
            if not isinstance(key, str) or not key:
                return
            if kind == "ready" and key not in self.workers:
                worker = {"id": self.allocate(), "name": f"AS3 Worker {key} ({event.get('backend', 'Web')})",
                          "key": key, "stop": 0, "paused": False, "frames": []}
                self.workers[key] = worker
                self.emit("thread", {"reason": "started", "threadId": worker["id"]})
            worker = self.workers.get(key)
            if worker is None:
                return
            tid = worker["id"]
            stop = event.get("stop", 0)
            if kind == "stopped" and isinstance(stop, int) and stop > worker["stop"]:
                self.clear_frames(worker)
                worker.update(stop=stop, paused=True, frames=[self.make_frame(f) for f in event.get("frames", [])])
                self.emit("stopped", {"reason": event.get("reason", "pause"), "threadId": tid, "allThreadsStopped": False,
                                      "description": f"Worker {key}, request {event.get('request', 0)}"})
            elif kind == "continued" and worker["paused"] and stop == worker["stop"]:
                self.clear_frames(worker)
                worker["paused"] = False
                self.emit("continued", {"threadId": tid, "allThreadsContinued": False})
            elif kind == "exited":
                self.clear_frames(worker)
                del self.workers[key]
                self.emit("thread", {"reason": "exited", "threadId": tid})

    def request(self, command, args):
        with self.lock:
            return self.handle(command, args)

    def handle(self, command, args):
        if command == "setBreakpoints":
            return self.set_breakpoints(args)
        if command == "threads":
            return {"threads": [{"id": w["id"], "name": w["name"]} for w in self.workers.values()]}
        if command == "scopes":
            frame = self.frames.get(args.get("frameId"))
            if frame is None:
                raise ValueError("The AS3 frame has resumed.")
            return {"scopes": frame["scopes"]}
        if command == "variables":
            values = self.scopes.get(args.get("variablesReference"))
            if values is None:
                raise ValueError("The AS3 scope has resumed.")
            return {"variables": [{"name": k, "value": v if isinstance(v, str) else json.dumps(v),
                                   "variablesReference": 0} for k, v in values.items()]}
        worker = next((w for w in self.workers.values() if w["id"] == args.get("threadId")), None)
        if worker is None:
            raise ValueError("Select an active AS3 Web worker.")
        if command == "pause":
            self.send({"kind": "pause", "worker": worker["key"]})
            return {}
        if not worker["paused"]:
            raise ValueError("The AS3 worker is running.")
        if command == "stackTrace":
            frames = worker["frames"]
            start, count = args.get("startFrame", 0), args.get("levels", 0)
            return {"stackFrames": [{k: v for k, v in f.items() if k != "scopes"}
                                    for f in frames[start:start + count if count else None]], "totalFrames": len(frames)}
        modes = {"continue": "continue", "next": "over", "stepIn": "into", "stepOut": "out"}
        if command in modes:
            self.send({"kind": "step", "worker": worker["key"], "stop": worker["stop"], "mode": modes[command]})
            return {"allThreadsContinued": False} if command == "continue" else {}
        raise ValueError(f"Unsupported Web debug request: {command}")
