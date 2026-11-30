"""Drive the installed Godot editor tab through a real remote debugger connection."""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from debugger_godot import make_project


PEER = """extends SceneTree
var phase := 0
var cleared := false

func _initialize() -> void:
    EngineDebugger.register_message_capture("kas3_web", receive)
    send({"kind": "hello"})

func send(packet: Dictionary) -> void:
    EngineDebugger.send_message("kas3_web:" + packet.kind, [packet])

func receive(kind: String, data: Array) -> bool:
    var packet: Dictionary = data[0]
    if kind == "breakpoints" and phase == 0:
        if packet.breakpoints != [{"source":"res://DebugProbe.as","line":8}]:
            printerr("Unexpected initial breakpoints ", packet)
            quit(1)
            return true
        phase = 1
        send({"kind":"ready", "worker":"7", "backend":"asyncify"})
        send({"kind":"stopped","worker":"7","request":13,"stop":21,"reason":"breakpoint","frames":[
            {"source":"res://DebugProbe.as","function":"Calculator/onMessage","line":8,
             "locals":{"saved":21},"members":{"calls":1}}]})
    elif kind == "step" and phase == 1:
        if packet != {"kind":"step","mode":"over","worker":"7","stop":21}:
            printerr("Unexpected step ", packet)
            quit(1)
            return true
        phase = 2
        send({"kind":"continued", "worker":"7", "stop":21})
        send({"kind":"stopped","worker":"7","request":13,"stop":22,"reason":"step","frames":[
            {"source":"res://DebugProbe.as","function":"Calculator/onMessage","line":9,
             "locals":{"saved":22},"members":{"calls":1}}]})
    elif kind == "breakpoints" and phase == 2 and packet.breakpoints == []:
        cleared = true
    elif kind == "step" and phase == 2:
        if packet.mode != "continue" or packet.stop != 22 or not cleared:
            quit(1)
            return true
        phase = 3
        send({"kind":"exited","worker":"7"})
    elif kind == "ping" and phase == 3:
        EngineDebugger.unregister_message_capture("kas3_web")
        print("Web editor peer verified breakpoint seed, step, continue and heartbeat")
        quit()
    return true
"""

EDITOR = """@tool
extends EditorPlugin
var step := 0
var code: CodeEdit

func _enter_tree() -> void:
    call_deferred("seed")

func seed() -> void:
    EditorInterface.edit_script(load("res://DebugProbe.as"))
    var editor := EditorInterface.get_script_editor().get_current_editor()
    if editor == null:
        return
    code = editor.get_base_editor() as CodeEdit
    code.set_line_as_breakpoint(7, true)
    FileAccess.open("res://editor-ready", FileAccess.WRITE).close()

func _process(_delta: float) -> void:
    var panel := EditorInterface.get_base_control().find_child("Web Workers", true, false)
    if panel == null:
        return
    var stack := panel.find_child("Stack", true, false) as ItemList
    var values := panel.find_child("Variables", true, false) as ItemList
    if not stack or stack.item_count == 0 or values.item_count != 2:
        return
    var expected := 21 + step
    if values.get_item_text(0) != "saved = " + str(expected) or values.get_item_text(1) != "this.calls = 1":
        return
    if stack.get_item_text(0) != "Calculator/onMessage  DebugProbe.as:" + str(8 + step):
        return
    var button_text := "Step Over" if step == 0 else "Continue"
    for control in panel.find_children("*","Button",true,false):
        if control.text == button_text and not control.disabled:
            if step == 1:
                code.set_line_as_breakpoint(7, false)
            step += 1
            control.pressed.emit()
            return
"""


def port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return str(sock.getsockname()[1])


def run(godot, extension):
    with tempfile.TemporaryDirectory(prefix="kas3-web-editor-") as tmp:
        project = Path(tmp)
        make_project(project, extension)
        plugin = project / "addons/probe"
        plugin.mkdir(parents=True)
        (plugin / "probe.gd").write_text(EDITOR)
        (plugin / "plugin.cfg").write_text('[plugin]\nname="Probe"\ndescription=""\nauthor=""\nversion="1"\nscript="probe.gd"\n')
        with (project / "project.godot").open("a") as cfg:
            cfg.write('[editor_plugins]\nenabled=PackedStringArray("res://addons/probe/plugin.cfg")\n')
        (project / "peer.gd").write_text(PEER)
        env = dict(os.environ, KAS3_NATIVE_PLAY="0")
        args = [godot, "--headless", "--path", tmp]
        address = "tcp://127.0.0.1:" + port()
        with (project / "editor.log").open("w") as log:
            editor = subprocess.Popen(args + ["--editor", "--dap-port", port(), "--lsp-port", port(),
                                               "--debug-server", address], env=env, stdout=log, stderr=subprocess.STDOUT)
            try:
                until = time.monotonic() + 18
                while not (project / "editor-ready").is_file() and editor.poll() is None and time.monotonic() < until:
                    time.sleep(0.1)
                if not (project / "editor-ready").is_file():
                    raise RuntimeError("Editor did not seed a breakpoint.\n" + (project / "editor.log").read_text())
                peer = subprocess.run(args + ["--remote-debug", address, "--script", "peer.gd", "--quit-after", "720"],
                                      env=env, capture_output=True, text=True, timeout=24)
                output = peer.stdout + peer.stderr
                if peer.returncode or "peer verified" not in output:
                    raise AssertionError(output + "\n" + (project / "editor.log").read_text())
                print(output.strip())
            finally:
                editor.terminate()
                editor.wait(timeout=10)


if __name__ == "__main__":
    run(*sys.argv[1:])
