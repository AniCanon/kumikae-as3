"""Debugger handle lifetime, lazy pagination and request ordering at overlapping stops."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from mobile_debug_session import MobileSession


class InspectionTests(unittest.TestCase):
    def setUp(self):
        self.sent, self.replies, self.events = [], [], []
        self.session = MobileSession(".", lambda *args: self.events.append(args),
                                     lambda req, body=None, error=None: self.replies.append((body, error)),
                                     lambda *args: self.sent.append(args))
        self.frame, self.locals = self.make_stop(1, 11)

    def make_stop(self, thread, generation):
        self.session.receive("kas3_inspect:ready", thread, [{"stop": generation}])
        self.session.receive("debug_enter", thread, [True, "breakpoint"])
        self.session.receive("stack_dump", thread, [1, "res://DebugProbe.as", 4, "f"])
        frame = self.session.stops[thread].frames[0]["id"]
        self.request("scopes", frameId=frame)
        return frame, self.replies[-1][0]["scopes"][0]["variablesReference"]

    def request(self, command, **args):
        self.session.request({"command": command, "arguments": args})

    def result(self, thread, **body):
        command, wire_thread, data = self.sent[-1]
        self.assertEqual((command, wire_thread), ("kas3_inspect:request", thread))
        self.session.receive("kas3_inspect:result", thread, [dict(body, id=data[0]["id"], ok=True)])

    def test_scopes_and_nested_values_expire_on_resume(self):
        self.request("variables", variablesReference=self.locals)
        self.result(1, variables=[{"name": "box", "key": "box", "type": "Box", "value": "<Box>",
                                   "expandable": True, "writable": False}], total=1)
        box = self.replies[-1][0]["variables"][0]
        self.assertEqual(box["evaluateName"], "box")
        self.assertEqual(box["presentationHint"]["attributes"], ["readOnly"])
        self.request("variables", variablesReference=box["variablesReference"])
        request = self.sent[-1][2][0]
        self.assertEqual((request["frame"], request["stop"], tuple(request["path"])), (0, 11, ("locals", "box")))
        self.request("continue", threadId=1)
        self.assertIn("resumed", self.replies[-2][1])
        self.session.receive("debug_exit", 1, [])
        self.make_stop(1, 12)
        replies = len(self.replies)
        self.session.receive("kas3_inspect:result", 1, [{"id": request["id"], "ok": True, "variables": [], "total": 0}])
        self.assertEqual(len(self.replies), replies)
        self.request("variables", variablesReference=box["variablesReference"])
        self.assertTrue(self.replies[-1][1])

    def test_paging_requests_only_visible_elements_and_preserves_indexed_paths(self):
        self.request("variables", variablesReference=self.locals)
        self.result(1, variables=[{"name": "a", "key": "a", "type": "Vector.<int>", "value": "(10000)",
                                  "expandable": True, "writable": True, "indexedVariables": 10000}], total=1)
        array = self.replies[-1][0]["variables"][0]
        self.request("variables", variablesReference=array["variablesReference"])
        self.result(1, variables=[], total=10000)
        groups = self.replies[-1][0]["variables"]
        self.assertEqual(len(groups), 100)
        self.request("variables", variablesReference=groups[50]["variablesReference"], start=10, count=1)
        request = self.sent[-1][2][0]
        self.assertEqual((request["start"], request["count"]), (5010, 1))
        self.result(1, variables=[{"name": "[5010]", "key": 5010, "value": "4", "type": "int"}], total=10000)
        self.assertEqual(self.replies[-1][0]["variables"][0]["evaluateName"], "a[5010]")

    def test_requested_page_crossing_wire_limit_returns_real_children(self):
        self.request("variables", variablesReference=self.locals, start=20, count=513)
        self.result(1, variables=[{"name": f"item{i}", "type": "int", "value": str(i)} for i in range(20, 532)], total=1000)
        request = self.sent[-1][2][0]
        self.assertEqual((request["start"], request["count"]), (532, 1))
        self.result(1, variables=[{"name": "item532", "type": "int", "value": "532"}], total=1000)
        items = self.replies[-1][0]["variables"]
        self.assertEqual((len(items), items[0]["evaluateName"], items[-1]["evaluateName"]), (513, "item20", "item532"))

    def test_multiple_frames_and_stops_route_to_the_matching_request(self):
        _, locals2 = self.make_stop(2, 30)
        self.request("variables", variablesReference=self.locals)
        first = self.sent[-1][2][0]
        self.request("variables", variablesReference=locals2)
        second = self.sent[-1][2][0]
        self.assertNotEqual(first["id"], second["id"])
        self.result(2, variables=[], total=0)
        self.session.receive("kas3_inspect:result", 1, [{"id": first["id"], "ok": False, "error": "Expired."}])
        self.assertEqual(self.replies[-2:], [({"variables": []}, None), (None, "Expired.")])

    def test_legacy_runtime_remains_read_only(self):
        self.session.receive("debug_exit", 1, [])
        self.session.receive("debug_enter", 1, [True, "breakpoint"])
        self.session.receive("stack_dump", 1, [1, "res://DebugProbe.as", 4, "f"])
        frame = self.session.stops[1].frames[0]["id"]
        self.request("setExpression", expression="i", value="2", frameId=frame)
        self.assertIn("read-only", self.replies[-1][1])
