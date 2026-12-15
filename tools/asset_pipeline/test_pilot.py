"""Run with plain Python 3.10+ from the repository root."""
import json
import math
import unittest

from timber import sub, dot, cross
from models import build, TYPES
from export_map import tables, flatten, HEIGHTS, VESSEL, BUILDING


class Pilot(unittest.TestCase):
    def test_source_geometry_and_grain(self):
        for name in TYPES:
            with self.subTest(name=name):
                frame = build(name)
                for verts,faces in frame.parts.values():
                    for mat,ids,uv,n in faces:
                        self.assertEqual(len(set(ids)),len(ids))
                        self.assertEqual(len(uv),len(ids))
                        self.assertAlmostEqual(dot(n,n),1.)
                        self.assertTrue(all(math.isfinite(x) for pair in uv for x in pair))
                        self.assertTrue(all(math.isfinite(x) for i in ids for x in verts[i]))
                        area = sum(p[0]*q[1]-p[1]*q[0] for p,q in zip(uv,uv[1:]+uv[:1]))
                        self.assertGreater(abs(area),1e-10,(mat,ids))

    def check_tables(self, compact):
        atlas = 0
        for name in TYPES:
            tris = []
            for level in (0,1):
                with self.subTest(name=name,level=level):
                    verts,idx = flatten(name, level, compact=compact)
                    self.assertLess(len(verts),65536)
                    self.assertEqual(len(idx)%3,0)
                    self.assertEqual(set(idx),set(range(len(verts))))
                    tris.append(len(idx)//3)
                    if name in HEIGHTS:
                        self.assertAlmostEqual(max(v[2] for v in verts),HEIGHTS[name])
                        atlas += tris[-1]
                    else:
                        self.assertAlmostEqual(max(v[0] for v in verts),.93)
                        self.assertGreaterEqual(min(v[2] for v in verts),0)
                    for v in verts:
                        self.assertTrue(all(map(math.isfinite,v)))
                        self.assertAlmostEqual(dot(v[3:6],v[3:6]),1.)
                        self.assertIn(v[6],(VESSEL if name=="barge" else BUILDING).values())
                        self.assertTrue(0 < v[7] <= 1)
                    for i in range(0,len(idx),3):
                        a,b,c = (verts[j] for j in idx[i:i+3])
                        normal = cross(sub(b[:3],a[:3]),sub(c[:3],a[:3]))
                        self.assertGreater(dot(normal,a[3:6]),1e-10)
            self.assertLess(tris[1],tris[0])
        # Pilot allocation only, not the combined city atlas budget.
        self.assertLessEqual(atlas,1536)

    def test_tables(self):
        self.check_tables(False)

    def test_compact_geometry(self):
        self.check_tables(True)

    def test_compact_limits(self):
        # tests/settlements_test.cpp, per-kind limits in the T13 atlas.
        limits = {"izba": (36, 16), "church": (170, 40), "mill": (56, 20), "tower": (24, 14)}
        data = tables(compact=True)
        self.assertEqual(data, tables(compact=True))
        report = json.loads(data["meshes.json"])
        for name in TYPES:
            for lod in (0, 1):
                with self.subTest(name=name, lod=lod):
                    verts, idx = flatten(name, lod, compact=True)
                    entry = report[name][f"lod{lod}"]
                    self.assertEqual(entry["triangles"], len(idx)//3)
                    self.assertEqual(entry["bytes"], 32*len(verts) + 2*len(idx))
                    if name in limits:
                        self.assertLessEqual(len(idx)//3, limits[name][lod])
                        self.assertGreaterEqual(min(v[2] for v in verts), -.61)
                        for axis in (0, 1):
                            self.assertLess(min(v[axis] for v in verts), 0)
                            self.assertGreater(max(v[axis] for v in verts), 0)
                    else:
                        self.assertEqual((verts, idx), flatten(name, lod))

    def check_dense_scene(self, compact, budgets):
        # A fixed stress mix, not a prediction of visibility or frame time.
        counts = {"izba":8000, "manor":400, "church":300, "mill":800, "tower":500}
        near = far = mixed = 0
        for name, count in counts.items():
            n, f = [len(flatten(name, lod, compact=compact)[1]) // 3 for lod in (0, 1)]
            near += n * count
            far += f * count
            mixed += n * (count // 10) + f * (count - count // 10)
        for total, budget in zip((near, far, mixed), budgets):
            self.assertLessEqual(total, budget)

    def test_dense_scene(self):
        self.check_dense_scene(False, (1_195_000, 250_000, 350_000))
        self.check_dense_scene(True, (500_000, 180_000, 210_000))

    def test_repeatable(self):
        data = tables()
        self.assertEqual(set(data), {"pilot.hpp","meshes.json"})
        self.assertEqual(data, tables())


if __name__=="__main__":
    unittest.main()
