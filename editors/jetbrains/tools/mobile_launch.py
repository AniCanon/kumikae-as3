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


def user_args_start(args):
    return next((i for i, arg in enumerate(args) if arg in ("--", "++")), len(args))


def debug_args(host, game_args=()):
    port = debug_port()
    if port is None:
        return list(game_args)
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
    args.extend(game_args)
    if os.environ.get("KAS3_LIVE_INSPECTION") == "1":
        if user_args_start(args) == len(args):
            args.append("--")
        args.append("--kas3-inspect")
    return args


def android_command_line(existing):
    # Godot's Android exporter itself splits on spaces. Preserve the user's arguments after --.
    tokens = existing.split()
    rest = user_args_start(tokens)
    engine = iter(tokens[:rest])
    keep = []
    for arg in engine:
        if arg in ("--remote-debug", "-b", "--breakpoints"):
            next(engine, None)
        else:
            keep.append(arg)
    return " ".join(debug_args("127.0.0.1", keep + tokens[rest:]))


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
        try:
            subprocess.run(["/usr/bin/xcrun", "devicectl", "device", "info", "details", "--device", device,
                            "--quiet", "--timeout", "12", "--json-output", str(info)], check=True, timeout=15)
            props = json.loads(info.read_text())["result"]["connectionProperties"]
        except (subprocess.SubprocessError, OSError, KeyError, ValueError) as failure:
            raise ValueError("Xcode could not reach the selected iPhone. Please unlock it, trust this Mac, "
                             "and reconnect by cable or on the same Wi-Fi. Then press Debug again.") from failure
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
    raise ValueError("Xcode could not determine a route to the selected iPhone. Please unlock it, trust this Mac, "
                     "and reconnect by cable or on the same Wi-Fi. Then press Debug again.")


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
                    # Godot 4.7's standalone v3/v4 packs store the index at the offset in the header.
                    # Looking only at the index avoids scanning game textures or matching an asset's contents.
                    if len(data) < 40 or data[:4] != b"GDPC" or int.from_bytes(data[4:8], "little") not in (3, 4):
                        continue
                    if int.from_bytes(data[20:24], "little") & 1:
                        return  # Only the game can read an encrypted index; let its debugger connect.
                    directory = int.from_bytes(data[32:40], "little")
                    if directory >= 40 and data.find(b".kas3/debug.kas3", directory) >= 0:
                        return
        raise ValueError("This app has no AS3 source debug information. Choose the game's iOS preset to build it with Debug.")
