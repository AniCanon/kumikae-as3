"""Build or reuse an iOS Simulator game and launch the selected device under the AS3 debugger."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_export import install_sigterm_handler
from mobile_launch import check_ios_app, debug_args


def build(args):
    output = Path(args.project).resolve() / ".godot/ios-simulator-debug"
    command = ["/bin/sh", str(Path(__file__).with_name("build-ios-simulator.sh")), args.project, str(output),
               args.godot, args.template, args.library, args.preset, args.section, args.bundle]
    last_line = ""
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True, errors="replace") as process:
        for line in process.stdout:
            print(line, end="", flush=True)
            if line.strip():
                last_line = line.strip()
        if process.wait():
            raise ValueError("The iOS Simulator build failed. See the build output above.")
    return Path(last_line)


def launch(args):
    simctl = ["/usr/bin/xcrun", "simctl"]
    flags = debug_args("127.0.0.1")
    if not flags:
        raise ValueError("The simulator debugger requires a listening AS3 debug session.")
    app = None
    if args.app:
        app = Path(args.app).expanduser().resolve()
    elif args.preset:
        app = build(args)
    subprocess.run([*simctl, "bootstatus", args.device, "-b"], check=True, timeout=180)
    if app is not None:
        check_ios_app(app, args.bundle, debug=True)
        subprocess.run([*simctl, "install", args.device, str(app)], check=True, timeout=180)
    else:
        container = subprocess.check_output([*simctl, "get_app_container", args.device, args.bundle, "app"],
                                            text=True, timeout=30).strip()
        check_ios_app(Path(container), args.bundle, debug=True)
    print("Launching AS3 debugger on iOS Simulator…", flush=True)
    os.execv(simctl[0], [*simctl, "launch", "--console", "--terminate-running-process", args.device, args.bundle, *flags])


if __name__ == "__main__":
    install_sigterm_handler()
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("project", "device", "bundle"):
        parser.add_argument("--" + name, required=True)
    for name in ("godot", "template", "library", "preset", "section", "app"):
        parser.add_argument("--" + name, default="")
    try:
        launch(parser.parse_args())
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
