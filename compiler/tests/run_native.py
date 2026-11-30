"""The programs of run/ as native code: the oracle of the C++ backend.

Usage: run_native.py <kas3c> <tests dir> <work dir> --cxx <compiler> [--include <dir>]... [--lib <archive>]...
                     [--flag <flag>]... [--jobs N] [--only <name>]... [--update] [--unit]

For each program of run/ (the same ones run_programs.py holds the interpreter to):

  1. `kas3c cpp` writes it as C++ into <work dir>/<name>. A program that uses something the backend does
     not translate yet is refused there with `not yet supported: <operation>`: it is counted as skipped,
     under that operation. Nothing but the generator decides that a program is skipped.
  2. The C++ is built with the flags generated code is meant for, warnings as errors, into a program
     library: a shared library that shows one symbol, `kas3_program`, and is linked against nothing of
     ours, so that a function of the runtime it reached by name and not through the host's table would be
     an undefined symbol and fail the build. The executable is the runtime's `main` (--lib) with that
     library. The runtime's headers are precompiled once for the
     run: every generated file reads them, and reading them is most of the time a file takes to build.
  3. The executable runs. Standard output must equal X.out; standard error (after what the compiler said,
     its warnings) must equal X.err, or be empty without one; the exit status is 1 for a program that ends
     in an error nothing catches and 0 otherwise. Nothing the program made may be left alive (status 3).

The benchmark programs of bench/ are built the same way and run with KAS3_NATIVE_COUNTS set: the host then
says how many times generated code left an operation to the library (a thunk). bench/native_counts.txt holds
the number for each, which is small and does not grow with the loop: a change that loses a fast path makes
it millions, and fails here and not only in a timing.

The programs of run/stopped/ never end by themselves: each is built the same way and run with a tenth of a
second for a call (KAS3_TIME_LIMIT_MS=100). It must be stopped by Error #1502 as the interpreter stops it:
status 1, X.out on standard output, and standard error that begins with X.err.

A set of programs that make objects in every way is built once more with `kas3c cpp --remember`, as Play
builds a game that is being edited, and run with KAS3_REMEMBER_CONSTRUCTIONS set: what each object is
constructed with is then remembered, in room made with the object, and the program must print the same and
leave nothing alive.

deep_frames, whose calls each hold a great deal, is run once more with a stack too small for it
(KAS3_STACK_KB): running out of stack must be Error #1023 too, never a crash. So is callbacks_nest, whose
calls pass through the library's own.

With --unit each program is written as one file of C++ (`kas3c cpp --unit`), as a release is built: the
sanitizer build runs the suite that way, the normal build with a file for each class, so both are held to
the same output.

native_skipped.txt lists the programs skipped and why. A program that is skipped and not on the list, or on
it and not skipped, fails: support is never lost unseen, and the list never goes stale. --update rewrites it;
read the result before committing it.

It runs at most four compilers at once unless --jobs says otherwise: it is one of several test groups run
side by side, and must leave them room. A step that takes too long (a compiler, a program) is that
program's failure, by name.

Prints the programs skipped, by operation, then `native: P passed, S skipped, F failed`.
"""
import concurrent.futures
import glob
import os
import shutil
import subprocess
import sys

from program_status import expected_status

# What generated code is built with (the design's flags), and as strictly as our own.
FLAGS = ["-std=c++17", "-O2", "-fno-exceptions", "-fno-rtti", "-ffp-contract=off", "-fno-unroll-loops", "-Wall", "-Wextra",
         "-Werror"]
# A program library: one symbol shown, and no symbol left to find when it is loaded (macOS's linker refuses
# one by itself; the others are told to).
LIBRARY_FLAGS = ["-shared", "-fPIC", "-fvisibility=hidden"] + ([] if sys.platform == "darwin" else ["-Wl,-z,defs"])
NOT_YET = "kas3c: not yet supported: "
MOST_JOBS = 4


