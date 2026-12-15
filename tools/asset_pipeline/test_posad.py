"""Geometry checks for both levels of the trading quarter."""
import unittest
from posad import build, MODES
from pilot_palette import PALETTE
from timber import cross, dot, sub


def count(frame):
    return sum(len(ids)-2 for _, faces in frame.parts.values() for _, ids, _, _ in faces)


class Posad(unittest.TestCase):
    def test_faces(self):
        for name in MODES:
            for lod in (-1, 0):
                for group, (points, faces) in build(name, lod).parts.items():
                    self.assertTrue(faces, group)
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
            self.assertLess(count(compact), 2100)
            self.assertLess(count(compact), .2*count(fine))

    def test_determinism(self):
        for name in MODES:
            for lod in (-1, 0):
                self.assertEqual(build(name, lod).parts, build(name, lod).parts)


if __name__ == "__main__":
    unittest.main()
