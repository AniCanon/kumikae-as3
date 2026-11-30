"""Run a real exported Godot game with an AS3 worker and pooled jobs in Chromium."""
import argparse
import json
from pathlib import Path
import tempfile
from test_web_worker_browser import browser_report, export


def make_export(godot, kit, root):
    fixture = Path(__file__).with_name("web_source_debug")
    project, destination = root / "project", root / "export"
    destination.mkdir()
    scripts = [fixture / file for file in ("DebugMail.as", "driver.gd", "debug.tscn")]
    export(godot, project, destination, kit / "libkas3_godot.wasm", kit / "kas3_worker.js",
           debug=True, scripts=scripts, scene="debug.tscn", debug_workers=kit)
    driver = (fixture / "inspect.js").read_text()
    lines = (fixture / "DebugMail.as").read_text().splitlines()
    for key, statement in {"L_CALL": "saved = bump(saved);", "L_INC": "calls += 1;", "L_RET": "return value + calls;",
                           "L_OUT": "return saved;", "L_JOB": "return subtotal + 4;"}.items():
        driver = driver.replace(key, str(next(i for i, line in enumerate(lines, 1) if line.strip() == statement)))
    page = destination / "index.html"
    page.write_text(page.read_text().replace("<head>", "<head><script>" + driver + "</script>", 1))
    return destination


def check(browser, destination, root, isolated):
    report = browser_report(browser, destination, root / ("isolated" if isolated else "ordinary"), "WEB_DEBUG_RESULT", isolated)
    data = json.loads(report.split("WEB_DEBUG_RESULT ", 1)[1])
    assert data.get("step") == 5 and data["backgroundFrames"] >= 3, data
    assert data["isolated"] == isolated and data["backends"] in (["jspi"], ["asyncify"]), data
    assert data["line"].endswith("25 2 11 42"), data
    print(report, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("kit", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        destination = make_export(args.godot, args.kit, root)
        for isolated in [False, True]:
            check(args.chrome, destination, root, isolated)