def step(what, command, seconds, **more):
    """A command run to its end, or None if it took longer than it may: the caller says whose failure that is."""
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=seconds, **more)
    except subprocess.TimeoutExpired:
        timed_out.append("%s took more than %d seconds" % (what, seconds))
        return None


timed_out = []


def options(arguments):
    found = {"--cxx": [], "--include": [], "--lib": [], "--flag": [], "--jobs": [], "--only": [], "--unit": []}
    update = False
    i = 0
    while i < len(arguments):
        if arguments[i] == "--update":
            update = True
            i += 1
        elif arguments[i] == "--unit":
            found["--unit"] = ["--unit"]
            i += 1
        elif arguments[i] in found and i + 1 < len(arguments):
            found[arguments[i]].append(arguments[i + 1])
            i += 2
        else:
            sys.exit(__doc__)
    if len(found["--cxx"]) != 1:
        sys.exit(__doc__)
    return found, update


if len(sys.argv) < 4:
    sys.exit(__doc__)
kas3c = os.path.abspath(sys.argv[1])
tests = os.path.abspath(sys.argv[2])
work = os.path.abspath(sys.argv[3])
given, update = options(sys.argv[4:])
# As run_programs.py fixes them: Date's now and the zone, leaks reported, and no program held to Flash's
# fifteen seconds, which a machine too busy to run one in that time would end it with.
environment = dict(os.environ, KAS3_REPORT_LEAKS="1", KAS3_NOW="1763217551123", TZ="PST8PDT,M3.2.0,M11.1.0", KAS3_TIME_LIMIT_MS="0")
folder = os.path.join(tests, "run")


def precompiled():
    """The flags that give each build the runtime's headers, precompiled into the work folder."""
    folder_ = os.path.join(work, "precompiled")
    os.makedirs(folder_, exist_ok=True)
    header = os.path.join(folder_, "kas3_all.h")
    with open(header, "w") as handle:
        handle.write('#define KAS3_PROGRAM_LIBRARY 1\n#include "kas3.h"\n\n#include <cmath>\n#include <cstdint>\n#include <limits>\n')
    built = step("the runtime's headers", [given["--cxx"][0], *FLAGS, *given["--flag"], *includes, "-x", "c++-header", header, "-o", header + ".gch"], 600)
    if built is None or built.returncode != 0:
        sys.exit("the runtime's headers did not build\n" + (built.stderr[-4000:] if built else timed_out[-1]))
    return ["-include", header]


def expected(path, missing=""):
    return open(path).read() if os.path.exists(path) else missing


def build(files, sources_in, out, more=()):
    """The files as an executable in out: ("", what kas3c said), ("skipped", operation) or ("failed", why)."""
    shutil.rmtree(out, ignore_errors=True)
    name = os.path.basename(out)
    written = step("%s: kas3c cpp" % name, [kas3c, "cpp", *given["--unit"], *more, *files, "-o", out], 120, cwd=sources_in)
    if written is None:
        return "failed", "kas3c cpp took more than 120 seconds"
    lines = written.stderr.splitlines()
    if written.returncode != 0:
        if lines and lines[-1].startswith(NOT_YET):
            return "skipped", lines[-1][len(NOT_YET):]
        return "failed", "kas3c cpp: exit %d\n%s" % (written.returncode, written.stderr)
    executable = os.path.join(out, "program")
    sources = sorted(glob.glob(os.path.join(out, "*.cpp")))
    library = os.path.join(out, "libprogram.dylib" if sys.platform == "darwin" else "libprogram.so")
    built = step("%s: the C++ build" % name, [given["--cxx"][0], *FLAGS, *given["--flag"], *LIBRARY_FLAGS, *includes, *headers, *sources, "-o", library], 600)
    if built is None:
        return "failed", "the C++ took more than 600 seconds to build"
    if built.returncode != 0:
        return "failed", "the C++ did not build\n" + built.stderr[-4000:]
    driver = [*FLAGS, *includes, os.path.join(tests, "append_failure_main.cpp")] if name == "append_string" else []
    linked = step("%s: the link" % name, [given["--cxx"][0], *given["--flag"], *driver, library, *given["--lib"], "-Wl,-rpath," + out, "-o", executable], 600)
    if linked is None:
        return "failed", "the program took more than 600 seconds to link"
    if linked.returncode != 0:
        return "failed", "the program did not link\n" + linked.stderr[-4000:]
    return "", written.stderr


