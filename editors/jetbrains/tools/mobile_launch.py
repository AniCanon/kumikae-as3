"""Godot source debugger launch arguments and mobile device transports."""
from contextlib import contextmanager
import ipaddress
import json
import mmap
import os
from pathlib import Path
import plistlib
import re
import socket
import subprocess
import tempfile


def debug_port():
    value = os.environ.get("KAS3_MOBILE_DEBUG_PORT")
    if value is None:
        return None
    if not value.isascii() or not value.isdecimal() or not 1 <= int(value) <= 65535:
        raise ValueError("Invalid mobile debug port.")
    return int(value)


def debug_args(host):
    port = debug_port()
    if port is None:
        return []
    # Godot splits the address at its final colon, including for unbracketed IPv6 addresses.
    address = ipaddress.ip_address(host)
    args = ["--remote-debug", f"tcp://{address}:{port}"]
    entries = json.loads(os.environ.get("KAS3_MOBILE_BREAKPOINTS", "[]"))
    if not isinstance(entries, list) or not all(isinstance(e, str) and
            re.fullmatch(r"res://[^\r\n]+:[1-9][0-9]*", e) for e in entries):
        raise ValueError("Invalid mobile startup breakpoints.")
    # Paths with a comma cannot be represented by Godot's startup list. The adapter also sends
    # all breakpoints individually over the debugger connection.
    startup = [e.replace(" ", "%20") for e in entries if "," not in e]
    if startup:
        args.extend(["--breakpoints", ",".join(startup)])
    return args


def android_command_line(existing):
    # Godot's Android exporter itself splits on spaces. Preserve the user's arguments after --.
    tokens = existing.split()
    rest = tokens.index("--") if "--" in tokens else len(tokens)
    engine = iter(tokens[:rest])
    keep = []
    for arg in engine:
        if arg in ("--remote-debug", "-b", "--breakpoints"):
            next(engine, None)
        else:
            keep.append(arg)
    return " ".join(debug_args("127.0.0.1") + keep + tokens[rest:])


@contextmanager
def android_reverse(adb):
    port = debug_port()
    if port is None:
        yield
        return
    tcp = f"tcp:{port}"
    subprocess.run([*adb, "reverse", "--no-rebind", tcp, tcp], check=True, timeout=15)
    try:
        yield
    finally:
        try:
            subprocess.run([*adb, "reverse", "--remove", tcp], timeout=10)
        except (OSError, subprocess.SubprocessError):
            pass  # A disconnected transport releases its own mappings.


def source_address(peer, family):
    for af, kind, protocol, _, addr in socket.getaddrinfo(peer, 9, family, socket.SOCK_DGRAM):
        with socket.socket(af, kind, protocol) as probe:
            try:
                probe.connect(addr)  # Route lookup only; no datagram is sent.
            except OSError:
                continue
            local = ipaddress.ip_address(probe.getsockname()[0])
            if not local.is_loopback and not local.is_link_local and not local.is_unspecified:
                return str(local)
    return None


def ios_debug_host(device):
    with tempfile.TemporaryDirectory(prefix="kumikae-device-route-") as folder:
        info = Path(folder) / "device.json"
        subprocess.run(["/usr/bin/xcrun", "devicectl", "device", "info", "details", "--device", device,
                        "--quiet", "--json-output", str(info)], check=True, timeout=30)
        props = json.loads(info.read_text())["result"]["connectionProperties"]
    tunnel = props.get("tunnelIPAddress")
    if tunnel:
        address = source_address(tunnel, socket.AF_INET6)
        if address:
            return address
    for peer in props.get("potentialHostnames", []):
        try:
            address = source_address(peer, socket.AF_INET)
        except socket.gaierror:
            continue
        if address:
            return address
    raise ValueError("Xcode could not determine the route to the selected iPhone. Reconnect it and press Debug again.")


def check_ios_app(app, bundle, debug=False):
    if not app.is_dir() or app.suffix != ".app":
        raise ValueError("The iOS .app folder does not exist: " + str(app))
    with (app / "Info.plist").open("rb") as stream:
        if plistlib.load(stream).get("CFBundleIdentifier") != bundle:
            raise ValueError("The app's bundle identifier differs from the run configuration.")
    if debug:
        for pack in app.glob("*.pck"):
            if pack.stat().st_size:
                with pack.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
                    if data.find(b".kas3/debug.kas3") >= 0:
                        return
        raise ValueError("This app has no AS3 source debug information. Choose the game's iOS preset to build it with Debug.")
