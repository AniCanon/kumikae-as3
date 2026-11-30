"""Force an older compiler to finish after a newer AS3 edit in the same Godot process."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


def check_latest_edit(native, check):
    with tempfile.TemporaryDirectory() as where:
        sources = Path(where) / "sources"
        sources.mkdir()
        (sources / "Version.as").write_text(
            "package { import godot.*; public class Version extends Node { public function version():int { return 1; } } }")
        project = native.project(where, sources, ["Version.as", os.path.join(native.tests, "godot_native/project.godot"),
                                                  os.path.join(native.tests, "play_reload_race.gd")])
        compiler = Path(where) / "gated-cxx"
        compiler.write_text("""#!/bin/sh
for n in 1 2 3; do
    if mkdir "started-$n.lock" 2>/dev/null; then break; fi
done
touch "started-$n"
if [ "$n" != 1 ]; then
    tries=0
    while [ ! -f "release-$n" ] && [ -d "$PWD" ] && [ "$tries" -lt 900 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    [ -f "release-$n" ] || exit 1
fi
exec """ + shlex.quote(native.compiler) + ' "$@"\n')
        compiler.chmod(0o755)
        env = dict(os.environ, KAS3_NATIVE_PLAY="1", KAS3_CXX=str(compiler))
        env.pop("KAS3_PROGRAM_LIBRARY", None)
        cache = Path(project) / ".godot/kas3"
        try:
            run = subprocess.run([native.godot, "--headless", "--path", project, "--script", "res://play_reload_race.gd"],
                                 env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        finally:
            if cache.exists():
                for build in (2, 3):
                    (cache / f"release-{build}").touch()
        events = [line for line in run.stdout.splitlines() if line.startswith("RACE ") or "the edited scripts run as native code." in line]
        check("play: only the latest edit returns to native code", run.returncode == 0 and events == [
            "RACE releasing latest build", "ActionScript: the edited scripts run as native code.", "RACE final version 3"],
              f"exit {run.returncode}\n{run.stdout[-2000:]}")
