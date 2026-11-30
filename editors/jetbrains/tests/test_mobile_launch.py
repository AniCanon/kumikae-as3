"""A Rider Debug session stages matching exporter/runtime and connects the app without project edits."""
import json
import os
from pathlib import Path
import subprocess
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

    def test_debug_upgrades_old_game_only_in_selected_stage(self):
        with tempfile.TemporaryDirectory() as folder, patch.dict(os.environ, {"KAS3_MOBILE_DEBUG_PORT": "34567"}):
            root = Path(folder)
            kit = root / "kit"
            project = root / "project"
            project.mkdir()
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
