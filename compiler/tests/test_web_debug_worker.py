"""Run both optional AS3 debug kernels in actual dedicated browser workers."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from test_web_worker_browser import browser_report

SOURCE = """package {
    public class Calculator implements Handles {
        private var calls:int;
        public function onMessage(value:int):int {
            if (value < 0) return busy(-value); if (value == 0) return job(value);
            var saved:int = value * 3;
            saved = bump(saved);
            return saved;
        }
        private function bump(value:int):int {
            calls += 1;
            return value + calls;
        }
        public static function job(value:int):int {
            var saved:int = value * 4;
            saved += value;
            return saved;
        }
        private function busy(count:int):int {
            var sum:int = 0;
            for (var i:int = 0; i < count; ++i) {
                sum += i & 1;
            }
            return sum;
        }
    }
}
interface Handles { function onMessage(value:int):int; }
"""


def prepare(root, compiler, kits):
    root.mkdir(exist_ok=True, parents=True)
    (root / "project.godot").write_text("config_version=5\n")
    (root / "Calculator.as").write_text(SOURCE)
    ir = subprocess.check_output([compiler, "ir", "--godot", "Calculator.as"], cwd=root, text=True).splitlines()
    handler = [row.split()[1] for row in ir if row.startswith(("class ", "interface "))].index("Calculator")
    job = [row.split("(")[0].split()[-1] for row in ir if row.startswith(("function ", "static function "))].index("Calculator/job")
    subprocess.run([compiler, "pack", "--godot", "Calculator.as", "-o", "program.kas3"], cwd=root, check=True)
    driver = Path(__file__).with_name("web_debug_worker_probe.js")
    shutil.copy2(driver, root)
    for mode in ("jspi", "asyncify"):
        shutil.copy2(kits / f"kas3_worker_debug_{mode}.js", root)
        (root / f"{mode}.html").write_text(
            '<html><head></head><body><script src="web_debug_worker_probe.js"></script><script>'
            f'probe({json.dumps(mode)},{handler},{job}).then(console.log).catch(e=>console.log("WEB_DEBUG failed "+e.stack));'
            '</script></body></html>')


def check(chrome, compiler, kits):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        prepare(root, compiler, kits)
        for mode in ("jspi", "asyncify"):
            for isolated in (False, True):
                shutil.copy2(root / f"{mode}.html", root / "index.html")
                result = browser_report(chrome, root, root / f"profile-{mode}-{isolated}", "WEB_DEBUG", isolated)
                print(result, flush=True)
                assert f"WEB_DEBUG passed {mode}" in result, result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--chrome", required=True)
    p.add_argument("kas3c", type=Path)
    p.add_argument("kernels", type=Path)
    args = p.parse_args()
    check(args.chrome, args.kas3c.resolve(), args.kernels.resolve())