def one(name):
    """A program's outcome: ("skipped", operation), ("passed", ""), or ("failed", why)."""
    base = os.path.join(folder, name)
    files = open(base + ".args").read().split() if os.path.exists(base + ".args") else [name + ".as"]
    out = os.path.join(work, name)
    what, said = build(files, folder, out)
    if what:
        return what, said
    try:
        ran = subprocess.run([os.path.join(out, "program")], capture_output=True, text=True, cwd=folder, timeout=120, env=environment)
    except subprocess.TimeoutExpired:
        return "failed", "it ran for more than 120 seconds"
    problems = []
    if ran.stdout != expected(base + ".out"):
        problems.append("--- output expected\n%s--- output\n%s" % (expected(base + ".out"), ran.stdout))
    errors = said + ran.stderr
    if errors != expected(base + ".err"):
        problems.append("--- errors expected\n%s--- errors\n%s" % (expected(base + ".err"), errors))
    if ran.returncode != expected_status(base):
        problems.append("exit %d" % ran.returncode)
    return ("failed", "\n".join(problems)) if problems else ("passed", "")


def stopped(name):
    """A program of run/stopped/ (named "stopped/X"): ("passed", "") if the time limit stops it as it must, or ("failed", why)."""
    sources_in = os.path.join(folder, "stopped")
    base = os.path.join(sources_in, name[len("stopped/"):])
    out = os.path.join(work, name.replace("/", "_"))
    what, said = build([os.path.basename(base) + ".as"], sources_in, out)
    if what:
        return "failed", "%s: %s" % (what, said)
    try:
        ran = subprocess.run([os.path.join(out, "program")], capture_output=True, text=True, cwd=sources_in, timeout=60,
                             env=dict(environment, KAS3_TIME_LIMIT_MS="100"))
    except subprocess.TimeoutExpired:
        return "failed", "it was not stopped: it ran for more than 60 seconds"
    problems = []
    if ran.stdout != expected(base + ".out"):
        problems.append("--- output expected\n%s--- output\n%s" % (expected(base + ".out"), ran.stdout))
    error = expected(base + ".err", "no .err")
    if (error and not ran.stderr.startswith(error)) or (not error and ran.stderr):
        problems.append("--- errors expected to begin with\n%s--- errors\n%s" % (expected(base + ".err"), ran.stderr[:600]))
    status = expected_status(base) if os.path.exists(base + ".status") else 1
    if ran.returncode != status:
        problems.append("exit %d" % ran.returncode)
    return ("failed", "\n".join(problems)) if problems else ("passed", "")


# Programs that make objects in every way: with defaults and without, of classes that extend others, with
# text, objects and untyped values for arguments, in loops that let them go, by the library and by name.
REMEMBERED = ("classes", "class_setup_order", "class_statics", "class_values", "closures", "errors", "field_classes", "last_use",
              "loops_counted", "object_calls", "objects_recycled", "rest_parameters", "static_const_still", "statics", "vector_of_object",
              "virtual_calls")


# Those of them that make objects of a class whose constructors can be run again: the host must have been told.
TELLING = ("remembered/class_values", "remembered/objects_recycled", "remembered/static_const_still", "remembered/virtual_calls")


