"""Expected process status for the interpreter and generated native program oracles."""
from pathlib import Path


def expected_status(base):
    override = Path(base + ".status")
    if override.is_file():
        return int(override.read_text().strip())
    errors = Path(base + ".err")
    return int(errors.is_file() and any(": warning: " not in line for line in errors.read_text().splitlines()))
