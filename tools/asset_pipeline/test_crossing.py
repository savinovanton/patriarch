"""Run with plain Python 3.10+."""
import unittest
from crossing import build, MODES
from pilot_palette import PALETTE
from timber import cross, dot, sub


def count(frame):
    return sum(len(ids)-2 for group, (_, faces) in frame.parts.items()
               if group != "Shore" for _, ids, _, _ in faces)


class Crossing(unittest.TestCase):
    def test_faces(self):
        for name in MODES:
            for lod in (-1, 0):
                for group, (points, faces) in build(name, lod).parts.items():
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
        for name in MODES:
            fine, compact = build(name), build(name, 0)
            self.assertEqual(set(fine.parts), set(compact.parts))
            self.assertLess(count(compact), 2200)
            self.assertLess(count(compact), count(fine))

    def test_seasons(self):
        for name in MODES:
            for lod in (-1, 0):
                summer, snow = build(name, lod), build(name, lod, True)
                self.assertEqual(count(summer), count(snow))
                for group in summer.parts:
                    self.assertEqual(summer.parts[group][0], snow.parts[group][0])


if __name__ == "__main__":
    unittest.main()
