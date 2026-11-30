"""Export a single-threaded Godot Web game and preview its files on loopback."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shutil
import signal
import sys
import tempfile
import webbrowser

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_export


def export_stage(stage, native, godot, preset, output, debug_workers=False):
    if debug_workers:
        game_export.stage_web_debug(stage, native, preset, session=True)
        libraries = {"libkas3_godot_debug.wasm"}
    else:
        settings = game_export.validate_web_preset(stage, preset)
        libraries = game_export.stage_web_runtime(stage, native)
        if "kas3_source_debug" in (f.strip() for f in settings.get("custom_features", "").split(",")):
            game_export.stage_web_debug(stage, native, preset)
            libraries = {"libkas3_godot_debug.wasm"}
    product = output / "index.html"
    game_export.run_export([godot, "--headless", "--path", str(stage), "--export-debug", preset, str(product)])
    if not product.is_file() or not any((output / name).is_file() for name in libraries):
        raise ValueError("Missing Web AS3 runtime in the export. Enable GDExtension support and disable threads in the Web preset.")
    return product


def export_project(project, native, godot, preset, output, debug_workers=False):
    with tempfile.TemporaryDirectory(prefix="kumikae-web-") as tmp:
        stage = Path(tmp) / "game"
        game_export.stage_game(project, stage, None)
        return export_stage(stage, native, godot, preset, output, debug_workers)


def build(project, native, godot, preset):
    base = project / ".godot/kumikae-builds"
    base.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(dir=base, prefix="web-"))
    try:
        return export_project(project, native, godot, preset, output)
    except BaseException:
        shutil.rmtree(output)
        raise


class PreviewHandler(SimpleHTTPRequestHandler):
    def __init__(self, *args, isolated=False, **kwargs):
        self.isolated = isolated
        super().__init__(*args, **kwargs)

    def end_headers(self):
        if self.isolated:
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        super().end_headers()

    def log_request(self, code="-", size="-"):
        if isinstance(code, int) and code >= 400:
            super().log_request(code, size)


def server_for(product, isolated=False):
    handler = partial(PreviewHandler, directory=str(product.parent), isolated=isolated)
    return ThreadingHTTPServer(("127.0.0.1", 0), handler)


def preview(product, isolated=False):
    with server_for(product, isolated) as server:
        url = f"http://127.0.0.1:{server.server_port}/{product.name}"
        print(url, flush=True)
        webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            return


def run(project, native, godot, preset, isolated=False):
    def stop(signum, frame):
        raise SystemExit(128 + signum)

    previous = signal.signal(signal.SIGTERM, stop)
    try:
        with tempfile.TemporaryDirectory(prefix="kumikae-preview-") as output:
            preview(export_project(project, native, godot, preset, Path(output)), isolated)
    finally:
        signal.signal(signal.SIGTERM, previous)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("native", type=Path)
    parser.add_argument("godot")
    parser.add_argument("preset")
    parser.add_argument("--isolated", action="store_true", help="Enable cross-origin isolation in the preview.")
    parser.add_argument("--worker-debug-output", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    try:
        if args.worker_debug_output:
            game_export.install_sigterm_handler()
            export_project(args.project, args.native, args.godot, args.preset, args.worker_debug_output, debug_workers=True)
        else:
            run(args.project, args.native, args.godot, args.preset, args.isolated)
    except (ValueError, OSError) as error:
        sys.exit(str(error))
