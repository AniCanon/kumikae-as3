"""Measure delivery time and scene frame gaps in a release Web export with a persistent worker."""
import argparse
import json
from pathlib import Path
import statistics
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from test_web_worker_browser import browser_report, export


def report(result):
    latency, gap, frames, checksum = result["cold"]
    assert checksum == 65537 and latency > 0 and gap > 0 and frames > 0
    print(f"Cold first one-byte reply {latency / 1000:.2f} ms, worst frame gap {gap / 1000:.2f} ms, {frames} frames")
    rows = result["pairs"]
    checksums = [1557658620, 3910096382]
    assert len(rows) == 32
    for i, (index, worker, elapsed, gap, checksum) in enumerate(rows):
        assert index == i and checksum == checksums[(i // 2) % 2] and elapsed > 0 and gap > 0
        assert worker == ((i % 2 == 1) != ((i // 2) % 2 == 1))
    measured = rows[8:]  # Four warmup pairs, then twelve measured pairs in alternating order.
    for worker in [False, True]:
        sample = [row for row in measured if row[1] == worker]
        latency = statistics.median(row[2] for row in sample) / 1000
        worst = max(row[3] for row in sample) / 1000
        print(f"{'Worker' if worker else 'Inline'}: median delivery {latency:.2f} ms, worst frame gap {worst:.2f} ms")
    diffs = [(b[2] - a[2]) * (1 if b[1] else -1) for a, b in zip(measured[::2], measured[1::2])]
    print(f"Paired median delivery difference {statistics.median(diffs) / 1000:+.2f} ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", default="godot")
    parser.add_argument("--chrome", required=True)
    parser.add_argument("--isolated", action="store_true", help="Serve the export with COOP and COEP headers.")
    parser.add_argument("side_module", type=Path)
    parser.add_argument("worker_js", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        destination = root / "export"
        destination.mkdir()
        export(args.godot, root / "game", destination, args.side_module, args.worker_js,
               scripts=sorted((HERE / "web").iterdir()), scene="frames.tscn")
        line = browser_report(args.chrome, destination, root / "profile", "TERRAIN_RESULT ", isolated=args.isolated)
        print(line)
        report(json.loads(line.split("TERRAIN_RESULT ", 1)[1]))
