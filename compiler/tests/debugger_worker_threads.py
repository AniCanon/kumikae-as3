"""A real mailbox and pooled Task.run both stop inside the AS3 they execute."""
import os
import re
import time
import subprocess
import tempfile
from pathlib import Path

SOURCE = """package {
    import godot.Node;
    import kumikae.concurrent.Worker;
    public class DebugProbe extends Node {
        private var mailbox:Worker.<int,int>;
        override public function _ready():void {
            mailbox = new Worker.<int,int>(Calculator, reply, failed);
            mailbox.post(7);
            mailbox.close();
        }
        private function reply(id:uint, value:int):void {
            trace("mail returned", value);
            runJob();
        }
        private function failed(id:uint, message:String):void { trace("unexpected", message); }
        private async function runJob():void { trace("job returned", await Task.run(job, 5)); }
        private static function job(value:int):int {
            var saved:int = value * 4;
            saved += value;
            return saved;
        }
    }
}
interface Handles { function onMessage(value:int):int; }
class Calculator implements Handles {
    private var calls:int = 1;
    public function onMessage(value:int):int {
        var saved:int = value * 3;
        saved += calls;
        return saved;
    }
}
"""


# The two handlers cannot reach the breakpoint until both native threads have started.
TOGETHER = """package {
    import godot.Node;
    import kumikae.concurrent.AtomicInt;
    import kumikae.concurrent.Worker;
    public class DebugProbe extends Node {
        override public function _ready():void {
            var gate:AtomicInt = new AtomicInt();
            spawn(gate, 7);
            spawn(gate, 11);
        }
        private function spawn(gate:AtomicInt, n:int):void {
            var worker:Worker.<Message,int> = new Worker.<Message,int>(Calculator, reply, failed);
            var msg:Message = new Message();
            msg.gate = gate;
            msg.n = n;
            worker.post(msg);
            worker.close();
        }
        private function reply(id:uint, value:int):void { trace("delivered", value); }
        private function failed(id:uint, stack:String):void { trace("unexpected", stack); }
    }
}
import kumikae.concurrent.AtomicInt;
class Message { public var gate:AtomicInt; public var n:int; }
interface Handles { function onMessage(msg:Message):int; }
class Calculator implements Handles {
    public function onMessage(msg:Message):int {
        var value:int = msg.n;
        msg.gate.add(1);
        while (msg.gate.load() < 2) {}
        return value * 2;
    }
}
"""


