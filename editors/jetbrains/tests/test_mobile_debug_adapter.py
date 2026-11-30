"""Run a real AS3 debug game through the same stdio transport Rider uses."""
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import unittest

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
from web_debug_adapter import read_packet

sys.path.insert(0, str(TOOLS.parents[2] / "compiler/tests"))
from debugger_godot import make_project

GODOT = os.environ.get("KAS3_TEST_GODOT")
EXTENSION = os.environ.get("KAS3_TEST_EXTENSION")


@unittest.skipUnless(GODOT and EXTENSION, "set KAS3_TEST_GODOT and KAS3_TEST_EXTENSION for live AS3 stepping")
class MobileAdapterIntegration(unittest.TestCase):
    def test_startup_breakpoint_scopes_dynamic_breakpoint_and_step(self):
        with tempfile.TemporaryDirectory() as temporary:
            project = Path(temporary)
            make_project(project, EXTENSION)
            source = project / "DebugProbe.as"
            lines = source.read_text().splitlines()
            stop = next(i for i, text in enumerate(lines, 1) if "marker +=" in text)
            step = next(i for i, text in enumerate(lines, 1) if "await Task" in text)
            resume = next(i for i, text in enumerate(lines, 1) if 'trace("finished"' in text)
            launcher = (
                "import json,os,sys; p=os.environ['KAS3_MOBILE_DEBUG_PORT']; "
                "b=json.loads(os.environ['KAS3_MOBILE_BREAKPOINTS']); "
                "os.execv(sys.argv[1], [sys.argv[1], '--path', sys.argv[2], '--headless', "
                "'--remote-debug', 'tcp://127.0.0.1:'+p, '--breakpoints', ','.join(b), "
                "'--max-fps','120','--quit-after','600','--','--kas3-debug'])"
            )
            command = [sys.executable, "-I", "-u", str(TOOLS / "mobile_debug_adapter.py"),
                       "--project", str(project), "--godot", GODOT, "--",
                       sys.executable, "-c", launcher, GODOT, str(project)]
            with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as proc:
                packets = queue.Queue()
                def read():
                    while True:
                        packet = read_packet(proc.stdout)
                        packets.put(packet)
                        if packet is None:
                            return
                threading.Thread(target=read, daemon=True).start()
                transcript = []
                def expect(predicate):
                    while True:
                        packet = packets.get(timeout=15)
                        self.assertIsNotNone(packet, proc.stderr.read().decode() if packet is None else "")
                        transcript.append(packet)
                        if predicate(packet):
                            return packet.get("body", {})
                        if packet.get("event") == "terminated":
                            self.fail(str(transcript))
                seq = 0
                def request(name, **args):
                    nonlocal seq
                    seq += 1
                    data = json.dumps(dict(type="request", seq=seq, command=name, arguments=args)).encode()
                    proc.stdin.write(f"Content-Length: {len(data)}\r\n\r\n".encode() + data)
                    proc.stdin.flush()
                    return expect(lambda p: p.get("request_seq") == seq and p["success"])
                try:
                    request("initialize")
                    request("launch")
                    request("setBreakpoints", source={"path": str(source)}, breakpoints=[{"line": stop}])
                    request("configurationDone")
                    thread = expect(lambda p: p.get("event") == "stopped")["threadId"]
                    def frame_at(line):
                        frame = request("stackTrace", threadId=thread)["stackFrames"][0]
                        self.assertEqual((frame["line"], frame["source"]["path"]), (line, str(source)))
                        return frame["id"]
                    frame = frame_at(stop)
                    scopes = request("scopes", frameId=frame)["scopes"]
                    ref = next(s["variablesReference"] for s in scopes if s["name"] == "Locals")
                    variables = request("variables", variablesReference=ref)["variables"]
                    self.assertEqual(next(v["value"] for v in variables if v["name"] == "saved"), "10")
                    request("next", threadId=thread)
                    expect(lambda p: p.get("event") == "stopped")
                    frame_at(step)
                    request("setBreakpoints", source={"path": str(source)}, breakpoints=[{"line": resume}])
                    request("continue", threadId=thread)
                    expect(lambda p: p.get("event") == "stopped")
                    frame_at(resume)
                    request("disconnect")
                    proc.wait(timeout=5)
                    self.assertEqual(proc.returncode, 0, proc.stderr.read().decode())
                finally:
                    if proc.poll() is None:
                        proc.terminate()
                        proc.wait(timeout=5)
