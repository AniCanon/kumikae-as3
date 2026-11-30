"""Exercise a real Web worker from the Godot editor's Web Workers tab over WebSocket."""
import argparse
from contextlib import ExitStack
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time

from debugger_godot import make_project
from debugger_web_editor import port
from test_web_worker_browser import export


def wait_for(marker, process, timeout):
    until = time.monotonic() + timeout
    while not marker.is_file() and process.poll() is None and time.monotonic() < until:
        time.sleep(.1)
    if not marker.is_file():
        raise AssertionError(f"No {marker.name} before the deadline. Process exit: {process.poll()}")


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def check(godot, chrome, extension, kit, root):
    tests = Path(__file__).resolve().parent
    fixture = tests / "web_source_debug"
    src = [fixture / name for name in ("DebugMail.as", "driver.gd", "debug.tscn")]
    destination = root / "export"
    destination.mkdir()
    export(godot, root / "export-project", destination, kit / "libkas3_godot.wasm", kit / "kas3_worker.js",
           debug=True, scripts=src, scene="debug.tscn", debug_workers=kit)
    address = "ws://127.0.0.1:" + port()
    page = destination / "index.html"
    html = page.read_text()
    engine = "const engine = new Engine(GODOT_CONFIG);"
    assert engine in html, "Unsupported Web export template."
    page.write_text(html.replace(engine, "GODOT_CONFIG.args = " + json.dumps(["--remote-debug", address]) + ";\n" + engine, 1))

    project = root / "editor-project"
    project.mkdir()
    make_project(project, extension)
    shutil.copy2(src[0], project)
    plugin = project / "addons/probe"
    plugin.mkdir(parents=True)
    shutil.copy2(tests / "debugger_web_editor_probe.gd", plugin / "probe.gd")
    (plugin / "plugin.cfg").write_text('[plugin]\nname="Probe"\ndescription=""\nauthor=""\nversion="1"\nscript="probe.gd"\n')
    with (project / "project.godot").open("a") as cfg:
        cfg.write('[editor_plugins]\nenabled=PackedStringArray("res://addons/probe/plugin.cfg")\n')

    with ExitStack() as cleanup:
        server = ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(destination)))
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        cleanup.callback(thread.join)
        cleanup.callback(server.server_close)
        cleanup.callback(server.shutdown)
        editor = subprocess.Popen([godot, "--editor", "--headless", "--path", project, "--dap-port", port(), "--lsp-port", port(),
                                   "--debug-server", address])
        cleanup.callback(stop, editor)
        wait_for(project / "editor-ready", editor, 30)
        browser = subprocess.Popen([chrome, "--headless", "--use-angle=swiftshader", "--enable-unsafe-swiftshader",
                                    "--no-first-run", "--disable-component-update", "--disable-background-networking",
                                    f"--user-data-dir={root / 'profile'}", f"http://127.0.0.1:{server.server_port}/index.html"])
        cleanup.callback(stop, browser)
        wait_for(project / "web-stop1", browser, 45)
        for name in ("web-stop0", "web-stop1"):
            print((project / name).read_text().strip())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("--extension", required=True)
    parser.add_argument("kit", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="kas3-editor-web-browser-") as temp:
        check(args.godot, args.chrome, args.extension, args.kit, Path(temp))
