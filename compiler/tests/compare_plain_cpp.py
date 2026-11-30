#!/usr/bin/env python3
"""Compare the generated files of a baseline checkout's executable programs with two local compilers."""
import argparse
import difflib
import subprocess
import tempfile
from pathlib import Path


def programs(tests):
    cases = tests / "run"
    names = sorted({p.stem for p in cases.iterdir() if p.suffix in (".as", ".args")})
    for name in names:
        manifest = cases / (name + ".args")
        files = manifest.read_text().split() if manifest.exists() else [name + ".as"]
        yield name, cases, files
    for path in sorted((cases / "stopped").glob("*.as")):
        yield "stopped/" + path.stem, path.parent, [path.name]
    for path in sorted((tests / "bench").glob("*.as")):
        yield "bench/" + path.stem, path.parent, [path.name]
    for directory in ("godot_project", "godot_native", "godot_direct", "bench/by_name"):
        project = tests / directory
        scripts = sorted(path.relative_to(project).as_posix() for path in project.rglob("*.as"))
        if scripts:
            yield directory, project, ["--godot", *scripts]
    corpus = tests / "corpus"
    listed = (corpus / "runs.txt").read_text().split()
    listed += [line.split()[0] for line in (corpus / "waits.txt").read_text().splitlines() if line.strip()]
    for name in sorted(listed):
        scripts = [name + ".as"]
        if name == "PerNodeProcess":
            scripts.append("PerNodeChild.as")
        yield "corpus/" + name, corpus, ["--godot", *scripts]
    languages = tests / "bench" / "languages"
    yield "untyped frame benchmark", languages, ["--godot", "Untyped.as"]
    frames = sorted(path.relative_to(languages).as_posix() for path in (languages / "frames").glob("*.as"))
    if frames:
        yield "Godot frame benchmarks", languages, ["--godot", "CmpAs.as", *frames]


def generated(compiler, cwd, arguments, out):
    child = subprocess.run([compiler, "cpp", *arguments, "-o", out], cwd=cwd, capture_output=True, text=True, timeout=120)
    if child.returncode:
        raise RuntimeError(f"{compiler} {' '.join(arguments)}\n{child.stderr}")
    files = {p.relative_to(out): p.read_bytes() for p in out.rglob("*") if p.is_file()}
    if not files:
        raise RuntimeError(f"{compiler} emitted no files for {' '.join(arguments)}")
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline_compiler", type=Path)
    parser.add_argument("candidate_compiler", type=Path)
    parser.add_argument("baseline_tests", type=Path, help="compiler/tests from the baseline source checkout")
    parser.add_argument("--show", action="store_true", help="print unified diffs for each differing generated file")
    args = parser.parse_args()
    base, candidate = args.baseline_compiler.resolve(), args.candidate_compiler.resolve()
    failures = cases = files = 0
    for name, folder, source in programs(args.baseline_tests.resolve()):
        for flags in ([], ["--unit"], ["--remember"], ["--unit", "--remember"]):
            cases += 1
            with tempfile.TemporaryDirectory() as scratch:
                a = generated(base, folder, [*flags, *source], Path(scratch) / "before")
                b = generated(candidate, folder, [*flags, *source], Path(scratch) / "after")
            files += len(a)
            different = [p for p in sorted(a.keys() | b.keys()) if a.get(p) != b.get(p)]
            if different:
                failures += 1
                print(f"{name} {' '.join(flags)}  {', '.join(map(str, different))}")
            if args.show:
                for path in different:
                    before = a.get(path, b"").decode().splitlines()
                    after = b.get(path, b"").decode().splitlines()
                    print("\n".join(difflib.unified_diff(before, after, str(path), str(path), lineterm="")))
    print(f"plain C++: {cases} comparisons, {files} generated files, {failures} differing comparisons")
    return int(failures != 0)


if __name__ == "__main__":
    raise SystemExit(main())
