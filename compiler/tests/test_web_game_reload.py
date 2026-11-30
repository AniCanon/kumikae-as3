"""Reload a live typed worker through the compiler-enabled Godot Web extension."""
import argparse
from pathlib import Path
import tempfile

from test_web_worker_browser import browser_report, export


# The stock Godot 4.7 shell keeps dynamically loaded C exports in its Emscripten loader.
CALLER = """<script>
window.workerReload = {
  replaceSource(path, source) {
    try {
      const m = engine.rtenv;
      const lib = Object.values(m.LDSO.loadedLibsByName)
          .map(dso => dso.exports).find(e => typeof e?.kas3_web_reload === 'function');
      if (!lib) throw Error('compiler reload export is missing');
      function apply(edit) {
        const pathSize = m.lengthBytesUTF8(path) + 1;
        const sourceSize = m.lengthBytesUTF8(edit) + 1;
        const buffer = m._malloc(pathSize + sourceSize);
        if (!buffer) throw Error('out of Wasm memory');
        try {
          m.stringToUTF8(path, buffer, pathSize);
          m.stringToUTF8(edit, buffer + pathSize, sourceSize);
          return lib.kas3_web_reload(buffer, buffer + pathSize);
        } finally { m._free(buffer); }
      }
      if (!apply(source)) throw Error(m.UTF8ToString(lib.kas3_web_last_error()));
      if (apply(source + ' class {') || !m.UTF8ToString(lib.kas3_web_last_error()))
        throw Error('invalid edit was accepted or returned no diagnostic');
      return true;
    } catch (error) {
      console.log('WORKER_RELOAD failure ' + error);
      return false;
    }
  }
};
</script>"""


def check(godot, chrome, side_module, worker_js, root, debug):
    directory = Path(__file__).parent / "godot_worker_reload"
    files = [directory / name for name in ("WorkerReload.as", "worker_reload.gd", "worker_reload.tscn")]
    dest = root / "export"
    dest.mkdir()
    export(godot, root / "game", dest, side_module, worker_js, debug, files, "worker_reload.tscn",
           web_library="libkas3_godot_compiler.wasm")
    page = dest / "index.html"
    page.write_text(page.read_text().replace("<head>", "<head>" + CALLER, 1))
    for isolated in (False, True):
        result = browser_report(chrome, dest, root / f"chrome-{isolated}", "WORKER_RELOAD", isolated)
        print(f"isolated={isolated}: {result}", flush=True)
        if result.strip() != "WORKER_RELOAD ids=[1, 2, 3] replies=v2/1/12 error/2 v2/3/21":
            return False
    return True


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("--debug", action="store_true")
    parser.add_argument("compiler_side_module", type=Path)
    parser.add_argument("worker_js", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as scratch:
        passed = check(args.godot, args.chrome, args.compiler_side_module, args.worker_js, Path(scratch), args.debug)
    raise SystemExit(0 if passed else 1)
