"""Continue an M1 save through the real menu and compare the first paused snapshot to simcli."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def run(*args, timeout=55):
    result = subprocess.run(args, capture_output=True, encoding="utf-8", errors="replace", timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{args[0]} returned {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result.stdout.strip()


def pause_save(simcli, spike, directory):
    output = run(spike, "--hidden", "--pause-save-smoke", "--user-dir", directory,
                 "--scenario", "m1", "--sim-speed", "0", timeout=100)
    files = list((Path(directory) / "saves").glob("*.psv"))
    if len(files) != 1:
        raise AssertionError(f"Expected one new manual slot, got {files}")
    expected = run(simcli, "--scenario", "m1", "--load", str(files[0]), "--days", "0", "--hash-only")
    restored = re.search(r"^restored=([0-9a-f]{16})$", output, re.MULTILINE)
    if not restored or restored.group(1) != expected:
        raise AssertionError(f"Pause menu disagrees with simcli {expected}\n{output}")
    print(f"M1 pause menu saved, advanced a day and reloaded the original world, hash {expected}")


def main(simcli, spike, mode=None):
    with tempfile.TemporaryDirectory(prefix="patriarch-menu-") as directory:
        if mode == "--pause-save":
            return pause_save(simcli, spike, directory)
        saves = Path(directory) / "saves"
        saves.mkdir()
        expected = run(simcli, "--scenario", "m1_demo", "--seed", "7", "--days", "25", "--hash-only",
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
