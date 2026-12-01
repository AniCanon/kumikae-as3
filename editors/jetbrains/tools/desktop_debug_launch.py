"""Launch a visible desktop Godot game under Rider's session-owned AS3 debugger."""
import argparse
import filecmp
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_export


def debug_project(project, kit, stage):
    platform, library = game_export.host_extension()
    # The common case runs in place, preserving Godot's imported resources and source watching.
    text = (project / "kas3.gdextension").read_text()
    debug_libraries = re.findall(r'(?m)^\s*' + platform + r'(?:\.[\w-]+)*\s*=\s*"res://([^"]+)"', text)
    source = kit / library
    if not source.is_file():
        raise ValueError(f"The installed Kumikae kit is missing {library}.")
    if debug_libraries and all((project / path).is_file() and filecmp.cmp(project / path, source, shallow=False)
                               for path in set(debug_libraries)):
        return project

    game_export.stage_game(project, stage, None)
    game_export.stage_debug_host(stage, kit)
    # Follow edits to existing AS3 files in an older project during this session.
    for script in stage.rglob("*.as"):
        original = project / script.relative_to(stage)
        alias = script.with_name(script.name + ".rider-link")
        try:
            alias.symlink_to(original)
        except OSError:
            continue
        alias.replace(script)
    return stage


def main():
    from mobile_launch import debug_args

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("kit", type=Path)
    parser.add_argument("godot")
    parser.add_argument("scene")
    args = parser.parse_args()
    game_export.install_sigterm_handler()
    with tempfile.TemporaryDirectory(prefix="kumikae-desktop-debug-") as temp:
        root = debug_project(args.project.resolve(), args.kit, Path(temp) / "game")
        if not (root / ".godot/uid_cache.bin").is_file():
            game_export.run_export([args.godot, "--headless", "--path", root, "--import"])
        game_args = [args.scene] if args.scene != "main" else []
        game_args.extend(["--", "--kas3-debug"])
        command = [args.godot, "--path", root, *debug_args("127.0.0.1", game_args)]
        print("Launching AS3 debugger on desktop…", flush=True)
        game_export.run_export(command, timeout=None)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError) as error:
        sys.exit(str(error))
