"""Extract native names for dynamic signals and paused debugger property inspection."""
import json
from pathlib import Path
import sys


def select(lines):
    members = {}
    owner = method = None
    for line in lines:
        key, value = line.rstrip("\n").split("=", 1)
        words = value.split()
        if key == "GodotObject":
            owner = words[0]
        if key == "GodotObject.emitSignal":
            method = (words[0], words[2])
        if words[1:] != ["signal"] and words[1:3] not in (["property", "Variant"], ["property", "Signal"]):
            continue
        name = key.rsplit(".", 1)[1]
        if members.setdefault(name, words[0]) != words[0]:
            raise ValueError(f"Ambiguous Godot spelling for signal member {name}")
    if not owner or not method:
        raise ValueError("Missing GodotObject.emitSignal binding")
    return members, (owner, *method)


def write_debug_properties(source, destination):
    properties = {}
    for line in source:
        key, value = line.rstrip("\n").split("=", 1)
        words = value.split()
        if len(words) < 2 or words[1] != "property":
            continue
        native, as3 = words[0], key.rsplit(".", 1)[1]
        if properties.setdefault(native, as3) != as3:
            raise ValueError(f"Ambiguous AS3 spelling for native property {native}")
    lines = ["// Generated from the AS3 property declarations in Godot's name table.", "namespace kas3 {",
             "struct DebugPropertyName { const char *native, *as3; };",
             "inline constexpr DebugPropertyName DEBUG_PROPERTY_NAMES[] = {"]
    lines.extend(f"\t{{ {json.dumps(native)}, {json.dumps(as3)} }}," for native, as3 in sorted(properties.items()))
    destination.write_text("\n".join([*lines, "};", "}"]) + "\n")


if __name__ == "__main__":
    with Path(sys.argv[1]).open() as source:
        members, emit = select(source)
        if len(sys.argv) > 3:
            source.seek(0)
            write_debug_properties(source, Path(sys.argv[3]))
    lines = ["// Generated from Godot's name table.", '#include <string_view>', "",
             "namespace kas3 {", "struct SignalMember { std::string_view as3, godot; };",
             "inline constexpr SignalMember SIGNAL_MEMBERS[] = {"]
    lines.extend(f"\t{{ {json.dumps(key)}, {json.dumps(value)} }}," for key, value in sorted(members.items()))
    lines += ["};", "inline constexpr const char *EMIT_BIND[] = { " + ", ".join(map(json.dumps, emit)) + " };", "}"]
    Path(sys.argv[2]).write_text("\n".join(lines) + "\n")
