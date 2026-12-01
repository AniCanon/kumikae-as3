"""Serve DAP inspection requests against one suspended AS3 interpreter stop."""
from collections import deque
from dataclasses import dataclass
import json
import re
import struct

from mobile_debug_expression import MethodCall, evaluate, target


PAGE_SIZE = 512
IDENTIFIER = re.compile(r"(?:[^\W\d]|\$)[\w$]*\Z")


def wire_scalar(value):
    # Godot's JSON parser converts numbers through decimal text. Send the exact IEEE bits.
    if isinstance(value, float):
        return {"double": struct.pack("<d", value).hex()}
    if type(value) is int:
        return {"integer": str(value)}
    return value


def wire_path(path):
    result = []
    for key in path:
        if isinstance(key, MethodCall):
            key = {"method": key.name, "args": [wire_scalar(v) for v in key.args]}
        elif type(key) is int and abs(key) >= 1 << 53:
            if not -(1 << 63) <= key < 1 << 63:
                raise ValueError("The index is outside the range of an Int64.")
            key = wire_scalar(key)
        result.append(key)
    return result


def index_literal(key):
    # Large AS3 number literals become doubles; keep a dictionary's exact signed 64-bit key.
    return str(key) if -(1 << 31) <= key < 1 << 31 else f'Int64("{key}")'


def evaluate_name(path):
    scope, *keys = path
    text = "this" if scope == "members" else ""
    for key in keys:
        if isinstance(key, int):
            text += f"[{index_literal(key)}]"
        elif isinstance(key, MethodCall):
            arguments = ", ".join(json.dumps(v, ensure_ascii=False) for v in key.args)
            text += ("." if text else "") + f"{key.name}({arguments})"
        elif IDENTIFIER.fullmatch(key):
            text += ("." if text else "") + key
        else:
            text += "[" + json.dumps(key, ensure_ascii=False) + "]"
    return text


@dataclass(frozen=True)
class LiveReference:
    inspection: object
    frame: int
    path: tuple
    # Synthetic rows let a client browse a large collection without requesting every element.
    start: int = 0
    count: int = 0
    filter: str = ""