def disconnect(godot, env, game):
    # Run the peer in a separate empty project: the game extension belongs to the game alone.
    with tempfile.TemporaryDirectory() as tmp:
        peer = Path(tmp)
        (peer / "project.godot").write_text('config_version=5\n')
        (peer / "peer.gd").write_bytes(Path(__file__).with_name("debugger_worker_disconnect.gd").read_bytes())
        process = subprocess.Popen([godot, "--headless", "--path", tmp, "-s", "peer.gd"],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
        try:
            deadline = time.monotonic() + 12
            port_file = peer / "port"
            port = ""
            while not port.isdecimal() and process.poll() is None and time.monotonic() < deadline:
                if port_file.exists():
                    port = port_file.read_text().strip()
                if not port.isdecimal():
                    time.sleep(.02)
            if not port.isdecimal():
                raise AssertionError("Worker peer did not publish a loopback port")
            run = subprocess.run(game + ["--remote-debug", f"tcp://127.0.0.1:{port}", "--", "--kas3-debug"],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=18, env=env)
            log = process.communicate(timeout=4)[0]
            if (process.returncode or "DISCONNECT AT" not in log or run.returncode
                    or "ERROR:" in run.stdout or "delivered 14" not in run.stdout or "delivered 22" not in run.stdout):
                raise AssertionError(f"Disconnect must release the inspected and queued workers.\n{log}\n{run.stdout}")
            return log + run.stdout
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()


def check_nested(root, godot, env):
    source = SOURCE.replace("saved += calls;", "saved += calls;\n        saved = copy(saved);")
    source = source[:source.rfind("}")] + """    private function copy(n:int):int {
        var received:int = n;
        return received;
    }
}
"""
    (root / "DebugProbe.as").write_text(source)
    lines = source.splitlines()
    stop = next(i for i, line in enumerate(lines, 1) if "saved = copy(saved);" in line)
    inside = next(i for i, line in enumerate(lines, 1) if "var received:int" in line)
    cmd = [godot, "--headless", "--debug", "--path", str(root), "--max-fps", "120", "--quit-after", "120",
           "--breakpoints", f"res://DebugProbe.as:{stop}", "--", "--kas3-debug"]
    run = subprocess.run(cmd, input="s\nbt\nlv\no\nlv\nc\n", stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, env=env, timeout=12)
    stops = re.findall(r"Debugger Break, Reason: 'Breakpoint'\s+\*Frame 0 - res://DebugProbe.as:(\d+) in function '([^']+)'", run.stdout)
    expected = [(str(stop), "Calculator/onMessage"), (str(inside), "Calculator/copy"), (str(stop + 1), "Calculator/onMessage")]
    if (run.returncode or stops != expected or "n: 22" not in run.stdout or "saved: 22" not in run.stdout
            or "mail returned 22" not in run.stdout or "job returned 25" not in run.stdout):
        raise AssertionError(f"Step Into and Step Out must follow the live mailbox activation.\n{run.stdout}")
    return run.stdout


def check_simultaneous(root, godot, env):
    (root / "DebugProbe.as").write_text(TOGETHER)
    line = next(i for i, s in enumerate(TOGETHER.splitlines(), 1) if "return value * 2;" in s)
    game = [godot, "--headless", "--path", str(root), "--max-fps", "120", "--quit-after", "120",
            "--breakpoints", f"res://DebugProbe.as:{line}"]
    run = subprocess.run(game + ["--debug", "--", "--kas3-debug"], input="lv\ngv\nc\nlv\ngv\nc\n",
                         env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=12)
    output = run.stdout
    workers = re.findall(r"Worker thread: ([^\n]+)", output)
    if (run.returncode or len(set(workers)) != 2 or output.count(f"DebugProbe.as:{line} in function 'Calculator/onMessage'") != 2
            or any(text not in output for text in ("value: 7", "value: 11", "delivered 14", "delivered 22"))):
        raise AssertionError(f"Expected independent stops on two concurrently executing mailbox threads.\n{output}")
    quit_run = subprocess.run(game + ["--debug", "--", "--kas3-debug"], input="q\n",
                              env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=12)
    if quit_run.returncode or quit_run.stdout.count("Debugger Break") != 1 or "ERROR:" in quit_run.stdout:
        raise AssertionError(f"Quit must exit with the other worker parked.\n{quit_run.stdout}")
    return output + disconnect(godot, env, game)


def check(root, godot, env):
    (root / "DebugProbe.as").write_text(SOURCE)
    lines = SOURCE.splitlines()
    stop_mail = next(i for i, line in enumerate(lines, 1) if "saved += calls" in line)
    stop_job = next(i for i, line in enumerate(lines, 1) if "saved += value" in line)
    cmd = [godot, "--headless", "--debug", "--path", str(root), "--max-fps", "120", "--quit-after", "120",
           "--breakpoints", f"res://DebugProbe.as:{stop_mail},res://DebugProbe.as:{stop_job}"]
    for debug in (False, True):
        run = subprocess.run(cmd + (["--", "--kas3-debug"] if debug else []),
                             input="lv\nmv\ngv\nn\nlv\nc\nlv\ngv\nn\nlv\nc\n", env=env,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=12)
        out = run.stdout
        stops = re.findall(r"\*Frame 0 - res://DebugProbe.as:(\d+) in function '([^']+)'", out)
        expected = [(str(stop_mail), "Calculator/onMessage"), (str(stop_mail + 1), "Calculator/onMessage"),
                    (str(stop_job), "DebugProbe/job"), (str(stop_job + 1), "DebugProbe/job")] if debug else []
        if run.returncode or stops != expected or out.count("Debugger Break, Reason: 'Breakpoint'") != len(expected) or "mail returned 22" not in out or "job returned 25" not in out:
            raise AssertionError(f"Expected live worker stops {expected} and both owner results.\n{out}")
        if debug and any(f"{name}: {n}" not in out for name, n in
                         (("value", 7), ("saved", 21), ("saved", 22), ("calls", 1), ("value", 5), ("saved", 20), ("saved", 25))):
            raise AssertionError(f"Missing AS3 worker parameters, members or stepped locals.\n{out}")
    return out + check_nested(root, godot, env) + check_simultaneous(root, godot, env)


if __name__ == "__main__":
    from debugger_godot import make_project
    import sys
    with tempfile.TemporaryDirectory() as temp:
        project = Path(temp)
        make_project(project, sys.argv[2])
        print(check(project, sys.argv[1], {**os.environ, "KAS3_DEBUG": "", "KAS3_NATIVE_PLAY": "0"}))
