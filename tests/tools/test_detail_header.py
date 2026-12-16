"""Validate close mesh geometry, placement clearances and output contracts."""
import math
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "asset_pipeline"))

from detail_header import HEIGHTS, PALETTE, flatten, header, parts_for, source
from timber import cross, dot, sub


class DetailHeader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.meshes = {name: flatten(name) for name in HEIGHTS}

    def test_draw_contract(self):
        for name, (vertices, indices) in self.meshes.items():
            with self.subTest(name=name):
                self.assertLessEqual(len(vertices), 65535)
                self.assertEqual(len(indices) % 3, 0)
                self.assertGreaterEqual(min(indices), 0)
                self.assertLess(max(indices), len(vertices))
                for v in vertices:
                    self.assertEqual(len(v), 8)
                    self.assertTrue(all(math.isfinite(x) for x in v))
                    self.assertAlmostEqual(dot(v[3:6], v[3:6]), 1.)
                    self.assertIn(v[6], range(15))
                    self.assertTrue(0 < v[7] <= 1)
                for i in range(0, len(indices), 3):
                    a, b, c = [vertices[j] for j in indices[i:i+3]]
                    self.assertGreater(dot(cross(sub(b[:3], a[:3]), sub(c[:3], a[:3])), a[3:6]),
                                       1e-12, (name, i // 3))

    def test_heights_footings_and_proportions(self):
        runtime = (ROOT / "src/engine/include/pat/engine/settlements.hpp").read_text(encoding="utf-8")
        heights = dict((name, float(value)) for value, name in
                       re.findall(r"([0-9.]+)f,\s*// (\w+)", runtime))
        for name, (vertices, _) in self.meshes.items():
            with self.subTest(name=name):
                self.assertEqual(HEIGHTS[name], heights[name])
                self.assertAlmostEqual(max(v[2] for v in vertices), heights[name])
                self.assertGreaterEqual(min(v[2] for v in vertices), -.1 * heights[name] - 1e-6)
                self.assertLess(min(v[2] for v in vertices), 0)
                self.assertLessEqual(max(math.hypot(*v[:2]) for v in vertices), 2.)

    def test_house_plot_and_undercroft(self):
        for name in ("Izba", "RaisedIzba"):
            vertices, _ = self.meshes[name]
            self.assertLessEqual(max(abs(v[0]) for v in vertices), .60)
            self.assertLessEqual(max(abs(v[1]) for v in vertices), .55)
        raised, _ = self.meshes["RaisedIzba"]
        footings = [v for v in raised if v[6] == 1
                    and (abs(v[2] - .23) < 1e-8 or abs(v[2] + .1) < 1e-8)]
        self.assertAlmostEqual(min(v[2] for v in footings), -.1)
        self.assertAlmostEqual(max(v[2] for v in footings), .23)
        self.assertAlmostEqual(max(abs(v[0]) for v in footings), .49)
        self.assertAlmostEqual(max(abs(v[1]) for v in footings), .35)

    def test_capital_clearance(self):
        radius = lambda name: max(math.hypot(*v[:2]) for v in self.meshes[name][0])
        self.assertGreaterEqual(1.87 - radius("Cathedral") - radius("BellTower"), .1799)
        self.assertLessEqual(radius("Church"), .800001)
        self.assertLessEqual(radius("TownCathedral"), 1.040001)

    def test_chimney_remains_under_smoke(self):
        for name, roof in (("Izba", .91), ("RaisedIzba", .97)):
            vertices, _ = self.meshes[name]
            outlet = [v for v in vertices if v[6] == 13 and v[2] > .9999]
            self.assertTrue(outlet)
            for axis, centre in ((0, .21), (1, 0.)):
                self.assertAlmostEqual((min(v[axis] for v in outlet) + max(v[axis] for v in outlet)) / 2,
                                       centre)
            self.assertTrue(all(v[2] < roof for v in vertices if v[6] in (0, 1)))

    def test_materials_and_crowns(self):
        self.assertEqual(PALETTE["Pitch"], 13)
        self.assertEqual(PALETTE["Mica"], 13)
        self.assertEqual(PALETTE["Trim"], 14)
        frame = source("Cathedral")
        corner, centre = [], []
        for _, faces in parts_for("Cathedral", frame):
            corner.extend(f for f in faces if f[0] == "CornerGold")
            centre.extend(f for f in faces if f[0] == "Brass")
        self.assertTrue(corner)
        self.assertTrue(centre)
        vertices, _ = self.meshes["Cathedral"]
        gold = [v for v in vertices if v[6] == 6 and v[5] > .05]
        central_shade = [v[7] for v in gold if math.hypot(*v[:2]) < .4 and v[2] > 3.]
        corner_shade = [v[7] for v in gold if math.hypot(*v[:2]) > .45]
        self.assertGreater(max(central_shade), max(corner_shade))

    def test_cli_and_deterministic_header(self):
        expected = header()
        for name in HEIGHTS:
            for declaration in (f"ModelVertex kDetail{name}Vertices[]",
                                f"std::uint16_t kDetail{name}Indices[]"):
                self.assertIn(declaration, expected)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "generated" / "detail.hpp"
            subprocess.run([sys.executable, "-B", str(ROOT / "tools/asset_pipeline/detail_header.py"),
                            "--output", str(path)], cwd=ROOT, check=True)
            self.assertEqual(path.read_text(encoding="utf-8"), expected)


if __name__ == "__main__":
    unittest.main()