class LiveInspection:
    def __init__(self, session, stop, thread, generation):
        self.session = session
        self.stop = stop
        self.thread = thread
        self.generation = generation
        self.refs = {}
        self.keys = {}
        self.dictionaries = set()
        self.queue = deque()
        self.pending = None

    def reference(self, frame, path, start=0, count=0, filter_kind=""):
        value = LiveReference(self, frame, tuple(path), start, count, filter_kind)
        if value not in self.refs:
            self.refs[value] = self.session.reference(self.stop, value)
        return self.refs[value]

    def display(self, frame, path, item):
        ref = self.reference(frame, path) if path and item.get("expandable") else 0
        if ref:
            if item["type"] in ("Dictionary", "GodotDictionary"):
                self.dictionaries.add((frame, path))
            else:
                self.dictionaries.discard((frame, path))
        result = {"value": item["value"], "type": item["type"], "variablesReference": ref}
        for count in ("namedVariables", "indexedVariables"):
            if count in item:
                result[count] = int(item[count])
        if not item.get("writable", False):
            result["presentationHint"] = {"attributes": ["readOnly"]}
        return result

    def variable(self, frame, parent, item, index):
        name = item["name"]
        key = int(item["integerKey"]) if "integerKey" in item else item.get("key", name)
        if "unsupportedKey" in item or type(key) not in (str, int):
            kind = item.get("unsupportedKey", type(key).__name__)
            name = f"[{kind} key #{index + 1}: {name}]"
            self.keys[frame, parent, name] = None
            return {"name": name, "value": item["value"], "type": item["type"], "variablesReference": 0,
                    "presentationHint": {"attributes": ["readOnly"]}}
        if (frame, parent) in self.dictionaries:
            name = "[" + (str(key) if type(key) is int else json.dumps(key, ensure_ascii=False)) + "]"
        self.keys[frame, parent, name] = key
        path = (*parent, key)
        return dict(self.display(frame, path, item), name=name, evaluateName=evaluate_name(path))

    def ranges(self, frame, path, start, count, filter_kind):
        width = 100
        while count > width * 100:
            width *= 100
        rows = []
        for i in range(start, start + count, width):
            size = min(width, start + count - i)
            rows.append({"name": f"[{i}…{i + size - 1}]", "value": f"{size} items",
                         "variablesReference": self.reference(frame, path, i, size, filter_kind),
                         "presentationHint": {"kind": "virtual", "attributes": ["readOnly"]}})
        return {"variables": rows}

    def children(self, ref, args):
        start = max(0, args.get("start", 0))
        count = max(0, args.get("count", 0))
        filter_kind = ref.filter or args.get("filter", "")
        if ref.count:
            limit = max(0, ref.count - start)
            count = min(count or limit, limit)
            if count == 0:
                return {"variables": []}
        start += ref.start
        query = {"op": "list", "path": ref.path, "filter": filter_kind}
        result = yield dict(query, start=start, count=min(count or PAGE_SIZE, PAGE_SIZE))
        values = result["variables"]
        available = max(0, int(result.get("total", start + len(values))) - start)
        amount = min(count or available, available)
        if amount > PAGE_SIZE and not args.get("count"):
            return self.ranges(ref.frame, ref.path, start, amount, filter_kind)
        # One DAP page may span several bounded game packets.
        for offset in range(PAGE_SIZE, amount, PAGE_SIZE):
            page = yield dict(query, start=start + offset, count=min(amount - offset, PAGE_SIZE))
            values.extend(page["variables"])
            if start + offset >= page.get("total", start + amount):
                break
        return {"variables": [self.variable(ref.frame, ref.path, item, i) for i, item in enumerate(values, start)]}

    def resolve(self, expression):
        try:
            path = next(expression)
            while True:
                response = yield {"op": "read", "path": ("auto", *path)}
                item = response["variable"]
                kind = item["type"]
                if kind in ("byte", "int", "uint", "Int64"):
                    item["raw"] = int(item["value"])
                elif kind in ("Number", "float") and "raw" not in item:
                    # JSON has no representation for NaN or infinity; Godot sends their display text.
                    item["raw"] = float(item["value"])
                path = expression.send(item)
        except StopIteration as done:
            return done.value

    def expression(self, frame, text):
        item = yield from self.resolve(evaluate(text))
        path = ("auto", *item["path"]) if "path" in item else None
        result = self.display(frame, path, item)
        result.pop("presentationHint", None)
        result["result"] = result.pop("value")
        return result

    def edit(self, frame, ref, args):
        if ref:
            name = args["name"]
            fallback = None if (frame, ref.path) in self.dictionaries else name
            key = self.keys.get((frame, ref.path, name), fallback)
            if key is None:
                raise ValueError("This dictionary entry is read-only.")
            path = (*ref.path, key)
        else:
            keys = yield from self.resolve(target(args["expression"]))
            path = ("auto", *keys)
        item = yield from self.resolve(evaluate(args["value"]))
        if item["type"] == "undefined":
            value = {"undefined": True}
        elif "raw" in item:
            value = item["raw"]
            if item["type"] in ("float", "Number") and isinstance(value, str):
                value = float(value)
            value = wire_scalar(value)
        elif "path" in item:
            value = {"path": wire_path(("auto", *item["path"]))}
        else:
            raise ValueError("Choose a value from this AS3 frame.")
        result = yield {"op": "write", "path": path, "value": value}
        body = self.display(frame, path, result["variable"])
        body.pop("presentationHint", None)
        return body

    def request(self, req, frame, ref=None):
        args = req.get("arguments", {})
        command = req["command"]
        if command == "variables":
            operation = self.children(ref, args)
        elif command == "evaluate":
            operation = self.expression(frame, args.get("expression", ""))
        else:
            operation = self.edit(frame, ref, args)
        self.queue.append((req, frame, operation))
        if len(self.queue) == 1:
            self.advance()

    def advance(self, result=None):
        # Each user request is atomic relative to other evaluations and assignments at this stop.
        while self.queue:
            req, frame, operation = self.queue[0]
            try:
                if result is not None and not result["ok"]:
                    raise ValueError(result.get("error") or "The AS3 runtime could not inspect this value.")
                step = operation.send(result)
                step["path"] = wire_path(step["path"])
            except (ValueError, OverflowError) as exc:
                self.session.reply(req, error=str(exc))
            except StopIteration as done:
                self.session.reply(req, done.value)
                if req["command"] in ("setVariable", "setExpression"):
                    # Globals still use Godot's multi-packet snapshot protocol; preserve an active read.
                    if not self.stop.queue:
                        self.stop.values.clear()
                    if self.session.supports_invalidated:
                        self.session.event("invalidated", {"areas": ["variables"], "threadId": self.thread})
            except Exception as exc:
                # A malformed runtime descriptor fails this DAP request. Other watches can still run.
                self.session.reply(req, error=f"Could not inspect this AS3 frame: {exc}")
            else:
                self.pending = next(self.session.ids)
                self.session.wire("kas3_inspect:request", self.thread, [
                    dict(step, id=self.pending, frame=frame, stop=self.generation)])
                return
            self.queue.popleft()
            result = None
        self.pending = None

    def receive(self, result):
        if self.pending is not None and result.get("id") == self.pending:
            self.advance(result)

    def close(self):
        while self.queue:
            req, _, operation = self.queue.popleft()
            operation.close()
            self.session.reply(req, error="The AS3 frame has resumed.")
        self.pending = None
