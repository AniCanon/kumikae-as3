"""Watch and edit expressions read live frame paths and compute with the host AS3 compiler."""
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from mobile_debug_expression import compiler, evaluate, target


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
        data = {("n",): depth, ("this", "cards", 2): hero}
        expression = "n > 0 ? this.cards[n + 1] : absent"
        result, reads = drive(evaluate(expression), data)
        self.assertEqual(reads, [("n",), ("this", "cards", 2)])
        self.assertEqual(result["type"], "Hero")
        self.assertEqual(result["path"], ("this", "cards", 2))
        path, reads = drive(target("this.cards[n + 1].title"), data)
        self.assertEqual(path, ("this", "cards", 2, "title"))
        self.assertEqual(reads, [("n",)])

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
        from mobile_debug_expression import MethodCall
        path = ("roster", MethodCall("getChild", (2,)), "name")
        name = {"type": "StringName", "raw": "Hero", "value": "Hero"}
        index = {"type": "int", "raw": 1, "value": "1"}
        value, reads = drive(evaluate('roster.getChild(i + 1).name'), {path: name, ("i",): index})
        self.assertEqual(reads, [("i",), path])
        self.assertEqual(value["raw"], "Hero")
        with self.assertRaises(ValueError):
            drive(target("roster.getChildCount()"), {})

    def test_set_targets_and_unsupported_syntax_diagnose_before_any_frame_read(self):
        for text in ("i++", "sideEffect()", "i = 1", "x["):
            with self.subTest(text=text), self.assertRaises(ValueError):
                drive(evaluate(text), {})
        with self.assertRaises(ValueError):
            drive(target("i + 1"), {})
