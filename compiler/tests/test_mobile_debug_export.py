"""Check that only opted-in mobile debug exports pack AS3 source stepping data."""
from pathlib import Path
import subprocess
import tempfile
import zipfile

import debugger_godot


def check(godot, extension, platforms):
    with tempfile.TemporaryDirectory(prefix="kas3-mobile-debug-export-") as tmp:
        root = Path(tmp) / "project"
        root.mkdir()
        debugger_godot.make_project(root, extension)
        (root / "Ignored.as").write_text("package { this deliberately does not parse; }")
        for platform in platforms:
            for debug, feature in ((True, True), (True, False), (False, True)):
                (root / "export_presets.cfg").write_text(
                    f'[preset.0]\nname="{platform}"\nplatform="{platform}"\n'
                    f'custom_features="{"kas3_source_debug" if feature else ""}"\n'
                    'export_filter="all_resources"\ninclude_filter="*.as"\nexclude_filter="Ignored.as"\n'
                    '[preset.0.options]\nactionscript/native_code=0\n')
                dest = str(Path(tmp) / f"{platform}-{debug}-{feature}.zip")
                # --export-pack selects just the project payload, --export-debug selects its debug feature set.
                cmd = [godot, "--headless", "--path", str(root)]
                if debug:
                    cmd.extend(("--export-debug", platform, dest))
                cmd.extend(("--export-pack", platform, dest))
                run = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=90)
                assert run.returncode == 0, run.stdout
                with zipfile.ZipFile(dest) as archive:
                    has_module = ".kas3/debug.kas3" in archive.namelist()
                    assert has_module == (debug and feature), (platform, debug, feature, run.stdout)
                    if has_module:
                        module = archive.read(".kas3/debug.kas3")
                        assert b"res://DebugProbe.as" in module and b"$debug:unused" in module
                        assert b"res://Ignored.as" not in module
            print(f"{platform}: debug IR, source map, excluded scripts and release selection OK", flush=True)


if __name__ == "__main__":
    import sys
    check(sys.argv[1], sys.argv[2], sys.argv[3:])
