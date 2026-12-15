"""Prevent the two checked-in settlement LODs from drifting from their source."""
from pathlib import Path
import subprocess
import sys
import unittest


class SettlementHeader(unittest.TestCase):
    def test_source_matches_engine(self):
        root = Path(__file__).resolve().parents[2]
        script = root / "tools" / "asset_pipeline" / "settlement_header.py"
        subprocess.run([sys.executable, "-B", str(script), "--check"], cwd=root, check=True)


if __name__ == "__main__":
    unittest.main()
