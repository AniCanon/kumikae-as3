"""Web debug export and DAP regressions."""
from pathlib import Path
import json
import os
import signal
import subprocess
import time
import threading
from urllib.error import HTTPError
from urllib.request import Request, urlopen
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
import game_export
from web_debug_adapter import read_packet
from web_debug_preview import DebugPreview
from web_debug_session import WebSession


class WebDebuggerTest(unittest.TestCase):
    def test_debug_preset_is_scoped_and_requires_both_backends(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp)
            kit = stage / "kit"
            (kit / "web").mkdir(parents=True)
            cfg = stage / "export_presets.cfg"
            cfg.write_text('[preset.0]\nname="First"\nplatform="Web"\ncustom_features="keep"\n'
                           '[preset.1]\nname="Chosen"\nplatform="Web"\ncustom_features="second"\n')
            with self.assertRaisesRegex(ValueError, "kas3_worker_debug_jspi"):
                game_export.stage_web_debug(stage, kit, "Chosen")
            (stage / "kas3.gdextension").write_text('[libraries]\nweb.wasm32 = "res://bin/web/libkas3_godot.wasm"\n')
            (kit / "web/libkas3_godot_debug.wasm").write_bytes(b"debug")
            for backend in ("jspi", "asyncify"):
                (kit / f"web/kas3_worker_debug_{backend}.js").write_text(backend)
            game_export.stage_web_debug(stage, kit, "Chosen")
            game_export.stage_web_debug(stage, kit, "Chosen")
            descriptor = (stage / "kas3.gdextension").read_text()
            self.assertLess(descriptor.index("web.debug.kas3_source_debug"), descriptor.index("web.wasm32"))
            self.assertEqual(b"debug", (stage / "bin/web/libkas3_godot_debug.wasm").read_bytes())
            self.assertEqual("keep", game_export.preset_sections(stage)["preset.0"]["custom_features"])
            self.assertEqual("second,kas3_source_debug", game_export.preset_sections(stage)["preset.1"]["custom_features"])
            self.assertEqual("asyncify", (stage / "bin/web/kas3_worker_debug_asyncify.js").read_text())

    @unittest.skipUnless(os.name == "posix", "POSIX IDE termination signals")
    def test_rider_stop_tolerates_an_interrupt_while_waiting_for_the_browser(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            game = root / "game"
            game.mkdir()
            (game / "kas3.gdextension").write_text("[libraries]\n")
            preset = '[preset.0]\nname="Web"\nplatform="Web"\n[preset.0.options]\nvariant/thread_support=true\n'
            (game / "export_presets.cfg").write_text(preset)
            kit = root / "kit/web"
            kit.mkdir(parents=True)
            for name in ("kas3_worker.js", "libkas3_godot_debug.wasm", "kas3_worker_debug_jspi.js", "kas3_worker_debug_asyncify.js"):
                (kit / name).touch()
            (kit.parent / game_export.host_extension()[1]).touch()
            godot = root / "godot"
            godot.write_text('#!/bin/sh\nfor arg do product=$arg; done\necho "<head></head>" > "$product"\n'
                             'touch "$(dirname "$product")/libkas3_godot_debug.wasm"\n')
            godot.chmod(0o755)
            process = subprocess.Popen([sys.executable, "-I", "-u", TOOLS / "web_debug_adapter.py", game, kit.parent, godot, "Web"],
                                       env=dict(os.environ, TMPDIR=tmp, BROWSER="/usr/bin/true %s"),
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            def request(seq, command):
                content = json.dumps({"type": "request", "seq": seq, "command": command}).encode()
                process.stdin.write(f"Content-Length: {len(content)}\r\n\r\n".encode() + content)
                process.stdin.flush()
            try:
                request(1, "launch")
                request(2, "configurationDone")
                while True:
                    packet = read_packet(process.stdout)
                    self.assertIsNotNone(packet)
                    self.assertNotEqual(packet.get("event"), "terminated", "the vanilla Web preset failed to launch")
                    output = packet.get("body", {}).get("output", "")
                    if output.startswith("Web worker debugger: "):
                        with urlopen(output.split(": ", 1)[1].strip(), timeout=3) as reply:
                            self.assertIn(b"kumikae-worker-debug", reply.read())
                        break
                self.assertEqual(preset, (game / "export_presets.cfg").read_text())
                request(3, "disconnect")
                while read_packet(process.stdout).get("event") != "terminated":
                    pass
                # Rider can signal its DAP subprocess after the disconnect response.
                time.sleep(.1)
                process.send_signal(signal.SIGINT)
                process.wait(timeout=3)
                self.assertFalse(list(root.glob("kumikae-web-debug-*")))
            finally:
                if process.poll() is None:
                    process.kill()
                process.wait()
                process.stdin.close()
                process.stdout.close()
                process.stderr.close()

    def test_page_replacement_and_same_origin_worker_control(self):
        with tempfile.TemporaryDirectory() as tmp:
            project = Path(tmp)
            page = project / "index.html"
            page.write_text("<html><head></head></html>")
            source = project / "Job.as"
            source.write_text("package {}")
            session = WebSession(project, lambda *_: None, lambda *_: None)
            session.request("setBreakpoints", {"source": {"path": str(source)}, "breakpoints": [{"line": 1}]})
            preview = DebugPreview(page, False, session)
            thread = threading.Thread(target=preview.server.serve_forever)
            thread.start()
            def post(token, origin, events):
                return urlopen(Request(preview.origin + "/__kas3_worker_debug", method="POST",
                               data=json.dumps(events).encode(), headers={"Origin": origin, "X-Kumikae-Session": token}))
            try:
                with urlopen(preview.origin) as reply:
                    self.assertIn(b'res://Job.as', reply.read())
                token = preview.token
                with self.assertRaises(HTTPError) as cross:
                    post(token, "https://elsewhere.example", [])
                self.assertEqual(403, cross.exception.code)
                with post(token, preview.origin, [{"kind": "ready", "worker": "1", "backend": "asyncify"}]) as reply:
                    self.assertIn({"kind": "ping"}, json.load(reply))
                self.assertEqual(1, len(session.request("threads", {})["threads"]))
                with urlopen(preview.origin) as reply:
                    self.assertNotEqual(token, preview.token)
                self.assertEqual([], session.request("threads", {})["threads"])
                with self.assertRaises(HTTPError) as expired:
                    post(token, preview.origin, [])
                self.assertEqual(403, expired.exception.code)
                preview.closing.set()
                with post(preview.token, preview.origin, []) as reply:
                    self.assertEqual([{"kind": "disconnect"}], json.load(reply))
            finally:
                preview.close()
                thread.join()

    def test_independent_stops_and_expired_frame_references(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "Job.as"
            source.write_text("one\ntwo\n")
            events, commands = [], []
            session = WebSession(root, lambda name, body: events.append((name, body)), commands.append)
            def request(name, **args):
                return session.request(name, args)
            for worker in ("a", "b"):
                session.receive(dict(kind="ready", worker=worker, backend="jspi"))
                session.receive(dict(kind="stopped", worker=worker, stop=1, request=3, reason="breakpoint",
                                     frames=[dict(source="res://Job.as", function="Job/work", line=2,
                                                  locals={"value": 0}, members={"counter": 12})]))
            first, second = [t["id"] for t in request("threads")["threads"]]
            self.assertEqual(1, first)
            frame = request("stackTrace", threadId=1)["stackFrames"][0]
            self.assertEqual(str(source.resolve()), frame["source"]["path"])
            scope = request("scopes", frameId=frame["id"])["scopes"][0]
            values = request("variables", variablesReference=scope["variablesReference"])["variables"]
            self.assertEqual("0", values[0]["value"])
            request("next", threadId=1)
            self.assertEqual(dict(kind="step", worker="a", stop=1, mode="over"), commands[-1])
            session.receive(dict(kind="stopped", worker="a", stop=2, request=3, reason="step", frames=[]))
            session.receive(dict(kind="continued", worker="a", stop=1))
            self.assertEqual("step", events[-1][1]["reason"])
            with self.assertRaises(ValueError):
                request("scopes", frameId=frame["id"])
            self.assertEqual(1, len(request("stackTrace", threadId=second)["stackFrames"]))
            result = request("setBreakpoints", source=dict(path=str(source)), breakpoints=[dict(line=2)])
            self.assertTrue(result["breakpoints"][0]["verified"])
            self.assertEqual([{"source": "res://Job.as", "line": 2}], commands[-1]["breakpoints"])
            request("setBreakpoints", source=dict(path=str(source)), breakpoints=[])
            self.assertEqual([], commands[-1]["breakpoints"])
