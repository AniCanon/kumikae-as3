"""Check concurrent worker and job failures against the AS3 lines that submitted each request."""
import re
import subprocess

SOURCE = """package {
    import godot.Node;
    import kumikae.concurrent.Worker;
    public class DebugProbe extends Node {
        private var worker:Worker.<int,int>;
        override public function _ready():void { dispatch(); }
        private async function dispatch():void {
            await Task.delay(0);
            worker = new Worker.<int,int>(Broken, reply, failed);
            worker.post(0);
            worker.post(1);
            worker.post(2);
            worker.close();
            var a:Task.<int> = Task.run(bad, 1);
            var b:Task.<int> = Task.run(bad, 2);
            report(a, 1);
            report(b, 2);
        }
        private static function bad(n:int):int {
            throw new Error("job " + n);
        }
        private function reply(id:uint, n:int):void { trace("ok", id, n); }
        private function failed(id:uint, stack:String):void { trace("mail", id, stack, "END"); }
        private async function report(task:Task.<int>, n:int):void {
            try { await task; }
            catch (e:Error) { trace("job", n, e.getStackTrace(), "END"); }
        }
    }
}
interface Handles { function onMessage(n:int):int; }
class Broken implements Handles {
    public function onMessage(n:int):int {
        if (n != 0) throw new Error("mail " + n);
        return 100;
    }
}
"""


def check_worker_traces(root, godot, env):
    (root / "DebugProbe.as").write_text(SOURCE)
    lines = SOURCE.splitlines()

    def frame(fn, text):
        line = next(i for i, source in enumerate(lines, 1) if text in source)
        return f"{fn}()[res://DebugProbe.as:{line}]"

    for debug in (False, True):
        cmd = [godot, "--headless", "--debug", "--path", str(root), "--max-fps", "120", "--quit-after", "90"]
        result = subprocess.run(cmd + (["--", "--kas3-debug"] if debug else []), input="",
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, text=True, timeout=15)
        output = result.stdout
        traces = re.findall(r"^(mail|job) (\d+) (.*?) END$", output, re.M | re.S)
        if result.returncode or len(traces) != 4 or "ok 1 100" not in output:
            raise AssertionError(f"Expected one success and four worker failures.\n{output}")
        for kind, request, stack in traces:
            value = int(request) - (kind == "mail")
            worker = (frame("Broken/onMessage", 'throw new Error("mail') if kind == "mail"
                      else frame("DebugProbe/bad", 'throw new Error("job'))
            call = f"worker.post({value})" if kind == "mail" else f"Task.run(bad, {value})"
            expected = [f"Error: {kind} {value}", f"\tat {worker}"]
            if debug:
                expected.append("\tsubmitted at " + frame("DebugProbe/dispatch", call))
            if kind == "job":
                expected.append("\tawaited at " + frame("DebugProbe/report", "await task;"))
            if stack.splitlines() != expected:
                raise AssertionError(f"Expected {expected} for {kind} {request}.\n{output}")
        if {(kind, request) for kind, request, _ in traces} != {("job", "1"), ("job", "2"), ("mail", "2"), ("mail", "3")}:
            raise AssertionError(f"Worker request IDs did not match.\n{output}")
    return output
