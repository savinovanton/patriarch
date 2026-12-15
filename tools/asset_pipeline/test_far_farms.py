"""Run with Python and Pillow. No GPU is required for these checks."""
import struct
import unittest

from PIL import Image
from bench_farms import N, TILE, batches, tiles
from close_view import mesh
from husbandry import MODES, build
from husbandry_map import flatten


class Buffers:
    @staticmethod
    def buffer(data, bind):
        return data


class FarFarms(unittest.TestCase):
    def test_isolated_mesh(self):
        for name in MODES:
            scene = build(name, 0)
            full = mesh(scene, False, False)
            isolated = mesh(scene, False, False, isolated=True)
            self.assertEqual(full[0][:-4*48], isolated[0])
            self.assertEqual(full[1][:-6*4], isolated[1])

    def test_alpha_and_layer_boundaries(self):
        atlas = Image.new("RGBA", (len(MODES)*128,128))
        atlas.paste((255,0,0,128), (0,0,128,128))
        layers = list(tiles(atlas))
        self.assertEqual(len(layers), len(MODES))
        self.assertEqual(layers[0], bytes((128,0,0,128))*TILE**2)
        self.assertEqual(layers[1], bytes(TILE**2*4))
        with self.assertRaises(ValueError):
            list(tiles(atlas.convert("RGB")))

    def test_draw_ranges(self):
        for winter in (False,True):
            vb,ib,inst,calls = batches(Buffers(),winter,False)
            quad,indices,far,draws = batches(Buffers(),winter,True)
            self.assertEqual(inst,far)
            self.assertEqual(len(inst),32*N)
            self.assertEqual(len(quad),4*32)
            self.assertEqual(len(indices),6*2)
            self.assertEqual(draws,[(6,N,0,0,0)])
            self.assertEqual(len(calls),len(MODES))
            centres = set()
            for layer,(name,call) in enumerate(zip(MODES,calls)):
                count,n,start,base,first = call
                vertices,ix = flatten(name,winter)
                self.assertEqual(list(struct.unpack_from(f"<{count}H",ib,2*start)),ix)
                self.assertLess(base+max(ix),len(vb)//32)
                self.assertEqual(vb[32*base:32*(base+1)],struct.pack("<8f",*vertices[0]))
                for i in range(first,first+n):
                    x,y,_,_,_,_,_,slot = struct.unpack_from("<8f",inst,32*i)
                    self.assertEqual(slot,layer)
                    centres.add((x,y))
            self.assertEqual(len(centres),N)


if __name__ == "__main__":
    unittest.main()
