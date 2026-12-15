"""Run with plain Python 3.10+."""
import unittest
from industry import build, MODES
from pilot_palette import PALETTE
from timber import cross, dot, sub


def count(frame):
    return sum(len(ids)-2 for group, (_, faces) in frame.parts.items()
               if group != "Shore" for _, ids, _, _ in faces)


class Industry(unittest.TestCase):
    def test_map(self):
        from industry_map import flatten, header
        self.assertEqual(header(), header())
        for name in MODES:
            vertices, indices = flatten(name)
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
        from industry_map import flatten
        for name in MODES:
            vertices, indices = flatten(name)
            for i in range(0, len(indices), 3):
                a, b, c = [vertices[j][:3] for j in indices[i:i+3]]
                area = cross(sub(b, a), sub(c, a))
                self.assertGreater(dot(area, area), 1e-16, (name, i))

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
            self.assertLess(count(compact), {"yard": 2700, "sawmill": 1900}.get(name, 1500))
            self.assertLess(count(compact), count(fine))

    def test_shore_excluded(self):
        from industry_map import flatten
        for name in ("yard", "sawmill"):
            vertices, indices = flatten(name)
            self.assertLess(max(abs(v[0]) for v in vertices), 3)
            self.assertLess(max(abs(v[1]) for v in vertices), 3)
            self.assertLessEqual(len(indices)//3, count(build(name, 0)))

    def test_seasons(self):
        for name in MODES:
            for lod in (-1, 0):
                summer, snow = build(name, lod), build(name, lod, True)
                self.assertEqual(count(summer), count(snow))
                for group in summer.parts:
                    self.assertEqual(summer.parts[group][0], snow.parts[group][0])


if __name__ == "__main__":
    unittest.main()
