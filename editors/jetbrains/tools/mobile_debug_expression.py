"""Read watch paths on the paused target and compute scalar AS3 expressions with the bundled compiler."""
from dataclasses import dataclass, field
from functools import lru_cache
import json
import math
import os
from pathlib import Path
import subprocess

INTEGER = {"int", "uint", "Int64", "byte"}
NUMERIC = INTEGER | {"float", "Number"}
SCALAR_TYPES = NUMERIC | {"Boolean", "String", "void", "null", "undefined", "*"}
# Short watches stay cached between steps. Frame values are cached only for one evaluation.
MAX_SOURCE_BYTES = 8192
MAX_SCALAR_BYTES = 131072


def compiler():
    bundled = Path(__file__).resolve().parents[1] / ("kas3c.exe" if os.name == "nt" else "kas3c")
    if bundled.is_file():
        return str(bundled)
    local = Path(__file__).resolve().parents[3] / "compiler" / "build" / bundled.name
    return os.environ.get("KAS3C", str(local if local.is_file() else bundled))


def invoke(program, text, calculate=False):
    args = [program, "debug-expression"]
    if calculate:
        args.append("--value")
    try:
        proc = subprocess.run(args, input=text.encode("utf-8"), capture_output=True, timeout=3)
    except (OSError, subprocess.TimeoutExpired, UnicodeError) as exc:
        raise ValueError(f"Could not evaluate with the matching AS3 compiler: {exc}") from exc
    if proc.returncode:
        error = proc.stderr.decode("utf-8", errors="replace").strip()
        if proc.returncode == 2 or error.startswith("usage: kas3c"):
            raise ValueError("This watch requires the matching Kumikae debugger and compiler.")
        raise ValueError(error or "The AS3 compiler could not evaluate the expression.")
    try:
        return json.loads(proc.stdout)
    except (ValueError, UnicodeError) as exc:
        raise ValueError("The AS3 compiler returned an invalid debugger response.") from exc


@lru_cache(maxsize=128)
def parse(program, expression):
    if len(expression.encode("utf-8", errors="replace")) > MAX_SOURCE_BYTES:
        raise ValueError("The watch expression is too large.")
    return invoke(program, expression)


@dataclass(frozen=True)
class MethodCall:
    """A live-path segment for a checked native query. Arguments are wire scalar values."""
    name: str
    args: tuple
    # True, 1 and 1.0 compare equal in Python, but the engine checks their distinct Variant types.
    argument_types: tuple = field(init=False, repr=False)

    def __post_init__(self):
        object.__setattr__(self, "argument_types", tuple(type(arg) for arg in self.args))


@dataclass(frozen=True)
class Scalar:
    """A closed expression over scalar values, accumulated until its value is needed."""
    source: str

    def __post_init__(self):
        if len(self.source.encode("utf-8")) > MAX_SCALAR_BYTES:
            raise ValueError("The values in this expression are too large to evaluate.")


def kind(item):
    # The runtime can report a Godot type on an engine property.
    return {"bool": "Boolean", "StringName": "String", "NodePath": "String", "Nil": "null"}.get(item["type"], item["type"])


def object_value(item):
    return "raw" not in item and kind(item) not in SCALAR_TYPES


def literal(value):
    if isinstance(value, Scalar):
        return value.source
    name = kind(value)
    raw = value.get("raw")
    if name == "undefined":
        return "undefined"
    if raw is None:
        if object_value(value) or "raw" not in value:
            raise ValueError(f"Cannot use {name} as a scalar. Inspect one of its properties.")
        return "null"
    if name in NUMERIC:
        # Opaque 64-bit integers and nonfinite Numbers travel as text. The compiler parses them
        # with their declared type, including the exact decimal value of Int64.
        text = str(raw)
        if isinstance(raw, float) and not math.isfinite(raw):
            text = "NaN" if math.isnan(raw) else ("Infinity" if raw > 0 else "-Infinity")
        return name + "(" + json.dumps(text) + ")"
    if name == "String":
        return json.dumps(raw, ensure_ascii=True)
    if name == "Boolean" and isinstance(raw, bool):
        return "true" if raw else "false"
    raise ValueError(f"Cannot use {name} as a scalar. Inspect one of its properties.")


@lru_cache(maxsize=128)
def small_calculation(program, source):
    # The cache key contains the actual scalar inputs. It never contains live paths or object handles.
    return invoke(program, source, calculate=True)


def materialize(value, program):
    if not isinstance(value, Scalar):
        return value
    item = (small_calculation(program, value.source) if len(value.source) <= 1024
            else invoke(program, value.source, calculate=True))
    name, text = item["type"], item["value"]
    if name == "Boolean":
        raw = text == "true"
    elif name == "String":
        raw = text
    elif name in INTEGER:
        raw = int(text)
    elif name in NUMERIC:
        number = float(text)
        raw = number if math.isfinite(number) else text
    elif name in ("null", "void", "undefined") or (name == "*" and text == "undefined"):
        raw = None
        name = "undefined" if text == "undefined" else "null"
    else:
        raise ValueError(f"Cannot represent the watch result of type {name}.")
    return {"name": "", "value": text, "type": name, "raw": raw, "expandable": False, "writable": False}


