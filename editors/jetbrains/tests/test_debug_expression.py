"""Watch and edit expressions read live frame paths and compute with the host AS3 compiler."""
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from mobile_debug_expression import MethodCall, compiler, evaluate, target


def drive(job, data):
    reads = []
    value = None
    while True:
        try:
            path = job.send(value)
        except StopIteration as done:
            return done.value, reads
        reads.append(path)
        value = data[path]


@unittest.skipUnless(Path(compiler()).is_file(), "Build kas3c to run the compiler-backed debugger tests")
class DebugExpressionTest(unittest.TestCase):
    def test_reads_only_selected_paths_and_preserves_object_lvalues(self):
        hero = {"name": "card", "type": "Hero", "value": "<Hero>", "expandable": True}
        depth = {"name": "n", "type": "int", "value": "1", "raw": 1}
        data = {("n",): depth, ("this", "cards"): {"type": "Vector.<Hero>"}, ("this", "cards", 2): hero}
        expression = "n > 0 ? this.cards[n + 1] : absent"
        result, reads = drive(evaluate(expression), data)
        self.assertEqual(reads, [("n",), ("this", "cards"), ("this", "cards", 2)])
        self.assertEqual(result["type"], "Hero")
        self.assertEqual(result["path"], ("this", "cards", 2))
        path, reads = drive(target("this.cards[n + 1].title"), data)
        self.assertEqual(path, ("this", "cards", 2, "title"))
        self.assertEqual(reads, [("n",), ("this", "cards")])

    def test_operators_use_as3_types_and_short_circuit(self):
        examples = {
            'false && missing.value': False,
            'true || missing.value': True,
            'null == undefined': True,
            'null === undefined': False,
            '"2" + 3 * 2': "26",
            '"2" === 2': False,
            '"2" == 2': True,
            '2 !== true': True,
            'false == null': False,
            'true ? 1 : x.remove()': 1,
            'int(-1) >>> 1': 2147483647,
            'Int64("9007199254740993") + 1': 9007199254740994,
            '5.5 % 2': 1.5,
            'typeof null': "object",
            'Number("1.25") + 1': 2.25,
        }
        for expression, expected in examples.items():
            with self.subTest(expression=expression):
                result, reads = drive(evaluate(expression), {})
                self.assertEqual(result["raw"], expected)
                self.assertEqual(reads, [])

    def test_values_preserve_strings_and_negative_zero(self):
        value = drive(evaluate('-0.0'), {})[0]
        self.assertEqual(math.copysign(1, value["raw"]), -1)
        value = drive(evaluate(r'"a\n\u0000b"'), {})[0]
        self.assertEqual(value["raw"], "a\n\0b")

    def test_native_queries_are_resolved_on_the_paused_target(self):
        path = ("roster", MethodCall("getChild", (2.0,)), "name")
        name = {"type": "StringName", "raw": "Hero", "value": "Hero"}
        index = {"type": "int", "raw": 1, "value": "1"}
        value, reads = drive(evaluate('roster.getChild(i + 1).name'), {path: name, ("i",): index})
        self.assertEqual(reads, [("i",), path])
        self.assertEqual(value["raw"], "Hero")
        with self.assertRaises(ValueError):
            drive(target("roster.getChildCount()"), {})

    def test_native_scalar_types_and_function_identity(self):
        values = {
            ("path",): {"type": "NodePath", "value": "root/World", "raw": "root/World"},
            ("name",): {"type": "StringName", "value": "World", "raw": "World"},
            ("fn",): {"type": "Function", "value": "Function", "identity": "fn42"},
            ("cb",): {"type": "Callable", "value": "native call"},
            ("onReady",): {"type": "Signal", "value": "node::ready"},
            ("a",): {"type": "Hero", "identity": "r1"}, ("b",): {"type": "Hero", "identity": "r1"},
            ("c",): {"type": "Hero", "identity": "r2"},
            ("empty",): {"type": "Hero", "raw": None, "value": "null"},
        }
        for expr, expected in (('path + "/" + name', "root/World/World"), ('typeof fn', "function"),
                               ('typeof cb', 'function'), ('typeof onReady', 'object'), ('Boolean(onReady)', True),
                               ('a === b', True), ('a == c', False), ('empty == undefined', True),
                               ('a === empty', False), ('empty || a', "r1")):
            with self.subTest(expr=expr):
                result = drive(evaluate(expr), values)[0]
                self.assertEqual(result.get("identity", result.get("raw")), expected)
        result = drive(evaluate("fn ? b : c"), values)[0]
        self.assertEqual(result["path"], ("b",))

    def test_native_query_cache_validates_distinct_wire_types(self):
        expr = "roster.getChildCount(true) + roster.getChildCount(1)"
        job = evaluate(expr)
        self.assertEqual(next(job), ("roster", MethodCall("getChildCount", (True,))))
        path = job.send({"type": "Int64", "raw": 3, "value": "3"})
        self.assertEqual(path, ("roster", MethodCall("getChildCount", (1,))))
        self.assertIs(type(path[-1].args[0]), int)
        self.assertNotEqual(MethodCall("f", (True,)), MethodCall("f", (1,)))
        self.assertNotEqual(MethodCall("f", (1.0,)), MethodCall("f", (1,)))
        path = next(evaluate('roster.hasNode(Number("Infinity"))'))
        self.assertEqual(path[-1].args, (math.inf,))
        with self.assertRaisesRegex(ValueError, "index"):
            drive(evaluate("a[Infinity]"), {})
        with self.assertRaisesRegex(ValueError, "(arguments|query)"):
            drive(evaluate("roster.getChild(1,2,3,4,5,6,7,8,9)"), {})

    def test_native_value_equality_never_compares_display_strings_or_object_ids(self):
        values = {("a",): {"type": "Array", "identity": "1", "valueEquality": True},
                  ("b",): {"type": "Array", "identity": "2", "valueEquality": True}}
        with self.assertRaisesRegex(ValueError, "value"):
            drive(evaluate("a === b"), values)

    def test_set_targets_and_unsupported_syntax_diagnose_before_any_frame_read(self):
        for text in ("i++", "sideEffect()", "i = 1", "x["):
            with self.subTest(text=text), self.assertRaises(ValueError):
                drive(evaluate(text), {})
        with self.assertRaises(ValueError):
            drive(target("i + 1"), {})
