"""Native dictionary keys retain their identity across the Godot and DAP transports."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_mobile_debug_adapter as adapter
from mobile_debug_session import MobileSession


class DictionaryReplies(unittest.TestCase):
    def test_malformed_descriptor_fails_only_its_request(self):
        replies, sent = [], []
        session = MobileSession(".", lambda *a: None, lambda req, body=None, error=None: replies.append((req, body, error)),
                                lambda *a: sent.append(a))
        session.receive("kas3_inspect:ready", 1, [{"stop": 8}])
        session.receive("debug_enter", 1, [True, "breakpoint"])
        session.receive("stack_dump", 1, [1, "res://Debug.as", 4, "go"])
        session.request({"command": "scopes", "arguments": {"frameId": session.stops[1].frames[0]["id"]}})
        ref = replies[-1][1]["scopes"][0]["variablesReference"]
        for seq in (2, 3):
            session.request({"seq": seq, "command": "variables", "arguments": {"variablesReference": ref}})
        session.receive("kas3_inspect:result", 1, [{"id": sent[-1][2][0]["id"], "ok": True, "variables": [{}]}])
        self.assertEqual(replies[-1][0]["seq"], 2)
        self.assertTrue(replies[-1][2])
        session.receive("kas3_inspect:result", 1, [{"id": sent[-1][2][0]["id"], "ok": True, "variables": []}])
        self.assertEqual(replies[-1][1], {"variables": []})


@unittest.skipUnless(adapter.GODOT and adapter.EXTENSION, "set KAS3_TEST_GODOT and KAS3_TEST_EXTENSION for live AS3 inspection")
class DictionaryIntegration(unittest.TestCase):
    def test_mixed_keys_are_distinct_and_unsupported_keys_are_read_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            project = Path(tmp)
            adapter.make_project(project, adapter.EXTENSION)
            source = project / "DebugProbe.as"
            source.write_text("""package {
    import godot.*;
    public class DebugProbe extends Node {
        override public function _ready():void {
            var data:GodotDictionary = getMeta("table") as GodotDictionary;
            trace(data.size());
        }
    }
}
""")
            scene = project / "main.tscn"
            scene.write_text(scene.read_text().replace('[node name="Probe"', '[ext_resource type="Script" path="res://seed.gd" id="2"]\n[node name="Probe"')
                             + '[node name="Seed" type="Node" parent="."]\nscript = ExtResource("2")\n')
            (project / "seed.gd").write_text("""extends Node
func _ready() -> void:
    var table := {1: "integer", 1.5: [2], 1.0: "float one", true: "boolean", Vector2i(2, 3): "vector", self: "node",
                  "[1]": "string", "plain": "text", 9007199254740992: "even", 9007199254740993: "odd"}
    get_parent().set_meta("table", table)
""")
            client = adapter.Client(project, adapter.GODOT, [sys.executable, "-c", adapter.LAUNCH_DEBUG_GAME, adapter.GODOT, tmp])
            self.addCleanup(client.close)
            client.request("initialize")
            client.request("launch")
            client.request("setBreakpoints", source={"path": str(source)}, breakpoints=[{"line": 6}])
            client.request("configurationDone")
            thread = client.event("stopped")["threadId"]
            frame = client.request("stackTrace", threadId=thread)["stackFrames"][0]["id"]
            def watch(expr):
                return client.request("evaluate", frameId=frame, expression=expr, context="watch")
            ref = watch("data")["variablesReference"]
            items = client.request("variables", variablesReference=ref)["variables"]
            self.assertEqual(len(items), 10)
            self.assertEqual(len({v["name"] for v in items}), len(items))
            supported = {v["value"]: v for v in items if "evaluateName" in v}
            self.assertEqual(set(supported), {"integer", "string", "text", "even", "odd"})
            for v in supported.values():
                self.assertEqual(watch(v["evaluateName"])["result"], v["value"])
            for v in items:
                if "evaluateName" in v:
                    continue
                self.assertEqual(v["variablesReference"], 0)
                self.assertIn("readOnly", v["presentationHint"]["attributes"])
                with self.assertRaisesRegex(AssertionError, "read-only"):
                    client.request("setVariable", variablesReference=ref, name=v["name"], value='"wrong"')
            for index in ("1.0", "1.5", "true"):
                with self.assertRaises(AssertionError):
                    client.request("setExpression", frameId=frame, expression=f"data[{index}]", value='"wrong"')
            for key in ("odd", "string"):
                client.request("setVariable", variablesReference=ref, name=supported[key]["name"], value='"edited"')
                self.assertEqual(watch(supported[key]["evaluateName"])["result"], "edited")
            self.assertEqual(watch(supported["even"]["evaluateName"])["result"], "even")
            self.assertEqual(watch(supported["integer"]["evaluateName"])["result"], "integer")
