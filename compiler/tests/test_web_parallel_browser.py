"""Measure actual simultaneous Wasm range execution and game frames in the release Web template."""
import argparse
import json
from pathlib import Path
import re
import tempfile

from test_web_worker_browser import browser_report, export

# Instrument the exported Wasm entry point in this test artifact. performance.timeOrigin translates
# each worker's own monotonic clock to a common axis. Mark only non-warmup numeric range calls.
PROBE = """
const originalFactory = createKumikaeWorker;
createKumikaeWorker = async (...args) => {
    const m = await originalFactory(...args);
    const original = m._kas3_worker_message;
    m._kas3_worker_message = (instance, id, data, len) => {
        const header = new DataView(m.HEAPU8.buffer, data, len);
        if (len < 20 || header.getUint32(0,true) !== 0xffffffff || header.getUint32(12,true) < 100)
            return original(instance, id, data, len);
        const start = performance.timeOrigin + performance.now();
        original(instance, id, data, len);
        self.postMessage({parallelProbe:[start,performance.timeOrigin+performance.now()]});
    };
    return m;
};
"""
WATCH = """<script>
const times = []; let nextWorker = 0;
window.addEventListener('error', e => console.log('PARALLEL_WEB browser error ' + e.message));
const reportError = console.error;
console.error = (...args) => { reportError(...args); console.log('PARALLEL_WEB engine error ' + args.join(' ')); };
window.Worker = class extends Worker {
    constructor(...args) {
        super(...args); const id = ++nextWorker;
        this.addEventListener('message', e => { if (e.data?.parallelProbe) times.push([id,...e.data.parallelProbe]); if (e.data?.fatal) console.log('PARALLEL_WEB worker error ' + e.data.fatal); });
    }
};
const output = console.log; console.log = (...args) => {
    if (args.join(' ').includes('PARALLEL_WEB')) args.push('intervals='+JSON.stringify(times));
    output(...args);
};
</script>"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("side_module", type=Path)
    parser.add_argument("worker_js", type=Path)
    args = parser.parse_args()
    fixture = Path(__file__).parent / "godot_project"
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        (root / "export").mkdir()
        instrumented = root / "kas3_worker.js"
        instrumented.write_text(args.worker_js.read_text() + PROBE)
        files = [fixture / name for name in ("ParallelWeb.as", "parallel_web.gd", "parallel_web.tscn")]
        export(args.godot, root / "game", root / "export", args.side_module, instrumented, scripts=files, scene="parallel_web.tscn")
        page = root / "export/index.html"
        page.write_text(page.read_text().replace("</head>", WATCH + "</head>", 1))
        for isolated in (False, True):
            line = browser_report(args.chrome, root / "export", root / f"profile-{isolated}", "PARALLEL_WEB", isolated)
            print(f"isolated={isolated} {line}", flush=True)
            found = re.search(r"ok=true frames=(\d+) capacity=(\d+) intervals=(\[.*\])", line)
            assert found and int(found[1]) > 0, line
            intervals = json.loads(found[3])
            assert intervals and len({r[0] for r in intervals}) == int(found[2]), intervals
            if int(found[2]) > 1:
                assert any(a != b and min(a1, b1) > max(a0, b0) for a, a0, a1 in intervals for b, b0, b1 in intervals), intervals
