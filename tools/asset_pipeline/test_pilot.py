"""Run with plain Python 3.10+ from the repository root."""
import math
import unittest
from pathlib import Path
import tempfile

from timber import sub, dot, cross
from models import build, TYPES
from export_map import emit, flatten, HEIGHTS, VESSEL, BUILDING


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

    def test_tables(self):
        atlas = 0
        for name in TYPES:
            tris = []
            for level in (0,1):
                with self.subTest(name=name,level=level):
                    verts,idx = flatten(name,level)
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

    def test_repeatable(self):
        with tempfile.TemporaryDirectory() as tmp:
            a,b = Path(tmp)/"a",Path(tmp)/"b"
            emit(a)
            emit(b)
            for path in a.iterdir():
                self.assertEqual(path.read_bytes(),(b/path.name).read_bytes())


if __name__=="__main__":
    unittest.main()