class Evaluation:
    def __init__(self, program):
        self.program = program
        self.values = {}

    def read(self, path):
        if path not in self.values:
            item = yield path
            self.values[path] = dict(item, path=path)
        return self.values[path]

    def condition(self, value):
        if isinstance(value, dict) and object_value(value):
            return True
        return materialize(Scalar("Boolean(" + literal(value) + ")"), self.program)["raw"]

    def argument(self, node):
        result = materialize((yield from self.value(node)), self.program)
        if "raw" not in result or kind(result) == "undefined":
            raise ValueError("Engine queries take scalar arguments.")
        raw = result["raw"]
        if raw is not None and kind(result) in ("Number", "float"):
            return float(raw)  # Nonfinite numbers have text displays but use the numeric wire type.
        return raw

    def path(self, node):
        tag = node[0]
        if tag == "name":
            return (node[1],)
        if tag not in ("member", "index", "call"):
            raise ValueError("Set Value needs a variable, field or indexed element.")
        if node[1][0] in ("name", "member", "index", "call"):
            parent = yield from self.path(node[1])
        else:
            value = yield from self.value(node[1])
            if not isinstance(value, dict) or "path" not in value:
                raise ValueError("Inspect properties on a value in the paused frame.")
            parent = value["path"]
        if tag == "member":
            return (*parent, node[2])
        if tag == "call":
            args = []
            for arg in node[3]:
                args.append((yield from self.argument(arg)))
            return (*parent, MethodCall(node[2], tuple(args)))
        key_value = materialize((yield from self.value(node[2])), self.program)
        key = key_value.get("raw")
        if kind(key_value) in ("Number", "float") and key is not None:
            key = float(key)
        if isinstance(key, float) and key.is_integer():
            # Array indices accept whole Numbers. A native dictionary distinguishes 1.0 from 1.
            owner = yield from self.read(parent)
            if owner["type"] in ("Dictionary", "GodotDictionary"):
                raise ValueError("A dictionary watch needs a string or integer key.")
            key = int(key)
        if isinstance(key, bool) or not isinstance(key, (str, int)):
            raise ValueError("An index in a watch must be an integer or string.")
        return (*parent, key)

    def binary(self, op, left, right):
        objects = [v for v in (left, right) if isinstance(v, dict) and object_value(v)]
        if not objects:
            return Scalar("(" + literal(left) + " " + op + " " + literal(right) + ")")
        if op not in ("==", "===", "!=", "!=="):
            raise ValueError(f"Operator {op} requires scalar operands in a watch.")
        if len(objects) == 2:
            if any(item.get("valueEquality") for item in objects):
                raise ValueError("Inspect the components to compare engine values.")
            if left.get("identity") is not None and right.get("identity") is not None:
                equal = left["identity"] == right["identity"]
            elif left["path"] == right["path"]:
                equal = True
            else:
                raise ValueError("The target did not provide identities for comparing these objects.")
        else:
            other = right if objects[0] is left else left
            other = materialize(other, self.program)
            if "raw" not in other:
                raise ValueError("The target did not expose the value needed for this comparison.")
            if op in ("==", "!=") and other["raw"] is not None:
                raise ValueError("Converting an object to a primitive can call game code.")
            equal = False
        return Scalar("true" if equal == (op in ("==", "===")) else "false")

    def value(self, node):
        tag = node[0]
        if tag in ("name", "member", "index", "call"):
            path = yield from self.path(node)
            return (yield from self.read(path))
        if tag == "literal":
            return Scalar(node[1])
        if tag == "choose":
            test = yield from self.value(node[1])
            return (yield from self.value(node[2] if self.condition(test) else node[3]))
        op = node[1]
        left = yield from self.value(node[2])
        if tag == "cast":
            if op == "Boolean" and isinstance(left, dict) and object_value(left):
                return Scalar("true")
            return Scalar(op + "(" + literal(left) + ")")
        if tag == "unary":
            if isinstance(left, dict) and object_value(left):
                if op == "typeof":
                    return Scalar('"function"' if kind(left) in ("Function", "Callable") else '"object"')
                if op == "!":
                    return Scalar("false")
                if op == "void":
                    return Scalar("undefined")
            return Scalar("(" + op + " " + literal(left) + ")")
        if op == "&&":
            return (yield from self.value(node[3])) if self.condition(left) else left
        if op == "||":
            return left if self.condition(left) else (yield from self.value(node[3]))
        return self.binary(op, left, (yield from self.value(node[3])))


def evaluate(expression):
    program = compiler()
    state = Evaluation(program)
    value = yield from state.value(parse(program, expression))
    return materialize(value, program)


def target(expression):
    program = compiler()
    state = Evaluation(program)
    node = parse(program, expression)
    if node[0] not in ("name", "member", "index"):
        raise ValueError("Set Value needs a variable, field or indexed element.")
    return (yield from state.path(node))
