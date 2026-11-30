"""Export the real worker mailbox scene and check its callbacks in a headless Chromium browser."""
import argparse
import functools
import json
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import queue
import shutil
import subprocess
import tempfile
import threading

from test_web_export import check_process


def export(godot, project, destination, side_module, worker_js, debug=False, scripts=None, scene="worker_mailbox.tscn",
           web_library="libkas3_godot.wasm", debug_workers=None):
    fixture = Path(__file__).parent / "godot_project"
    (project / ".godot").mkdir(parents=True)
    (project / ".godot/extension_list.cfg").write_text("res://kas3.gdextension\n")
    (project / "bin/web").mkdir(parents=True)
    if scripts is None:
        scripts = [fixture / name for name in ("WorkerDelivery.as", "worker_mailbox.gd", scene)]
    for path in [*scripts, fixture / "kas3.gdextension"]:
        shutil.copy2(path, project)
    for path in (fixture / "bin").iterdir():
        if path.is_file():
            shutil.copy2(path, project / "bin")
    if web_library != "libkas3_godot.wasm":
        descriptor = project / "kas3.gdextension"
        descriptor.write_text(descriptor.read_text().replace("bin/web/libkas3_godot.wasm", "bin/web/" + web_library))
    shutil.copy2(side_module, project / "bin/web" / web_library)
    shutil.copy2(worker_js, project / "bin/web/kas3_worker.js")
    if debug_workers:
        for name in ("kas3_worker_debug_jspi.js", "kas3_worker_debug_asyncify.js", "libkas3_godot_debug.wasm"):
            shutil.copy2(debug_workers / name, project / "bin/web" / name)
    extra = 'custom_features="kas3_source_debug"\n' if debug_workers else ''
    (project / "project.godot").write_text(
        f'config_version=5\n[application]\nconfig/name="Worker test"\nrun/main_scene="res://{scene}"\n'
        '[rendering]\nrenderer/rendering_method="gl_compatibility"\n')
    (project / "export_presets.cfg").write_text(
        '[preset.0]\nname="Web"\nplatform="Web"\nexport_filter="all_resources"\ninclude_filter="*.as"\nexclude_filter=""\n'
        + extra + '[preset.0.options]\nvariant/extensions_support=true\nvariant/thread_support=false\n')
    for args in (["--editor", "--import"], ["--export-debug" if debug else "--export-release", "Web", str(destination / "index.html")]):
        done = subprocess.run([godot, "--headless", "--path", str(project), *args], capture_output=True, text=True, timeout=120)
        check_process(done)


def browser_report(chrome, destination, profile, marker, isolated=False):
    result = queue.Queue()

    class ResultServer(SimpleHTTPRequestHandler):
        def end_headers(self):
            if isolated:
                self.send_header("Cross-Origin-Opener-Policy", "same-origin")
                self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            super().end_headers()

        def do_POST(self):
            if self.path != "/result":
                self.send_error(404)
                return
            line = self.rfile.read(int(self.headers["Content-Length"])).decode()
            self.send_response(204)
            self.end_headers()
            result.put(line)

        def log_message(self, *args):
            pass

    # The fixture prints the same assertion on desktop. Observe Godot's output without changing its frame timing.
    page = destination / "index.html"
    observer = """<script>const log = console.log; console.log = (...args) => {
        log(...args);
        const line = args.join(' ');
        if (line.includes(MARKER)) fetch('/result', {method:'POST', body:line});
    };</script>""".replace("MARKER", json.dumps(marker))
    markup = page.read_text()
    if observer not in markup:
        page.write_text(markup.replace("<head>", "<head>" + observer, 1))
    handler = functools.partial(ResultServer, directory=str(destination))
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        process = subprocess.Popen([chrome, "--headless=new", "--enable-unsafe-swiftshader", "--no-first-run",
                                    "--disable-background-timer-throttling", "--user-data-dir=" + str(profile),
                                    f"http://127.0.0.1:{server.server_port}/index.html"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            return result.get(timeout=90)
        finally:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            server.shutdown()
            thread.join()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("--debug", action="store_true", help="Run the debug Web export template.")
    parser.add_argument("side_module", type=Path)
    parser.add_argument("worker_js", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        (root / "export").mkdir()
        export(args.godot, root / "game", root / "export", args.side_module, args.worker_js, args.debug)
        for isolated in (False, True):
            line = browser_report(args.chrome, root / "export", root / f"profile-{isolated}", "WORKER_MAILBOX", isolated)
            print(line, flush=True)
            shared = "true" if isolated else "false"
            assert "WORKER_MAILBOX ok=true" in line and f"image=false shared={shared} transfer=true signal=true" in line, line
