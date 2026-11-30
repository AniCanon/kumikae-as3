"""Exercise an edited AS3 handler in a real browser worker with the old request still in its FIFO."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from test_web_worker_browser import browser_report


PAGE = """<html><head></head><body><script>
(async () => {
    const worker = new Worker('worker.js');
    const rows = [];
    worker.onerror = e => console.log('WORKER_RELOAD_WEB ' + e.message);
    worker.onmessage = e => {
        const r = e.data;
        if (r.closed || r.fatal) console.log('WORKER_RELOAD_WEB ' + (r.fatal || rows.join(' ')));
        else rows.push(r.id + '/' + (r.error ? (r.id === 2 && r.error.includes('negative') ? 'error' : r.error) : new DataView(r.bytes.buffer, r.bytes.byteOffset).getInt32(0, true)));
    };
    const modules = await Promise.all(['1', '3', '5'].map(async name =>
        new Uint8Array(await (await fetch(name + '.kas3')).arrayBuffer())));
    const classes = HANDLERS;
    function post(id, n) { worker.postMessage({id, bytes: new Uint8Array(new Int32Array([n]).buffer)}); }
    worker.postMessage({program: modules[0], handler: classes[0], timeout: 2000});
    post(1, 2);
    post(2, -1);
    worker.postMessage({reload: modules[1], handler: classes[1]});
    post(3, 3);
    worker.postMessage({reload: modules[2], handler: classes[2]});
    post(4, 1);
    worker.postMessage({close: true});
})().catch(e => console.log('WORKER_RELOAD_WEB ' + e));
</script></body></html>"""


def check(chrome, compiler, worker):
    source = (Path(__file__).parent / "godot_worker_reload" / "WorkerReload.as").read_text()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        file = root / "WorkerReload.as"
        handlers = []
        for factor in (1, 3, 5):
            file.write_text(source.replace("n * 1", f"n * {factor}"))
            ir = subprocess.check_output([compiler, "ir", "--godot", file], text=True)
            handlers.append([line.split()[1] for line in ir.splitlines() if line.startswith(("class ", "interface "))].index("Counter"))
            subprocess.run([compiler, "pack", "--godot", file, "-o", root / f"{factor}.kas3"], check=True)
        shutil.copy(worker, root / "worker.js")
        (root / "index.html").write_text(PAGE.replace("HANDLERS", json.dumps(handlers)))
        result = browser_report(chrome, root, root / "chrome", "WORKER_RELOAD_WEB")
        print(result)
        return result == "WORKER_RELOAD_WEB 1/12 2/error 3/21 4/26"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--chrome", required=True)
    parser.add_argument("kas3c")
    parser.add_argument("worker_js")
    args = parser.parse_args()
    raise SystemExit(0 if check(args.chrome, args.kas3c, args.worker_js) else 1)
