"""A Rider Debug session stages matching exporter/runtime and connects the app without project edits."""
import json
import os
from pathlib import Path
import subprocess
import struct
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import game_export
import mobile_launch


class MobileLaunchTest(unittest.TestCase):
    def test_startup_args_use_godot_resource_names_and_validate_the_port(self):
        with patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "34567", "KAS3_MOBILE_BREAKPOINTS":
                        json.dumps(["res://my scripts/Test.as:17", "res://B.as:4"])}, clear=True):
            self.assertEqual(mobile_launch.debug_args("127.0.0.1"),
                             ["--remote-debug", "tcp://127.0.0.1:34567", "--breakpoints",
                              "res://my%20scripts/Test.as:17,res://B.as:4"])
            os.environ["KAS3_MOBILE_DEBUG_PORT"] = "66000"
            with self.assertRaisesRegex(ValueError, "port"):
                mobile_launch.debug_args("127.0.0.1")
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(mobile_launch.debug_args("127.0.0.1"), [])

    def test_only_managed_peer_opts_in_and_preserves_game_arguments(self):
        existing = "--verbose -- --seed 4"
        with patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "34567"}, clear=True):
            base = ["--remote-debug", "tcp://127.0.0.1:34567"]
            self.assertEqual(mobile_launch.debug_args("127.0.0.1"), base)
            self.assertEqual(mobile_launch.android_command_line(existing).split(), base + existing.split())
            os.environ["KAS3_LIVE_INSPECTION"] = "1"
            self.assertEqual(mobile_launch.debug_args("127.0.0.1"), base + ["--", "--kas3-inspect"])
            desktop = ["res://scenes/menu.tscn", "--", "--kas3-debug"]
            self.assertEqual(mobile_launch.debug_args("127.0.0.1", desktop), base + desktop + ["--kas3-inspect"])
            self.assertEqual(mobile_launch.android_command_line(existing).split(), base + existing.split() + ["--kas3-inspect"])
            alternate = "++ --breakpoints my-game-argument"
            self.assertEqual(mobile_launch.android_command_line(alternate).split(), base + alternate.split() + ["--kas3-inspect"])

    def test_debug_upgrades_old_game_only_in_selected_stage(self):
        with tempfile.TemporaryDirectory() as folder, patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "34567"}):
            root = Path(folder)
            kit = root / "kit"
            project = root / "project"
            project.mkdir()
            (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="Desktop"\n')
            descriptor = '[libraries]\nmacos.debug="res://old.dylib"\nandroid.arm64="res://old.so"\n'
            (project / "kas3.gdextension").write_text(descriptor)
            cfg = ('[preset.0]\nname="Phone"\nplatform="Android"\ncustom_features="game"\n'
                   '[preset.0.options]\npermissions/internet=false\n'
                   'command_line/extra_args="--verbose --remote-debug tcp://old:1 -- level"\n'
                   '[preset.1]\nname="Store"\nplatform="Android"\ncustom_features="store"\n')
            (project / "export_presets.cfg").write_text(cfg)
            android = kit / "debug/android/arm64-v8a/libkas3_godot.so"
            android.parent.mkdir(parents=True)
            android.write_bytes(b"Android debugger")
            host = kit / "libkas3_godot.dylib"
            host.write_bytes(b"host importer")
            stage = root / "stage"
            game_export.stage_game(project, stage, None)
            with patch.object(sys, "platform", "darwin"):
                for _ in range(2):
                    game_export.stage_mobile_debug(stage, kit, "Android", "Phone")
            staged = (stage / "kas3.gdextension").read_text()
            self.assertIn('macos = "res://bin/libkas3_godot.dylib"', staged)
            self.assertNotIn("macos.debug", staged)
            self.assertNotIn("res://old.so", staged)
            self.assertEqual(staged.count("android.debug"), 1)
            self.assertEqual((stage / "bin" / host.name).read_bytes(), b"host importer")
            self.assertEqual((stage / "bin" / android.relative_to(kit)).read_bytes(), b"Android debugger")
            presets = game_export.preset_sections(stage)
            self.assertEqual(presets["preset.0"]["custom_features"], "game,kas3_source_debug")
            self.assertEqual(presets["preset.1"]["custom_features"], "store")
            self.assertEqual(presets["preset.0.options"]["command_line/extra_args"],
                             "--remote-debug tcp://127.0.0.1:34567 --verbose -- level")
            self.assertIn("permissions/internet=true", (stage / "export_presets.cfg").read_text())
            staged_game = (stage / "project.godot").read_text()
            self.assertIn("textures/vram_compression/import_etc2_astc=true", staged_game)
            icon, = stage.glob("kumikae-debug-icon-*.svg")
            self.assertIn(f'config/icon="res://{icon.name}"', staged_game)
            self.assertIn("<svg", icon.read_text())
            self.assertNotIn("config/icon", (project / "project.godot").read_text())
            self.assertEqual((project / "export_presets.cfg").read_text(), cfg)
            self.assertEqual((project / "kas3.gdextension").read_text(), descriptor)

    def test_reverse_is_removed_only_after_this_session_acquires_it(self):
        adc = ["adb", "-s", "selected"]
        with patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "43123"}), patch.object(subprocess, "run") as run:
            with self.assertRaises(KeyboardInterrupt):
                with mobile_launch.android_reverse(adc):
                    raise KeyboardInterrupt()
            self.assertEqual([call.args[0] for call in run.call_args_list],
                             [adc + ["reverse", "--no-rebind", "tcp:43123", "tcp:43123"],
                              adc + ["reverse", "--remove", "tcp:43123"]])
            run.reset_mock()
            run.side_effect = subprocess.CalledProcessError(1, "adb")
            with self.assertRaises(subprocess.CalledProcessError):
                with mobile_launch.android_reverse(adc):
                    self.fail("entered despite collision")
            self.assertEqual(run.call_count, 1)

    def test_unreachable_iphone_reports_how_to_reconnect(self):
        with patch.object(subprocess, "run", side_effect=subprocess.TimeoutExpired("devicectl", 12)):
            with self.assertRaisesRegex(ValueError, r"selected iPhone.+unlock.+Wi-Fi"):
                mobile_launch.ios_debug_host("selected")

    def test_coredevice_tunnel_precedes_other_network_interfaces(self):
        def details(command, **kwargs):
            Path(command[command.index("--json-output") + 1]).write_text(json.dumps(
                {"result": {"connectionProperties": {"tunnelIPAddress": "fd4d::1", "potentialHostnames": ["phone.local"]}}}))
        with patch.object(subprocess, "run", side_effect=details), patch.object(mobile_launch, "source_address", return_value="fd4d::2") as route:
            self.assertEqual(mobile_launch.ios_debug_host("selected"), "fd4d::2")
            route.assert_called_once_with("fd4d::1", mobile_launch.socket.AF_INET6)
        with patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "43123", "KAS3_MOBILE_BREAKPOINTS": "[]"}):
            self.assertEqual(mobile_launch.debug_args("fd4d::2"), ["--remote-debug", "tcp://fd4d::2:43123"])

    def test_ios_debug_pack_checks_the_directory_instead_of_game_assets(self):
        with tempfile.TemporaryDirectory() as folder:
            app = Path(folder) / "Game.app"
            app.mkdir()
            (app / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "org.example.game"}))
            pack = app / "Game.pck"
            header = struct.pack("<4s5I2Q", b"GDPC", 4, 4, 7, 0, 2, 104, 1024)
            data = (header + b"some asset mentions .kas3/debug.kas3").ljust(1024, b"\0")
            pack.write_bytes(data + b"ordinary file")
            with self.assertRaisesRegex(ValueError, "source debug information"):
                mobile_launch.check_ios_app(app, "org.example.game", debug=True)
            pack.write_bytes(data + b".kas3/debug.kas3\0")
            mobile_launch.check_ios_app(app, "org.example.game", debug=True)

    def test_staging_keeps_custom_icon_and_rendering_settings(self):
        with tempfile.TemporaryDirectory() as temporary:
            stage = Path(temporary)
            cfg = stage / "project.godot"
            cfg.write_text('[application]\nconfig/icon="res://assets/custom.svg"\n[rendering]\n'
                           'textures/vram_compression/import_etc2_astc=false\nrenderer/rendering_method="gl_compatibility"\n')
            game_export.mobile_project_settings(stage)
            self.assertIn('config/icon="res://assets/custom.svg"', cfg.read_text())
            self.assertIn('renderer/rendering_method="gl_compatibility"', cfg.read_text())
            self.assertIn('textures/vram_compression/import_etc2_astc=true', cfg.read_text())
            self.assertEqual(list(stage.glob("kumikae-debug-icon-*.svg")), [])
