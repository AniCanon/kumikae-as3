"""A real mailbox and pooled Task.run both stop inside the AS3 they execute."""
import os
import re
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
        if run.returncode or stops != expected or "mail returned 22" not in out or "job returned 25" not in out:
            raise AssertionError(f"Expected live worker stops {expected} and both owner results.\n{out}")
        if debug and any(f"{name}: {n}" not in out for name, n in
                         (("value", 7), ("saved", 21), ("saved", 22), ("calls", 1), ("value", 5), ("saved", 20), ("saved", 25))):
            raise AssertionError(f"Missing AS3 worker parameters, members or stepped locals.\n{out}")
    return out


if __name__ == "__main__":
    from debugger_godot import make_project
    import sys
    with tempfile.TemporaryDirectory() as temp:
        project = Path(temp)
        make_project(project, sys.argv[2])
        print(check(project, sys.argv[1], {**os.environ, "KAS3_DEBUG": "", "KAS3_NATIVE_PLAY": "0"}))
