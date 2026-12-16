"""Run with plain Python 3.10+."""
import unittest
from itertools import product
from husbandry import build, MODES
from pilot_palette import PALETTE
from timber import cross, dot, sub


def count(frame):
    return sum(len(ids)-2 for _, faces in frame.parts.values() for _, ids, _, _ in faces)


class Husbandry(unittest.TestCase):
    def test_map(self):
        from husbandry_map import flatten, header
        for winter in (False, True):
            self.assertEqual(header(winter), header(winter))
        for name, winter in product(MODES, (False, True)):
            vertices, indices = flatten(name, winter)
            self.assertLessEqual(len(vertices), 65535)
            self.assertEqual(len(indices) % 3, 0)
            self.assertGreaterEqual(min(indices), 0)
            self.assertLess(max(indices), len(vertices))
            for vertex in vertices:
                self.assertEqual(len(vertex), 8)
                self.assertAlmostEqual(dot(vertex[3:6], vertex[3:6]), 1)
                self.assertIn(vertex[6], range(13))
                self.assertTrue(0 <= vertex[7] <= 1)


    def test_exported_geometry(self):
        from husbandry_map import flatten
        for name, winter in product(MODES, (False, True)):
            vertices, indices = flatten(name, winter)
            for i in range(0, len(indices), 3):
                a, b, c = [vertices[j][:3] for j in indices[i:i+3]]
                area = cross(sub(b, a), sub(c, a))
                self.assertGreater(dot(area, area), 1e-16, (name, i))

    def test_faces(self):
        for name, winter in product(MODES, (False, True)):
            for lod in (-1, 0):
                for group, (points, faces) in build(name, lod, winter).parts.items():
                    self.assertTrue(faces, group)
                    keys = [tuple(sorted(ids)) for _, ids, _, _ in faces]
                    self.assertEqual(len(keys), len(set(keys)), group)
                    for mat, ids, uv, normal in faces:
                        self.assertIn(mat, PALETTE)
                        self.assertEqual(len(ids), len(uv))
                        self.assertAlmostEqual(dot(normal, normal), 1)
                        for i in range(2, len(ids)):
                            a, b, c = [points[ids[j]] for j in (0, i-1, i)]
                            self.assertGreater(dot(cross(sub(b, a), sub(c, a)), normal), 1e-10, group)

    def test_budget(self):
        for name, winter in product(MODES, (False, True)):
            fine, compact = build(name, -1, winter), build(name, 0, winter)
            self.assertEqual(set(fine.parts), set(compact.parts))
            self.assertLess(count(compact), 1500)
            self.assertLess(count(compact), count(fine))

    def test_seasons(self):
        for lod in (-1, 0):
            for name in MODES:
                summer = build(name, lod)
                snow = build(name, lod, True)
                mats = {mat for _, faces in snow.parts.values() for mat, *_ in faces}
                self.assertFalse(mats & {"Rye", "Shoots", "Leaf", "DeepLeaf", "Sunleaf", "Apple", "Hide"})
                self.assertFalse(any(k.startswith("Cow") for k in snow.parts))
                if name in ("kiln", "byre", "floor"):
                    self.assertIn("Snow", mats)
                if name == "orchard":
                    for i in range(12):
                        group = f"Tree {i}"
                        self.assertEqual(summer.parts[group][0][:8], snow.parts[group][0][:8])


if __name__ == "__main__":
    unittest.main()
