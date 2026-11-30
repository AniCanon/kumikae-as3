from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from desktop_debug_launch import debug_project
from game_export import host_extension


class GameDebugLaunchTest(unittest.TestCase):
    def test_older_runtime_uses_a_private_project_and_live_sources(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            game, kit = root / "game", root / "kit"
            (game / "bin").mkdir(parents=True)
            kit.mkdir()
            platform, binary = host_extension()
            (kit / binary).write_bytes(b"new runtime")
            (game / "bin" / binary).write_bytes(b"older kit")
            descriptor = f'[libraries]\n{platform} = "res://bin/' + binary + '"\n'
            (game / "kas3.gdextension").write_text(descriptor)
            (game / "project.godot").write_text("config_version=5\n")
            (game / "Hero.as").write_text("class Hero {}")
            stage = debug_project(game, kit, root / "staged")
            self.assertNotEqual(game, stage)
            self.assertEqual(b"new runtime", (stage / "bin" / binary).read_bytes())
            self.assertEqual(b"older kit", (game / "bin" / binary).read_bytes())
            self.assertEqual(descriptor, (game / "kas3.gdextension").read_text())
            (game / "Hero.as").write_text("class Hero { var changed:int; }")
            self.assertIn("changed", (stage / "Hero.as").read_text())
            (game / "bin" / binary).write_bytes(b"new runtime")
            self.assertEqual(game, debug_project(game, kit, root / "unused"))