def remembered(name):
    """A program (named "remembered/X") built to tell what its objects are constructed with, and run with that
    remembered: ("passed", "") if it does what it does without, or ("failed", why)."""
    base = os.path.join(folder, name[len("remembered/"):])
    out = os.path.join(work, name.replace("/", "_"))
    what, said = build([os.path.basename(base) + ".as"], folder, out, ["--remember"])
    if what:
        return "failed", "%s: %s" % (what, said)
    try:
        ran = subprocess.run([os.path.join(out, "program")], capture_output=True, text=True, cwd=folder, timeout=120,
                             env=dict(environment, KAS3_REMEMBER_CONSTRUCTIONS="1"))
    except subprocess.TimeoutExpired:
        return "failed", "it ran for more than 120 seconds"
    problems = []
    if ran.stdout != expected(base + ".out"):
        problems.append("--- output expected\n%s--- output\n%s" % (expected(base + ".out"), ran.stdout))
    if said + ran.stderr != expected(base + ".err"):
        problems.append("--- errors expected\n%s--- errors\n%s" % (expected(base + ".err"), said + ran.stderr))
    if ran.returncode != expected_status(base):
        problems.append("exit %d" % ran.returncode)
    # That it was remembered at all: the host says how many constructions it was told of.
    counted = subprocess.run([os.path.join(out, "program")], capture_output=True, text=True, cwd=folder, timeout=120,
                             env=dict(environment, KAS3_REMEMBER_CONSTRUCTIONS="1", KAS3_NATIVE_COUNTS="1"))
    told = [line for line in counted.stderr.splitlines() if line.startswith("kas3:   told of ")]
    if len(told) != 1 or (name in TELLING and told[0].startswith("kas3:   told of 0 ")):
        problems.append("the host does not say what it was told: %s" % counted.stderr[-300:])
    return ("failed", "\n".join(problems)) if problems else ("passed", "")


names = sorted({os.path.splitext(os.path.basename(path))[0]
                for path in glob.glob(os.path.join(folder, "*.as")) + glob.glob(os.path.join(folder, "*.args"))})
names += ["remembered/" + name for name in REMEMBERED]
names += sorted("stopped/" + os.path.splitext(os.path.basename(path))[0] for path in glob.glob(os.path.join(folder, "stopped", "*.as")))
if given["--only"]:
    names = [name for name in names if name in given["--only"]]
includes = [flag for folder_ in given["--include"] for flag in ("-I", folder_)]
headers = precompiled()
jobs = int(given["--jobs"][0]) if given["--jobs"] else min(MOST_JOBS, os.cpu_count() or MOST_JOBS)
with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
    run_one = lambda name: stopped(name) if name.startswith("stopped/") else remembered(name) if name.startswith("remembered/") else one(name)
    outcomes = dict(zip(names, pool.map(run_one, names)))

failures = ["%s\n%s" % (name, why) for name, (what, why) in outcomes.items() if what == "failed"]
skipped = {name: why for name, (what, why) in outcomes.items() if what == "skipped"}
passed = sum(1 for what, _ in outcomes.values() if what == "passed")

# The owner always reports its native host. Only an eligible handler opens a second one.
for name, hosts in (("worker_mailbox", 2), ("worker_fallback", 1), ("worker_shutdown", 2)):
    if outcomes.get(name, ("", ""))[0] == "passed":
        run = step(name + " with counted hosts", [os.path.join(work, name, "program")], 10, cwd=folder,
                   env=dict(environment, KAS3_NATIVE_COUNTS="1"))
        if run is None or run.returncode or run.stderr.count("kas3: counts thunks=") != hosts:
            failures.append(name + ": expected %d native hosts, got %s" % (hosts, run.stderr[-600:] if run else "timeout"))

if outcomes.get("append_string", ("", ""))[0] == "passed":
    failed_append = step("append_string with an allocation failure", [os.path.join(work, "append_string", "program"), "--fail-append"],
                         120, cwd=folder, env=environment)
    wanted = expected(os.path.join(folder, "append_string.out")).removesuffix("old/retry\n") + "1000 old\n"
    if failed_append is None or failed_append.returncode or failed_append.stdout != wanted or failed_append.stderr:
        failures.append("append_string lost the prefix on allocation failure: " + str(failed_append))

