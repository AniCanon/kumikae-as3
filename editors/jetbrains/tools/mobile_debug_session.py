"""AS3 source breakpoints, suspended frames and variable handles for a mobile debug session."""
from collections import deque
import itertools
from pathlib import Path

from mobile_debug_inspection import LiveInspection, LiveReference


class Stop:
    def __init__(self, reason, description):
        self.reason = reason
        self.description = description
        self.frames = []
        self.scopes = {}
        self.values = {}
        self.refs = set()
        self.queue = deque()
        self.remaining = 0
        self.inspection = None


class MobileSession:
    def __init__(self, project, event, reply, wire):
        self.project = Path(project).absolute()
        self.event, self.reply, self.wire = event, reply, wire
        self.breakpoints = set()
        self.seeded = set()
        self.connected = False
        self.line_base = 1
        self.column_base = 1
        self.ids = itertools.count(1)
        self.stops = {}
        self.frames = {}
        self.references = {}
        self.next_reason = {}
        self.generations = {}
        self.supports_invalidated = False

    def source(self, resource):
        if not resource.startswith("res://"):
            return {"name": resource}
        path = self.project / resource[6:]
        if not path.resolve().is_relative_to(self.project.resolve()):
            return {"name": resource}
        return {"path": str(path), "name": path.name}

    def resource(self, source):
        if source.startswith("res://"):
            source = str(self.project / source[6:])
        path = Path(source).resolve()
        root = self.project.resolve()
        if path.is_file() and path.is_relative_to(root):
            return "res://" + path.relative_to(root).as_posix()
        return None

    def update_breakpoints(self, old, new):
        for enabled, points in ((False, old - new), (True, new - old)):
            for path, line in sorted(points):
                self.wire("breakpoint", next(iter(self.stops), 1), [path, line, enabled])

    def set_breakpoints(self, args):
        path = self.resource(args.get("source", {}).get("path", ""))
        updated = {bp for bp in self.breakpoints if bp[0] != path}
        result = []
        for bp in args.get("breakpoints", []):
            line = bp["line"] + 1 - self.line_base
            point = {"line": bp["line"], "verified": False}
            if not path or not path.endswith(".as") or line < 1:
                point["message"] = "Choose an AS3 source line in this game project."
            elif any(bp.get(prop) for prop in ("condition", "hitCondition", "logMessage")):
                point["message"] = "Mobile AS3 debugging supports unconditional line breakpoints."
            else:
                updated.add((path, line))
                point["verified"] = True
            result.append(point)
        if self.connected:
            self.update_breakpoints(self.breakpoints, updated)
        self.breakpoints = updated
        return {"breakpoints": result}

    def clear(self, thread):
        stop = self.stops.pop(thread, None)
        if not stop:
            return
        if stop.inspection:
            stop.inspection.close()
        for frame in stop.frames:
            self.frames.pop(frame["id"], None)
        for ref in stop.refs:
            self.references.pop(ref, None)
        for _, _, req in stop.queue:
            self.reply(req, error="The game resumed before its variables were available.")

    def reference(self, stop, value):
        ref = next(self.ids)
        self.references[ref] = value
        stop.refs.add(ref)
        return ref

    def variable(self, stop, item):
        children = item.pop("children", [])
        item["variablesReference"] = self.reference(stop, children) if children else 0
        return item

    def present(self, stop, values):
        for item in values:
            if "variablesReference" not in item:
                self.variable(stop, item)
        return {"variables": values}

    def evaluate(self, stop, groups, req):
        expression = req["arguments"].get("expression", "").strip()
        names = expression.split(".")
        if names[0] == "this" and len(names) > 1:
            groups, names = groups[1:2], names[1:]
        candidates = (item for group in groups for item in group)
        for name in names:
            item = next((entry for entry in candidates if entry["name"] == name), None)
            if item is None:
                self.reply(req, error=f"No variable named {expression} is visible in this AS3 frame.")
                return
            if "variablesReference" not in item:
                self.variable(stop, item)
            candidates = self.references.get(item["variablesReference"], [])
        self.reply(req, {"result": item["value"], "type": item["type"], "variablesReference": item["variablesReference"]})

    def queue_values(self, thread, index, group, req):
        stop = self.stops[thread]
        stop.queue.append((index, group, req))
        if len(stop.queue) == 1:
            self.drain(thread, stop)

    def drain(self, thread, stop):
        while stop.queue:
            index, group, req = stop.queue[0]
            if index not in stop.values:
                self.wire("get_stack_frame_vars", thread, [index])
                return
            stop.queue.popleft()
            if group is None:
                self.evaluate(stop, stop.values[index], req)
            else:
                self.reply(req, self.present(stop, stop.values[index][group]))

    def receive(self, command, thread, data):
        if command == "connected":
            self.connected = True
            self.update_breakpoints(self.seeded, self.breakpoints)
        elif command == "kas3_inspect:ready":
            self.generations[thread] = data[0]["stop"]
        elif command == "debug_enter":
            self.clear(thread)
            description = data[1]
            reason = self.next_reason.pop(thread, "breakpoint")
            if description and "break" not in description.lower() and "step" not in description.lower():
                reason = "exception"
            self.stops[thread] = stop = Stop(reason, description)
            generation = self.generations.pop(thread, None)
            if generation is not None:
                stop.inspection = LiveInspection(self, stop, thread, generation)
            self.wire("get_stack_dump", thread, [])
        elif command == "debug_exit":
            self.clear(thread)
            self.event("continued", {"threadId": thread, "allThreadsContinued": not self.stops})
        elif command == "output":
            for message, kind in zip(*data):
                self.event("output", {"category": "stderr" if kind else "stdout", "output": message + "\n"})
        elif thread in self.stops:
            stop = self.stops[thread]
            if command == "stack_dump":
                for index, offset in enumerate(range(1, len(data), 3)):
                    path, line, name = data[offset:offset + 3]
                    frame = next(self.ids)
                    self.frames[frame] = thread, index
                    stop.frames.append({"id": frame, "name": name, "source": self.source(path),
                                        "line": line - 1 + self.line_base, "column": self.column_base})
                self.event("stopped", {"threadId": thread, "reason": stop.reason, "description": stop.description,
                                       "allThreadsStopped": False})
            elif command == "kas3_inspect:result" and stop.inspection:
                stop.inspection.receive(data[0])
            elif command == "stack_frame_vars" and stop.queue:
                index = stop.queue[0][0]
                stop.values[index] = [[], [], []]
                stop.remaining = data[0]
                if stop.remaining == 0:
                    self.drain(thread, stop)
            elif command == "stack_frame_var" and stop.queue:
                index = stop.queue[0][0]
                group, variable = data
                stop.values[index][group].append(variable)
                stop.remaining -= 1
                if stop.remaining == 0:
                    self.drain(thread, stop)

    def request(self, req):
        command = req["command"]
        args = req.get("arguments", {})
        thread = args.get("threadId", 1)
        stop = self.stops.get(thread)
        if command == "setBreakpoints":
            self.reply(req, self.set_breakpoints(args))
        elif command == "threads":
            threads = [{"id": n, "name": "Main thread" if n == 1 else f"Thread {n}"}
                       for n in sorted({1, *self.stops})] if self.connected else []
            self.reply(req, {"threads": threads})
        elif command == "stackTrace":
            frames = stop.frames if stop else []
            start, count = args.get("startFrame", 0), args.get("levels", 0)
            self.reply(req, {"stackFrames": frames[start:start + count if count else None], "totalFrames": len(frames)})
        elif command == "scopes" and args.get("frameId") in self.frames:
            thread, index = self.frames[args["frameId"]]
            stop = self.stops[thread]
            if index not in stop.scopes:
                stop.scopes[index] = [
                    {"name": name, "variablesReference":
                     stop.inspection.reference(index, (name.lower(),)) if stop.inspection and n < 2
                     else self.reference(stop, (thread, index, n)), "expensive": False}
                    for n, name in enumerate(("Locals", "Members", "Globals"))
                ]
            self.reply(req, {"scopes": stop.scopes[index]})
        elif command in ("variables", "setVariable") and args.get("variablesReference") in self.references:
            ref = args["variablesReference"]
            value = self.references[ref]
            if isinstance(value, LiveReference):
                value.inspection.request(req, value.frame, value)
            elif command == "setVariable":
                self.reply(req, error="This variable is read-only in the current AS3 frame.")
            elif isinstance(value, list):
                stop = next(s for s in self.stops.values() if ref in s.refs)
                self.reply(req, self.present(stop, value))
            else:
                thread, index, group = value
                self.queue_values(thread, index, group, req)
        elif command in ("evaluate", "setExpression"):
            frame = args.get("frameId")
            if frame is None and len(self.stops) == 1:
                frames = next(iter(self.stops.values())).frames
                frame = frames[0]["id"] if frames else None
            if frame not in self.frames:
                self.reply(req, error="Select a paused AS3 stack frame to evaluate this expression.")
                return
            thread, index = self.frames[frame]
            inspection = self.stops[thread].inspection
            if inspection:
                inspection.request(req, index)
            elif command == "evaluate":
                self.queue_values(thread, index, None, req)
            else:
                self.reply(req, error="This AS3 runtime supports read-only variable inspection.")
        elif command in ("continue", "stepIn", "next", "stepOut") and stop:
            action = {"continue": "continue", "stepIn": "step", "next": "next", "stepOut": "out"}[command]
            if command != "continue":
                self.next_reason[thread] = "step"
            self.clear(thread)
            self.wire(action, thread, [])
            self.reply(req, {"allThreadsContinued": not self.stops} if command == "continue" else {})
        elif command == "pause" and self.connected and not stop:
            self.next_reason[thread] = "pause"
            self.wire("break", thread, [])
            self.reply(req)
        elif command == "setExceptionBreakpoints":
            self.reply(req, {"breakpoints": []})
        else:
            self.reply(req, error=f"{command} is unavailable in the current mobile debug session.")
