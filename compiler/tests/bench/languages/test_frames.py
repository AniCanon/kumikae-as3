import contextlib
import io
import subprocess
import unittest
from unittest.mock import patch

import run


class FrameComparison(unittest.TestCase):
    def test_native_column_requires_loaded_library(self):
        result = subprocess.CompletedProcess([], 0, stdout='{"checksum":42}', stderr="")
        with patch.object(run.subprocess, "run", return_value=result), self.assertRaisesRegex(SystemExit, "program library"):
            run.frame_once("program", "empty", "as", library="native")

    def test_native_checksums_must_agree_across_builds(self):
        def row(program, *_):
            return {"checksum": 42 if program == "before" else 43, "median_us": 5}
        builds = [("original", "before", "native-before"), ("candidate", "after", "native-after")]
        with patch.object(run, "frame_once", side_effect=row), contextlib.redirect_stdout(io.StringIO()):
            self.assertFalse(run.frames(builds, 1, (["empty"], ["native"], [])))


if __name__ == "__main__":
    unittest.main()
