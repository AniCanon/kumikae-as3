"""Check a native game before an edit, during its background rebuild and after installing the new library."""
import os
from pathlib import Path
import subprocess
import threading

from play_godot import PATIENCE, cache, libraries, settled


def check_native_edit(godot, project):
    path = Path(project)
    env = dict(os.environ, KAS3_NATIVE_PLAY="1", KAS3_NATIVE_COUNTS="1", KAS3_NATIVE_ALLOCATION_PROBE="NativeEdit/result")
    env.pop("KAS3_PROGRAM_LIBRARY", None)
    env["KAS3_TEST_BUILD_SECONDS"] = str(PATIENCE)
    cmd = [godot, "--headless", "--path", project, "--max-fps", "240"]
    warm = subprocess.run(cmd, env=dict(env, KAS3_WARM_NATIVE="1"), text=True, capture_output=True, timeout=PATIENCE + 30)
    assert warm.returncode == 0 and "WARM 7" in warm.stdout and settled(project) and libraries(project), warm.stdout + warm.stderr
    original = (path / "NativeEdit.as").read_text()
    first_library = Path(cache(project)) / libraries(project)[0]
    lines = []
    with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) as game:
        def observe():
            for line in game.stdout:
                lines.append(line)
                if "ActionScript: the edited scripts run as native code." in line:
                    (path / "native_is_ready").touch()
        reader = threading.Thread(target=observe)
        reader.start()
        try:
            status = game.wait(timeout=PATIENCE + 30)
        finally:
            if game.poll() is None:
                game.kill()
            reader.join()
    output = "".join(lines)
    assert status == 0 and "ActionScript: the scripts run as native code." in output, output
    assert "NATIVE_EDIT [1, 2, 3] 1/12 2/21 3/36  result=42" in output, output
    assert "kas3: typed call allocations 0" in output and "NATIVE_EDIT deferred=true" in output, output
    assert "scripts have errors and were not reloaded" in output and "NATIVE_EDIT rejected value=24 job=17" in output, output
    assert "Reload cannot rebind the active worker handler Accumulator" in output, output
    assert "object of the class 'LiveOnlyInStatic' is alive" in output, output
    assert "NATIVE_EDIT accepted cancellations=1" in output, output
    assert "NATIVE_EDIT next constructor=34 closures=42" in output, output
    # Only onMessage uses AtomicAdd. Both native worker generations executed one call.
    assert output.count("kas3:   1 AtomicAdd") == 2, output
    assert settled(project), output
    # The same edited library is now cached. Explicit, manually supplied code keeps its own build policy.
    (path / "NativeEdit.as").write_text(original)
    manual = subprocess.run(cmd, env=dict(env, KAS3_MANUAL_NATIVE="1", KAS3_PROGRAM_LIBRARY=str(first_library)),
                            text=True, capture_output=True, timeout=30)
    assert manual.returncode == 0 and "MANUAL_EDIT 23" in manual.stdout, manual.stdout + manual.stderr
    assert "ActionScript: the edited scripts run as native code." not in manual.stdout, manual.stdout
    return output
