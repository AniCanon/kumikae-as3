"""Drive the mobile debugger over the same stdio transport Rider uses."""
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time
import unittest

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
from mobile_debug_session import MobileSession
from web_debug_adapter import read_packet

sys.path.insert(0, str(TOOLS.parents[2] / "compiler/tests"))
from debugger_godot import make_project
from debugger_worker_threads import SOURCE as WORKER_SOURCE

GODOT = os.environ.get("KAS3_TEST_GODOT")
EXTENSION = os.environ.get("KAS3_TEST_EXTENSION")
LAUNCH_DEBUG_GAME = (
    f"import os,sys; sys.path.insert(0,{str(TOOLS)!r}); from mobile_launch import debug_args; "
    "os.execv(sys.argv[1], [sys.argv[1], '--path', sys.argv[2], '--headless', "
    "'--max-fps','120','--quit-after','600', *debug_args('127.0.0.1', ['--','--kas3-debug'])])"
)


class Client:
    def __init__(self, project, godot, child):
        command = [sys.executable, "-I", "-u", str(TOOLS / "mobile_debug_adapter.py"),
                   "--project", str(project), "--godot", godot, "--", *child]
        self.proc = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.packets = queue.Queue()
        self.transcript = []
        self.seq = 0
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        while True:
            packet = read_packet(self.proc.stdout)
            self.packets.put(packet)
            if packet is None:
                return

    def close(self):
        if self.proc.poll() is None:
            self.proc.terminate()
        self.proc.wait(timeout=8)
        for stream in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
            stream.close()

    def expect(self, predicate):
        deadline = time.monotonic() + 15
        while True:
            try:
                packet = self.packets.get(timeout=max(0, deadline - time.monotonic()))
            except queue.Empty:
                raise AssertionError(f"Timed out with debugger transcript: {self.transcript}") from None
            if packet is None:
                raise AssertionError(self.proc.stderr.read().decode())
            self.transcript.append(packet)
            if packet.get("success") is False:
                raise AssertionError(packet.get("message"))
            if predicate(packet):
                return packet.get("body", {})
            if packet.get("event") == "terminated":
                raise AssertionError(str(self.transcript))

    def request(self, command, **args):
        self.seq += 1
        data = json.dumps(dict(type="request", seq=self.seq, command=command, arguments=args)).encode()
        self.proc.stdin.write(f"Content-Length: {len(data)}\r\n\r\n".encode() + data)
        self.proc.stdin.flush()
        return self.expect(lambda p: p.get("request_seq") == self.seq)

    def event(self, name):
        return self.expect(lambda p: p.get("event") == name)


