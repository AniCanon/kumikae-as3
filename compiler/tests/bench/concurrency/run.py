"""Release Godot .NET runs of the paired AS3/C# concurrency workloads. No online restore.

python3 compiler/tests/bench/concurrency/run.py --kas3c compiler/build-godot/kas3c
Use --cases AwaitDone,Generator to select, and --keep DIR to retain the compiled release export.
"""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
import threading

HERE = Path(__file__).resolve().parent
COMPILER = HERE.parents[2]
LANGUAGES = HERE.parent / "languages"
spec = importlib.util.spec_from_file_location("language_benches", LANGUAGES / "run.py")
common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(common)

CASES = {"AwaitDone": 199990000, "AwaitSignal": 2000, "AwaitChain": 8000, "EmptyFrame": 0,
         "PendingAwaits": 0, "Generator": 199990000, "StreamItems": 199990000, "SignalStream": 2000,
         "Jobs": 500500, "JobInput": 1000009, "JobResult": 1999999, "ParallelSaxpy": 2999998}


def sample(program, mode, case, count, warmup, library):
    env = dict(os.environ, KAS3_NATIVE_PLAY="0")
    if mode == "native":
        env["KAS3_PROGRAM_LIBRARY"] = str(library)
    else:
        env.pop("KAS3_PROGRAM_LIBRARY", None)
    lang = "cs" if mode == "cs" else "as"
    with subprocess.Popen([program, "--headless", "--fixed-fps", "60", "--", case, lang, str(count), str(warmup)],
                          env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as child:
        timeout = threading.Timer(120, child.kill)
        timeout.start()
        try:
            return read_sample(child, mode, case, count)
        except BaseException:
            child.kill()
            raise
        finally:
            timeout.cancel()


def read_sample(child, mode, case, count):
    output, times, resident = [], [], None
    for line in child.stdout:
        output.append(line)
        if line.startswith("RSS_DELTA "):
            resident = int(line.split()[1])
        elif line.startswith("SAMPLE "):
            _, usec, checksum = line.split()
            if int(checksum) != CASES[case]:
                raise RuntimeError(f"{case} {mode} returned {checksum}, expected {CASES[case]}")
            times.append(int(usec))
    status = child.wait()
    output = "".join(output)
    if status or len(times) != count or "FINISHED" not in output or "ERROR:" in output:
        raise RuntimeError(f"{case} {mode} exit {status}, {len(times)}/{count} samples\n{output[-2200:]}")
    if mode == "native" and "scripts run as native code" not in output:
        raise RuntimeError(f"{case}: native program was not loaded\n{output[:800]}")
    return statistics.median(times), resident


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kas3c", required=True, type=Path)
    parser.add_argument("--godot", default=os.environ.get("KAS3_GODOT_DOTNET") or shutil.which("godot-mono"))
    parser.add_argument("--extension", type=Path, default=COMPILER / "tests/godot_project")
    parser.add_argument("--cases", default=",".join(CASES))
    parser.add_argument("--modes", default="cs,as,native")
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--samples", type=int, default=9)
    parser.add_argument("--warmup", type=int, default=3)
    parser.add_argument("--keep", type=Path)
    args = parser.parse_args()
    cases, modes = args.cases.split(","), args.modes.split(",")
    if set(cases) - CASES.keys() or set(modes) - {"cs", "as", "native"}:
        parser.error("unknown case or mode")
    if min(args.runs, args.samples) < 1 or args.warmup < 0:
        parser.error("positive runs and samples required")
    if not args.godot or not shutil.which("dotnet"):
        parser.error("Godot .NET and dotnet must be installed")
    version = subprocess.check_output([args.godot, "--version"], text=True).strip()
    if not version.startswith("4.7.") or ".mono." not in version:
        parser.error(f"expected Godot .NET 4.7, found {version}; pass --godot or KAS3_GODOT_DOTNET")
    if problem := common.missing(args.godot):
        parser.error(problem)
    with tempfile.TemporaryDirectory() as scratch:
        support = ("CmpCs.csproj", "CmpCs.sln", "project.godot", "main.tscn", "export_presets.cfg")
        files = [LANGUAGES / name for name in support] + [HERE / "main.gd"]
        inputs = files + sorted((HERE / "cases").glob("*.as")) + sorted((HERE / "cases").glob("*.cs"))
        digest = hashlib.sha256(b"".join(p.read_bytes() for p in inputs)).hexdigest()[:16]
        work = (args.keep.resolve() / digest) if args.keep else Path(scratch)
        work.mkdir(parents=True, exist_ok=True)
        program = common.export(args.godot, str(args.extension.resolve()), str(work),
                                project_files=files, project_folders=[str(HERE / "cases")], interpreter=True)
        library = None
        if "native" in modes:
            project = work / "project"
            paths = sorted(str(p.relative_to(project)) for p in (project / "cases").glob("*.as"))
            library, why = common.program_library(str(args.kas3c.resolve()), str(work), str(COMPILER),
                                                 project=str(project), script_paths=paths)
            if not library:
                raise SystemExit(why)
        print("case mode run median_us rss_delta_KiB", flush=True)
        failures = []
        for index in range(args.runs):
            for case in cases:
                for mode in modes[index % len(modes):] + modes[:index % len(modes)]:
                    try:
                        usec, rss = sample(program, mode, case, args.samples, args.warmup, library)
                    except RuntimeError as error:
                        failures.append(str(error))
                        print(f"FAILED {case} {mode}: {error}", flush=True)
                        continue
                    print(case, mode, index + 1, usec, rss if rss is not None else "-", flush=True)
        if failures:
            raise SystemExit(f"{len(failures)} failing benchmark runs")


if __name__ == "__main__":
    main()
