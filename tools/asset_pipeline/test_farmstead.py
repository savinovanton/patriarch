"""Run in plain Python, no D3D11 or Blender needed."""
import math
import unittest

from farmstead import granary, place, yard
from timber import Frame, dot, sub, cross


class Farmstead(unittest.TestCase):
    def test_repeatable(self):
        self.assertEqual(yard().parts, yard().parts)

    def test_geometry(self):
        for name, (points, faces) in yard().parts.items():
            self.assertTrue(faces, name)
            for _, ids, uv, n in faces:
                self.assertEqual(len(ids), len(uv))
                self.assertEqual(len(set(ids)), len(ids))
                self.assertAlmostEqual(dot(n, n), 1)
                self.assertTrue(all(math.isfinite(x) for pair in uv for x in pair))
                for i in range(2, len(ids)):
                    a, b, c = [points[ids[j]] for j in (0, i-1, i)]
                    self.assertGreater(dot(cross(sub(b, a), sub(c, a)), n), 1e-10, name)

    def test_placement(self):
        source, target = granary(), Frame()
        place(target, source, "A", (1, 2), 1)
        for group, (points, faces) in source.parts.items():
            placed, polys = target.parts["A / "+group]
            self.assertEqual(placed, [(1-y, 2+x, z) for x, y, z in points])
            self.assertEqual([f[:3] for f in faces], [f[:3] for f in polys])
        with self.assertRaises(ValueError):
            place(target, source, "A", (0, 0))

    def test_lane(self):
        frame = yard()
        for name, (points, _) in frame.parts.items():
            if name in ("Enclosure", "Edge grass") or name.startswith("Gate /"):
                continue
            self.assertFalse(any(abs(x-2.6) < 1 and -7 < y < -3.4 for x, y, _ in points), name)


if __name__ == "__main__":
    unittest.main()