if outcomes.get("deep_frames", ("", ""))[0] == "passed":
    small = step("deep_frames with a small stack", [os.path.join(work, "deep_frames", "program")], 120, cwd=folder,
                 env=dict(environment, KAS3_STACK_KB="4096"))
    if small is None:
        failures.append("deep_frames with a small stack ran for more than 120 seconds")
    elif small.returncode != 1 or "Error #1023" not in small.stderr or "9968 more" in small.stderr:
        failures.append("deep_frames with a small stack: exit %d\n%s" % (small.returncode, small.stderr[-600:]))

if outcomes.get("callbacks_nest", ("", ""))[0] == "passed":
    small = step("callbacks_nest with a small stack", [os.path.join(work, "callbacks_nest", "program")], 120, cwd=folder,
                 env=dict(environment, KAS3_STACK_KB="4096"))
    if small is None:
        failures.append("callbacks_nest with a small stack ran for more than 120 seconds")
    else:
        overflowed = "Error #1023" in small.stderr or "1023 " in small.stdout
        if small.returncode not in (0, 1) or not overflowed or "Sanitizer" in small.stderr or (small.returncode == 1) != small.stderr.startswith("Error: Error #1023"):
            failures.append("callbacks_nest with a small stack: exit %d\n%s%s" % (small.returncode, small.stdout[-300:], small.stderr[-600:]))

def counted(name):
    """What the host counted while a benchmark program ran, as native_counts.txt writes it; or why there is none."""
    out = os.path.join(work, "bench_" + name)
    what, said = build([name + ".as"], os.path.join(tests, "bench"), out)
    if what:
        return "%s: %s" % (what, said)
    ran = step("bench/%s" % name, [os.path.join(out, "program")], 300, env=dict(environment, KAS3_NATIVE_COUNTS="1"))
    if ran is None:
        return "it ran for more than 300 seconds"
    found = [line for line in ran.stderr.splitlines() if line.startswith("kas3: counts ")]
    if ran.returncode != 0 or len(found) != 1:
        return "exit %d, and no counts:\n%s" % (ran.returncode, ran.stderr[-600:])
    return found[0][len("kas3: counts "):] + "".join("\n" + line for line in ran.stderr.splitlines() if line.startswith("kas3:   "))


counts_path = os.path.join(tests, "bench", "native_counts.txt")
if not given["--only"]:
    wanted = dict(line.split(": ", 1) for line in expected(counts_path).splitlines() if not line.startswith("#"))
    for name in sorted(wanted):
        got = counted(name)
        if got.split("\n")[0] != wanted[name]:
            failures.append("bench/%s: native_counts.txt says %s, the run says %s" % (name, wanted[name], got))

listed_path = os.path.join(tests, "native_skipped.txt")
if not given["--only"]:
    text = "".join("%s: %s\n" % (name, skipped[name]) for name in sorted(skipped))
    if update:
        with open(listed_path, "w") as handle:
            handle.write(text)
    listed = dict(line.split(": ", 1) for line in expected(listed_path).splitlines())
    for name in sorted(set(skipped) | set(listed)):
        if skipped.get(name) != listed.get(name):
            failures.append("%s: native_skipped.txt says %s, the generator says %s" % (
                name, listed.get(name, "it is translated"), skipped.get(name, "it is translated")))

by_operation = {}
for name, operation in skipped.items():
    by_operation.setdefault(operation, []).append(name)
for operation in sorted(by_operation, key=lambda each: (-len(by_operation[each]), each)):
    print("skipped, %s: %s" % (operation, " ".join(sorted(by_operation[operation]))))
for failure in failures:
    print("FAIL " + failure)
print("native: %d passed, %d skipped, %d failed" % (passed, len(skipped), len(failures)))
sys.exit(1 if failures else 0)
