"""Run with plain Python 3.10+ without creating image files."""
import math
import struct
import unittest
import zlib

from close_house import House
from close_view import capture, mesh, png, projection
from models import build
from pilot_palette import angles
from timber import cross, dot, sub


class CloseView(unittest.TestCase):
    def test_house_geometry(self):
        frame = House()
        self.assertEqual(frame.parts, House().parts)
        count = 0
        for points, faces in frame.parts.values():
            for material, ids, uv, normal in faces:
                self.assertEqual(len(ids), len(uv))
                self.assertEqual(len(set(ids)), len(ids))
                self.assertTrue(all(math.isfinite(x) for pair in uv for x in pair))
                self.assertAlmostEqual(dot(normal, normal), 1)
                area = sum(p[0]*q[1]-p[1]*q[0] for p, q in zip(uv, uv[1:]+uv[:1]))
                self.assertGreater(abs(area), 1e-10, material)
                for i in range(2, len(ids)):
                    a, b, c = [points[ids[j]] for j in (0, i-1, i)]
                    self.assertGreater(dot(cross(sub(b, a), sub(c, a)), normal), 1e-10)
                    count += 1
        self.assertLessEqual(count, 2300)
        roof = [normal[2] for mat, _, _, normal in frame.parts["Roof"][1]
                if mat in ("Shake", "SlateWood")]
        self.assertGreater(len(roof), 0)
        self.assertGreater(min(roof), .44)
        self.assertIn("Firewood", frame.parts)
        self.assertIn("Porch", frame.parts)

    def test_layout_and_snow(self):
        for frame in (House(), build("izba")):
            verts, indices = mesh(frame, False, False)
            snow, winter_indices = mesh(frame, True, False)
            self.assertEqual(indices, winter_indices)
            self.assertEqual(len(verts) % 48, 0)
            self.assertEqual(len(indices) % 12, 0)
            self.assertLess(max(v for v, in struct.iter_unpack("<I", indices)), len(verts)//48)
            self.assertNotEqual(verts, snow)
            for i in range(0, len(verts), 48):
                self.assertEqual(verts[i:i+32], snow[i:i+32])

    def test_camera(self):
        def points(frame):
            return [p for vertices, _ in frame.parts.values() for p in vertices]

        for yaw, pitch in angles("izba").values():
            rows, _ = projection(points(build("izba")), yaw, pitch, 1.21)
            for point in points(House()):
                x, y, z = (dot(row[:3], point)+row[3] for row in rows)
                self.assertLess(max(abs(x), abs(y)), 1)
                self.assertTrue(0 < z < 1)

    def test_invalid_profiles(self):
        for args in (("izba", "house", "map", 0), ("barge", "master", "snow", 128),
                     ("church", "house", "front", 128)):
            with self.assertRaises(ValueError):
                capture(*args)

    def test_png(self):
        pixels = bytes(range(16))
        data = png(2, pixels)
        self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(zlib.decompress(data[41:-16]), b"\0"+pixels[:8]+b"\0"+pixels[8:])


if __name__ == "__main__":
    unittest.main()
