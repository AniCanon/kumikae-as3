"""Check an AS3 breakpoint with the standard Godot editor debugger."""
import os
from pathlib import Path
import subprocess
import tempfile
import time

from debugger_godot import SCRIPT, make_project
from debugger_web_editor import port


# Observe the stock debugger's break signal. Do not provide a capture for custom protocols.
OBSERVER = """@tool
extends EditorPlugin

class Observer extends EditorDebuggerPlugin:
    func _setup_session(id: int) -> void:
        var session := get_session(id)
        session.breaked.connect(func(can_debug: bool) -> void:
            if can_debug:
                print("STOCK AS3 BREAK")
                session.send_message("continue")
        )

var observer := Observer.new()
func _enter_tree() -> void:
    add_debugger_plugin(observer)
    FileAccess.open("res://observer-ready", FileAccess.WRITE).close()

func _exit_tree() -> void:
    remove_debugger_plugin(observer)
"""


def check(godot, extension):
    with tempfile.TemporaryDirectory(prefix="kas3-native-editor-") as temporary:
        project = Path(temporary)
        make_project(project, extension)
        plugin = project / "addons/observer"
        plugin.mkdir(parents=True)
        (plugin / "observer.gd").write_text(OBSERVER)
        (plugin / "plugin.cfg").write_text('[plugin]\nname="Observer"\ndescription=""\nauthor=""\nversion="1"\nscript="observer.gd"\n')
        with (project / "project.godot").open("a") as config:
            config.write('[editor_plugins]\nenabled=PackedStringArray("res://addons/observer/plugin.cfg")\n')
        env = dict(os.environ, KAS3_NATIVE_PLAY="0")
        command = [godot, "--headless", "--path", project]
        address = "tcp://127.0.0.1:" + port()
        path = project / "editor.log"
        with path.open("w") as log:
            editor = subprocess.Popen(command + ["--editor", "--dap-port", port(), "--lsp-port", port(),
                                                  "--debug-server", address], env=env, stdout=log, stderr=subprocess.STDOUT)
            try:
                until = time.monotonic() + 20
                while editor.poll() is None and time.monotonic() < until and not (project / "observer-ready").exists():
                    time.sleep(0.05)
                if not (project / "observer-ready").exists():
                    raise AssertionError("Stock editor did not start.\n" + path.read_text())
                line = next(i for i, text in enumerate(SCRIPT.splitlines(), 1) if "work(2," in text)
                game = subprocess.run(command + ["--remote-debug", address, "--breakpoints", f"res://DebugProbe.as:{line}",
                                                  "--max-fps", "120", "--quit-after", "120", "--", "--kas3-debug"],
                                      env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=24)
                output = path.read_text()
                if game.returncode or "finished 1 10" not in game.stdout or "STOCK AS3 BREAK" not in output or "Unknown message: kas3_inspect" in output:
                    raise AssertionError("Stock editor AS3 debugging failed.\n" + output + game.stdout)
                print("Stock Godot editor stopped and resumed AS3 without an unknown inspection message.")
            finally:
                editor.terminate()
                editor.wait(timeout=10)


if __name__ == "__main__":
    import sys
    check(*sys.argv[1:])
