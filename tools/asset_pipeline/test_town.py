"""Run with plain Python 3.10+."""
import unittest
from town import build, MODES
from pilot_palette import PALETTE
from timber import cross, dot, sub


def count(frame):
    return sum(len(ids)-2 for group, (_, faces) in frame.parts.items()
               if group != "Shore" for _, ids, _, _ in faces)


class Town(unittest.TestCase):
    def test_church_dome_variants(self):
        default = build("church", 0)
        self.assertEqual(default.parts, build("church", 0, domes=5).parts)
        full_count = count(default)
        for domes in (1, 3):
            frame = build("church", 0, domes=domes)
            self.assertEqual(set(frame.parts), set(default.parts))
            self.assertLess(count(frame), full_count)
            # Each selected drum has one horizontal cap at its top.
            points, faces = frame.parts["Domes"]
            caps = [ids for mat, ids, _, normal in faces
                    if mat == "Lime" and normal[2] > .99]
            self.assertEqual(len(caps), domes)
        for invalid in (0, 2, 4, 6):
            with self.assertRaises(ValueError):
                build("church", 0, domes=invalid)
        with self.assertRaises(ValueError):
            build("belfry", 0, domes=1)

    def test_map(self):
        from town_map import flatten, header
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
            self.assertLess(count(compact), {"monastery": 6400, "court": 4200}.get(name, 3000))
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
