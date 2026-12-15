"""Continue an M1 save through the real menu and compare the first paused snapshot to simcli."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def run(*args):
    result = subprocess.run(args, capture_output=True, encoding="utf-8", errors="replace", timeout=55)
    if result.returncode:
        raise RuntimeError(f"{args[0]} returned {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result.stdout.strip()


def main(simcli, spike):
    with tempfile.TemporaryDirectory(prefix="patriarch-menu-") as directory:
        saves = Path(directory) / "saves"
        saves.mkdir()
        expected = run(simcli, "--scenario", "m1", "--seed", "7", "--days", "25", "--hash-only",
                       "--save", str(saves / "continue.psv"))
        (saves / "broken.psv").write_bytes(b"broken")
        output = run(spike, "--hidden", "--menu", "--menu-restore-smoke", "--user-dir", directory,
                     "--scenario", "m1", "--sim-speed", "0")
        restored = re.search(r"^restored=([0-9a-f]{16})$", output, re.MULTILINE)
        if not restored or restored.group(1) != expected:
            raise AssertionError(f"Expected paused world {expected}\n{output}")
        print(f"M1 menu restored day 25, hash {expected}")


if __name__ == "__main__":
    main(*sys.argv[1:])
