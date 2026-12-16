"""Run with plain Python 3.10+ without an active graphics device."""
import unittest

from estate_wharf import estate, wharf
from farmstead import place
from timber import Frame, dot, cross, sub


class Scenes(unittest.TestCase):
    def test_geometry(self):
        for frame in (estate(), wharf(), wharf(True)):
            for name, (points, faces) in frame.parts.items():
                self.assertTrue(faces, name)
                for _, ids, uv, normal in faces:
                    self.assertEqual(len(ids), len(uv))
                    self.assertAlmostEqual(dot(normal, normal), 1)
                    for i in range(2, len(ids)):
                        a, b, c = [points[ids[j]] for j in (0, i-1, i)]
                        self.assertGreater(dot(cross(sub(b, a), sub(c, a)), normal), 1e-10, name)

    def test_ice(self):
        summer, winter = wharf(), wharf(True)
        removed = set(summer.parts)-set(winter.parts)
        self.assertIn("Mooring", removed)
        self.assertIn("Gangway", removed)
        self.assertTrue(any(name.startswith("Vessel /") for name in removed))
        self.assertFalse(any(name.startswith("Vessel /") for name in winter.parts))
        for name in winter.parts:
            self.assertEqual(winter.parts[name][0], summer.parts[name][0])

    def test_repeatable(self):
        self.assertEqual(estate().parts, estate().parts)
        self.assertEqual(wharf().parts, wharf().parts)

    def test_elevation(self):
        source, target = Frame(), Frame()
        source.box(0, 0, 0, 1, 1, 1)
        place(target, source, "Module", (1, 2), 1, height=1.13)
        points, _ = target.parts["Module / Structure"]
        self.assertAlmostEqual(min(p[2] for p in points), 1.13)
        self.assertAlmostEqual(max(p[2] for p in points), 2.13)


if __name__ == "__main__":
    unittest.main()
