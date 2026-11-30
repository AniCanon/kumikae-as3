"""Exercise Godot's real local debugger and an AS3 activation that resumes on a later frame."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import debugger_worker_threads
from debugger_worker_traces import check_worker_traces

SCRIPT = """package {
    import godot.Node;
    public class DebugProbe extends Node {
        public var marker:int = 7;
        override public function _ready():void {
            work(2, 0.01);
            work(1, 0.08);
        }
        private async function work(id:int, delay:Number):void {
            var saved:int = id * 10;
            var unused:int = id + 100;
            if (id == 1) {
                marker += 1;
            }
            await Task.delay(delay);
            trace("finished", id, saved);
        }
        override public function _process(delta:Number):void {
            marker += 1;
        }
    }
}
"""


def check_yield(root, cmd, env, stream, asynchronous_pull=False):
    modifier = "async " if stream else ""
    generator = "Stream" if stream else "Sequence"
    each = "for each await" if stream else "for each"
    wait = 'await Task.delay(id == 2 ? 0.002 : 0.08);' if asynchronous_pull else 'trace("advance", id);'
    source = f"""package {{
    import godot.Node;
    public class DebugProbe extends Node {{
        override public function _ready():void {{ consume(1); }}
        private {modifier}function values(id:int):{generator}.<int> {{
            var remembered:int = id * 10;
            var unused:int = id + 200;
            if (id == 1) {{
                yield id;
            }}
            {wait}
            trace("producer", id, remembered);
            yield id + 1;
        }}
        private {modifier}function consume(id:int):void {{
            {each} (var item:int in values(id)) {{
                trace("consumer", id, item);
                if (id == 1 && item == 1) consume(2);
            }}
        }}
    }}
}}
"""
    (root / "DebugProbe.as").write_text(source)
    lines = source.splitlines()
    expected = [next(i for i, line in enumerate(lines, 1) if target in line)
                for target in ("yield id;", wait, 'trace("producer"')]
    run = list(cmd)
    run[run.index("--breakpoints") + 1] = f"res://DebugProbe.as:{expected[0]}"
    result = subprocess.run(run + ["--", "--kas3-debug"], input="lv\nn\nlv\nn\nlv\nc\n",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, timeout=15)
    stops = re.findall(r"\*Frame 0 - res://DebugProbe.as:(\d+) in function '([^']+)'", result.stdout)
    if (result.returncode or stops != [(str(line), "DebugProbe/values") for line in expected]
            or result.stdout.count("unused: 201") != 3 or result.stdout.count("remembered: 10") != 3
            or "consumer 1 1" not in result.stdout or "producer 2 20" not in result.stdout or "$debug:" in result.stdout):
        raise AssertionError(f"Expected {generator} to step into its own next pull at {expected}.\n{result.stdout}")
    if not stream:
        result_out = subprocess.run(run + ["--", "--kas3-debug"], input="o\nlv\nc\n",
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, timeout=15)
        consumer = next(i for i, line in enumerate(lines, 1) if 'trace("consumer"' in line)
        stop_out = re.findall(r"\*Frame 0 - res://DebugProbe.as:(\d+) in function '([^']+)'", result_out.stdout)
        if result_out.returncode or stop_out != [(str(expected[0]), "DebugProbe/values"), (str(consumer), "DebugProbe/consume")]:
            raise AssertionError(f"Expected Step Out at yield to return to the consumer.\n{result_out.stdout}")
    return result.stdout


def make_project(root, extension):
    (root / "bin").mkdir()
    library = "libkas3_godot" + Path(extension).suffix
    shutil.copy2(extension, root / "bin" / library)
    (root / "kas3.gdextension").write_text(
        '[configuration]\nentry_symbol="kas3_godot_init"\ncompatibility_minimum="4.7"\n'
        f'[libraries]\nmacos="res://bin/{library}"\nlinux="res://bin/{library}"\nwindows="res://bin/{library}"\n')
    (root / ".godot").mkdir()
    (root / ".godot/extension_list.cfg").write_text("res://kas3.gdextension\n")
    (root / "DebugProbe.as").write_text(SCRIPT)
    (root / "project.godot").write_text(
        'config_version=5\n[application]\nconfig/name="AS3 debugger"\nrun/main_scene="res://main.tscn"\n'
        '[rendering]\nrenderer/rendering_method="gl_compatibility"\n')
    (root / "main.tscn").write_text(
        '[gd_scene load_steps=2 format=3]\n[ext_resource type="Script" path="res://DebugProbe.as" id="1"]\n'
        '[node name="Probe" type="Node"]\nscript = ExtResource("1")\n')


def check(godot, extension):
    with tempfile.TemporaryDirectory(prefix="kas3-debug-") as temporary:
        root = Path(temporary)
        make_project(root, extension)
        lines = SCRIPT.splitlines()
        stop = next(i for i, line in enumerate(lines, 1) if "marker +=" in line)
        wait = next(i for i, line in enumerate(lines, 1) if "await Task" in line)
        resumed = next(i for i, line in enumerate(lines, 1) if 'trace("finished"' in line)
        cmd = [godot, "--headless", "--debug", "--path", str(root), "--breakpoints",
               f"res://DebugProbe.as:{stop}", "--max-fps", "120", "--quit-after", "90"]
        env = {**os.environ, "KAS3_DEBUG": "", "KAS3_NATIVE_PLAY": "0"}
        ordinary = subprocess.run(cmd, input="c\n", capture_output=True, text=True, env=env, timeout=15)
        if ordinary.returncode or "Debugger Break" in ordinary.stdout or "finished 1 10" not in ordinary.stdout:
            raise AssertionError(f"Expected ordinary play with AS3 debugging off.\n{ordinary.stdout}{ordinary.stderr}")
        result = subprocess.run(cmd + ["--", "--kas3-debug"], input="bt\nlv\nmv\ngv\np saved\np this.marker\nn\nn\nlv\nc\n", stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, env=env,
                                text=True, timeout=15)
        output = result.stdout
        stops = re.findall(r"Debugger Break, Reason:.*?\*Frame 0 - res://DebugProbe.as:(\d+) in function '([^']+)'",
                           output, re.S)
        expected = [(str(line), "DebugProbe/work") for line in (stop, wait, resumed)]
        if result.returncode or stops != expected or output.count("saved: 10") != 2 or "marker: 7" not in output:
            raise AssertionError(f"Expected {expected} and id 1's locals before/after await.\n{output}")
        if (f"DebugProbe.as:{wait}] waiting for timer" not in output or '"unused": 102' not in output
                or '"id": 2' not in output or output.count("unused: 101") != 2
                or "debug> 10\ndebug> 7" not in output):
            raise AssertionError(f"Expected saved locals, suspended sibling and read-only watches.\n{output}")
        if output.index("finished 2 20") > output.index("finished 1 10"):
            raise AssertionError("The second invocation must resume first")
        return (output + check_yield(root, cmd, env, False) + check_yield(root, cmd, env, True)
                + check_yield(root, cmd, env, True, asynchronous_pull=True) + check_worker_traces(root, godot, env)
                + debugger_worker_threads.check(root, godot, env))


if __name__ == "__main__":
    import sys
    print(check(*sys.argv[1:]))