class MobileSessionTests(unittest.TestCase):
    def test_reconcile_breakpoints_changed_while_building(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "Game.as"
            source.touch()
            sent = []
            session = MobileSession(tmp, None, None, lambda *cmd: sent.append(cmd))
            session.line_base = 0
            def set_lines(*lines):
                return session.set_breakpoints({"source": {"path": str(source)}, "breakpoints": [{"line": n} for n in lines]})
            self.assertTrue(set_lines(1)["breakpoints"][0]["verified"])
            session.seeded = session.breakpoints.copy()
            set_lines(3)
            session.receive("connected", 0, [])
            self.assertEqual(sent, [("breakpoint", 1, ["res://Game.as", 2, False]),
                                    ("breakpoint", 1, ["res://Game.as", 4, True])])

    @unittest.skipUnless(GODOT, "set KAS3_TEST_GODOT to run build cancellation against the real debugger peer")
    def test_cancel_build_terminates_the_owned_launcher(self):
        with tempfile.TemporaryDirectory() as tmp:
            stopped = Path(tmp) / "stopped"
            program = ("import pathlib,signal,sys,time\n"
                       "def stop(*args):\n pathlib.Path(sys.argv[1]).touch()\n sys.exit(0)\n"
                       "signal.signal(signal.SIGTERM,stop)\nprint('Building test game',flush=True)\ntime.sleep(60)")
            client = Client(tmp, GODOT, [sys.executable, "-c", program, str(stopped)])
            self.addCleanup(client.close)
            client.request("launch")
            client.request("configurationDone")
            client.expect(lambda p: p.get("body", {}).get("output", "").startswith("Building test game"))
            client.request("disconnect")
            client.event("terminated")
            self.assertTrue(stopped.is_file())
            self.assertEqual(client.proc.wait(timeout=3), 0)

    def test_disconnect_before_configuration_never_deploys(self):
        with tempfile.TemporaryDirectory() as tmp:
            client = Client(tmp, "/missing/godot", ["/missing/launcher"])
            self.addCleanup(client.close)
            client.request("initialize")
            client.request("launch")
            client.request("disconnect")
            client.event("terminated")
            self.assertEqual(client.proc.wait(timeout=3), 0)


@unittest.skipUnless(GODOT and EXTENSION, "set KAS3_TEST_GODOT and KAS3_TEST_EXTENSION for live AS3 stepping")
class MobileAdapterIntegration(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.project = Path(temporary.name)
        make_project(self.project, EXTENSION)
        self.source = self.project / "DebugProbe.as"
        self.client = Client(self.project, GODOT, [sys.executable, "-c", LAUNCH_DEBUG_GAME, GODOT, str(self.project)])
        self.addCleanup(self.client.close)

    def line(self, text):
        return next(i for i, s in enumerate(self.source.read_text().splitlines(), 1) if text in s)

    def start(self, line):
        self.client.request("initialize")
        self.client.request("launch")
        self.client.request("setBreakpoints", source={"path": str(self.source)}, breakpoints=[{"line": line}])
        self.client.request("configurationDone")
        return self.client.event("stopped")["threadId"]

    def frame_at(self, thread, line):
        frame = self.client.request("stackTrace", threadId=thread)["stackFrames"][0]
        self.assertEqual((frame["line"], frame["source"]["path"]), (line, str(self.source)))
        return frame["id"]

    def test_startup_breakpoint_scopes_dynamic_breakpoint_and_step(self):
        stop, step, resume = (self.line(text) for text in ("marker +=", "await Task", 'trace("finished"'))
        thread = self.start(stop)
        frame = self.frame_at(thread, stop)
        scopes = self.client.request("scopes", frameId=frame)["scopes"]
        ref = next(s["variablesReference"] for s in scopes if s["name"] == "Locals")
        variables = self.client.request("variables", variablesReference=ref)["variables"]
        self.assertEqual(next(v["value"] for v in variables if v["name"] == "saved"), "10")
        self.assertEqual(self.client.request("evaluate", frameId=frame, expression="saved", context="hover")["result"], "10")
        members = self.client.request("evaluate", frameId=frame, expression="this.marker", context="watch")
        self.assertEqual(members["result"], "7")
        self.client.request("next", threadId=thread)
        self.client.event("stopped")
        self.frame_at(thread, step)
        self.client.request("setBreakpoints", source={"path": str(self.source)}, breakpoints=[{"line": resume}])
        self.client.request("continue", threadId=thread)
        self.client.event("stopped")
        self.frame_at(thread, resume)
        self.client.request("disconnect")
        self.assertEqual(self.client.proc.wait(timeout=5), 0)

    def test_inspect_watch_and_edit_real_paused_game(self):
        script = self.source.read_text().replace("import godot.Node;", "import godot.Node; import godot.ColorRect;")
        fields = """public var marker:int = 7;
        public var widget:ColorRect;
        public var other:Node;
        public var scratch:* = 1;
        public var scores:Vector.<int> = new Vector.<int>();"""
        setup = """widget = new ColorRect();
            widget.name = "Before";
            addChild(widget);
            scores.push(3);
            work(2, 0.01);"""
        script = script.replace("var unused:int", "const unused:int")
        self.source.write_text(script.replace("public var marker:int = 7;", fields).replace("work(2, 0.01);", setup))
        line = self.line("marker +=")
        thread = self.start(line)
        frame = self.frame_at(thread, line)
        scopes = self.client.request("scopes", frameId=frame)["scopes"]
        locals_ref = next(s["variablesReference"] for s in scopes if s["name"] == "Locals")
        def children(ref):
            return {v["name"]: v for v in self.client.request("variables", variablesReference=ref)["variables"]}
        def watch(expr):
            return self.client.request("evaluate", expression=expr, frameId=frame, context="watch")
        locals_by_name = children(locals_ref)
        self.assertIn("readOnly", locals_by_name["unused"]["presentationHint"]["attributes"])
        with self.assertRaisesRegex(AssertionError, "read-only"):
            self.client.request("setVariable", variablesReference=locals_ref, name="unused", value="4")
        self_object = locals_by_name["this"]
        self.assertTrue(self_object["variablesReference"], self_object)
        self.assertEqual(self_object["type"], "DebugProbe")
        fields = children(self_object["variablesReference"])
        self.assertEqual(fields["widget"]["type"], "ColorRect")
        self.assertTrue(fields["widget"]["variablesReference"])
        self.assertEqual(children(fields["widget"]["variablesReference"])["name"]["evaluateName"], "this.widget.name")
        array = watch("scores")["variablesReference"]
        self.assertEqual(children(array)["[0]"]["value"], "3")
        self.client.request("setVariable", variablesReference=array, name="[0]", value="saved + 1")
        self.assertEqual(watch("scores[0]")["result"], "11")
        self.assertEqual(watch("widget.getChildCount()")["result"], "0")
        self.assertIn("Before", watch("widget.getParent().getChild(0).name")["result"])
        self.client.request("setExpression", frameId=frame, expression="widget.color.a", value="0.25")
        self.assertEqual(float(watch("widget.color.a")["result"]), 0.25)
        self.client.request("setExpression", frameId=frame, expression="delay", value="NaN")
        self.assertEqual(watch("delay !== delay")["result"], "true")
        self.client.request("setExpression", frameId=frame, expression="scratch", value="undefined")
        self.assertEqual(watch("typeof scratch")["result"], "undefined")
        self.client.request("setVariable", variablesReference=self_object["variablesReference"], name="other", value="widget")
        self.assertIn("Before", watch("other.name")["result"])
        with self.assertRaisesRegex(AssertionError, "does not fit"):
            self.client.request("setExpression", frameId=frame, expression="widget", value="widget.getParent()")
        self.assertEqual(watch("other === widget")["result"], "true")
        self.assertEqual(watch("saved + this.marker * 2")["result"], "24")
        self.client.request("setVariable", variablesReference=locals_ref, name="saved", value="this.marker + 30")
        self.client.request("setExpression", frameId=frame, expression="widget.name", value='"After"')
        self.client.request("setVariable", variablesReference=self_object["variablesReference"], name="marker", value="11")
        self.assertEqual(watch("saved")["result"], "37")
        self.assertIn("After", watch("widget.name")["result"])
        self.client.request("setExpression", frameId=frame, expression="delay", value="0.012345678901234567")
        self.assertEqual(watch("delay == 0.012345678901234567")["result"], "true")
        self.client.request("next", threadId=thread)
        self.client.event("stopped")
        frame = self.frame_at(thread, self.line("await Task"))
        self.assertEqual(watch("this.marker")["result"], "12")
        self.assertEqual(watch("saved")["result"], "37")

    def test_parked_mailbox_edits_resume_in_the_worker(self):
        self.source.write_text(WORKER_SOURCE)
        line = self.line("saved += calls;")
        thread = self.start(line)
        frame = self.frame_at(thread, line)
        def watch(expression):
            return self.client.request("evaluate", frameId=frame, expression=expression, context="watch")
        receiver = watch("this")
        self.assertEqual(receiver["type"], "Calculator")
        handle = receiver["variablesReference"]
        members = self.client.request("variables", variablesReference=handle)["variables"]
        self.assertEqual(next(v["value"] for v in members if v["name"] == "calls"), "1")
        self.assertEqual(watch("saved")["result"], "21")
        self.client.request("setVariable", variablesReference=handle, name="calls", value="value - 3")
        self.client.request("setExpression", frameId=frame, expression="saved", value="40")
        self.client.request("next", threadId=thread)
        self.client.event("stopped")
        frame = self.frame_at(thread, line + 1)
        self.assertEqual(watch("saved")["result"], "44")
        self.assertEqual(watch("this.calls")["result"], "4")
        with self.assertRaisesRegex(AssertionError, "unavailable"):
            self.client.request("variables", variablesReference=handle)
        self.client.request("continue", threadId=thread)
        self.client.expect(lambda p: "mail returned 44" in p.get("body", {}).get("output", ""))

    def test_native_property_names_with_digits(self):
        script = self.source.read_text().replace("import godot.Node;", "import godot.Node; import godot.StandardMaterial3D;")
        self.source.write_text(script.replace("public var marker:int = 7;",
                                              "public var marker:int = 7; public var material:StandardMaterial3D;")
                               .replace("work(2, 0.01);", "material = new StandardMaterial3D(); work(2, 0.01);"))
        line = self.line("marker +=")
        frame = self.frame_at(self.start(line), line)

        def watch(expr):
            return self.client.request("evaluate", expression=expr, frameId=frame, context="watch")

        ref = watch("material")["variablesReference"]
        rows = self.client.request("variables", variablesReference=ref, count=512)["variables"]
        names = {row["name"] for row in rows}
        self.assertIn("uv1Scale", names)
        self.assertIn("detailUVLayer", names)
        self.assertEqual(float(watch("material.uv1Scale.x")["result"]), 1.0)
        self.client.request("setExpression", frameId=frame, expression="material.uv1Scale.x", value="2.5")
        self.assertEqual(float(watch("material.uv1Scale.x")["result"]), 2.5)
        self.client.request("setVariable", variablesReference=ref, name="detailUVLayer", value="1")
        self.assertEqual(watch("material.detailUVLayer")["result"], "1")
        self.assertEqual(watch("material.detailUvLayer")["result"], "1")
        self.assertEqual(float(watch("material.uv1_scale.x")["result"]), 2.5)

    def test_step_into_and_out_of_nested_as3_call(self):
        code = self.source.read_text().replace("marker += 1;", "marker += increment(id);", 1)
        code = code.replace("        override public function _process", """        private function increment(id:int):int {
            var result:int = id * 2;
            return result;
        }
        override public function _process""")
        self.source.write_text(code)
        thread = self.start(self.line("marker += increment"))
        self.client.request("stepIn", threadId=thread)
        self.client.event("stopped")
        self.frame_at(thread, self.line("var result"))
        self.client.request("stepOut", threadId=thread)
        self.client.event("stopped")
        self.frame_at(thread, self.line("await Task"))
        self.client.request("disconnect")
        self.assertEqual(self.client.proc.wait(timeout=5), 0)
