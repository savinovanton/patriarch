"""D3D11 timestamp benchmark for the six map meshes vs a fixed-angle far LOD."""
import argparse
import ctypes as C
import math
from pathlib import Path
import statistics
import struct
import time

from PIL import Image
from close_view import Device, Element, F, I, P, U, check, invoke, projection, ref
from husbandry import MODES, build
from husbandry_map import flatten

SHADER = Path(__file__).with_name("bench_farms.hlsl").read_bytes()
W, H = 1920, 1080
COLS, ROWS = 125, 80
N = COLS * ROWS
TILE = 16


def tiles(atlas):
    if atlas.mode != "RGBA" or atlas.width != atlas.height*len(MODES):
        raise ValueError("Expected a single row of RGBA tiles")
    side = atlas.height
    for i in range(len(MODES)):
        img = atlas.crop((i*side, 0, (i+1)*side, side))
        # Each layer has its own clamped sampler footprint.
        yield img.resize((TILE,TILE), Image.Resampling.LANCZOS).convert("RGBa").tobytes()


def texture_array(d, atlas):
    data = [C.create_string_buffer(layer) for layer in tiles(atlas)]
    desc = (U*11)(TILE, TILE, 1, len(data), 28, 1, 0, 1, 8, 0, 0)
    init = ((P*2)*len(data))(*[(C.addressof(b), TILE*4) for b in data])
    resource = d.create(5, [P, P], desc, init)
    return d.create(7, [P, P], resource, None)


def batches(d, winter, cards):
    # All layouts use identical instance centres and the same summer framing.
    verts, indices, instances, calls = bytearray(), bytearray(), bytearray(), []
    if cards:
        for x,y in ((-1,-1), (1,-1), (1,1), (-1,1)):
            verts.extend(struct.pack("<8f", x,y,0, 0,0,1, (x+1)/2,(1-y)/2))
        indices.extend(struct.pack("<6H",0,1,2,0,2,3))
        calls.append((6,N,0,0,0))
    for k,name in enumerate(MODES):
        src = build(name)
        pts = [p for points,_ in src.parts.values() for p in points]
        rows, span = projection(pts,-24,53,1.21)
        ids = range(k,N,len(MODES))
        if not cards:
            v,ix = flatten(name,winter)
            calls.append((len(ix),len(ids),len(indices)//2,len(verts)//32,len(instances)//32))
            verts.extend(b"".join(struct.pack("<8f",*p) for p in v))
            indices.extend(struct.pack(f"<{len(ix)}H",*ix))
        for i in ids:
            x,y = (i%COLS+.5)*2/COLS-1, 1-(i//COLS+.5)*2/ROWS
            instances.extend(struct.pack("<8f",x,y,13/W,13/H,rows[0][3],rows[1][3],2/(span*.18),k))
    if len(instances) != N*32 or sum(c[1] for c in calls) != N:
        raise ValueError("Instance count mismatch")
    return (d.buffer(bytes(verts),1), d.buffer(bytes(indices),2),
            d.buffer(bytes(instances),1), calls)


def target(d, bind, fmt):
    desc = (U*11)(W,H,1,1,fmt,1,0,0 if bind else 3,bind,0 if bind else 0x20000,0)
    return d.create(5, [P, P], desc, None)


def setup(d, atlas, winter):
    cmd = d.command
    elements = (Element*5)(
        Element(b"POSITION",0,6,0,0,0,0), Element(b"NORMAL",0,6,0,12,0,0),
        Element(b"TEXCOORD",0,16,0,24,0,0), Element(b"TEXCOORD",1,2,1,0,1,1),
        Element(b"TEXCOORD",2,2,1,16,1,1))
    tex = texture_array(d,atlas)
    cmd(8,[U,U,P],0,1,ref(tex))
    sampler = d.create(23,[P],(U*13)(0x15,3,3,3,0,1,1,0,0,0,0,0,0))
    cmd(10,[U,U,P],0,1,ref(sampler))
    # Premultiplied alpha, ONE / INV_SRC_ALPHA. Mesh pixels have alpha 1.
    blend = d.create(20,[P],(U*66)(0,0,1,2,6,1,2,6,1,15))
    cmd(35,[P,P,U],blend,None,0xffffffff)
    cmd(43,[P],d.create(22,[P],(U*10)(3,1,0,0,0,0,1,0,0,0)))
    cmd(44,[U,P],1,(F*6)(0,0,W,H,0,1))
    cmd(24,[U],4)
    color = target(d,32,28)
    rt = d.create(9,[P,P],color,None)
    ds = d.create(10,[P,P],target(d,64,45),None)
    cmd(33,[U,P,P],1,ref(rt),ds)
    bg = (F*4)(.79,.81,.82,1) if winter else (F*4)(.36,.41,.235,1)
    profiles = []
    for cards in (False,True):
        vs = d.shader(b"card" if cards else b"model",True,source=SHADER,layout_elements=elements)
        ps = d.shader(b"sampleTile" if cards else b"shade",source=SHADER)
        profiles.append((vs,ps,*batches(d,winter,cards)))

    def bind(index):
        vs,ps,vb,ib,instances,calls = profiles[index]
        cmd(11,[P,P,U],vs,None,0)
        cmd(9,[P,P,U],ps,None,0)
        cmd(18,[U,U,P,P,P],0,2,(P*2)(vb,instances),(U*2)(32,32),(U*2)())
        cmd(19,[P,U,U],ib,57,0)
        return calls

    def clear():
        cmd(50,[P,P],rt,bg)
        cmd(53,[P,U,F,U],ds,1,1,0)

    return color, bind, clear


def read(d, color):
    staging = target(d,0,28)
    d.command(47,[P,P],staging,color)
    mapped = (P*2)()
    check(invoke(d.ctx,14,I,[P,U,U,U,P],staging,0,1,0,mapped))
    try:
        pitch = mapped[1] & 0xffffffff
        raw = b"".join(C.string_at(mapped[0]+y*pitch,W*4) for y in range(H))
        return Image.frombytes("RGBA",(W,H),raw).convert("RGB")
    finally:
        d.command(15,[P,U],staging,0)


def result(d, query, size):
    out = C.create_string_buffer(size)
    deadline = time.monotonic()+10
    while True:
        hr = invoke(d.ctx,29,I,[P,P,U,U],query,out,size,0)
        check(hr)
        if hr == 0:
            return out.raw
        if time.monotonic() > deadline:
            raise TimeoutError("GPU timestamp timeout")
        time.sleep(.001)


def bench(d, atlas, winter, rounds, batch=20):
    color, bind, clear = setup(d,atlas,winter)
    def query(kind):
        return d.create(24,[P],(U*2)(kind,0))

    disjoint = query(3)
    stamps = [(query(2),query(2)) for _ in range(batch)]
    samples = [[],[]]
    images = []
    for run in range(rounds+1):
        for profile in (run%2,1-run%2):
            calls = bind(profile)
            d.command(27,[P],disjoint)
            for start,stop in stamps:
                clear()
                d.command(28,[P],start)
                for call in calls:
                    d.command(20,[U,U,U,I,U],*call)
                d.command(28,[P],stop)
            d.command(28,[P],disjoint)
            hz,invalid = struct.unpack_from("<QI",result(d,disjoint,16))
            if invalid or not hz:
                raise RuntimeError("Disjoint GPU timestamps, rerun")
            for pair in stamps:
                a,b = [struct.unpack("<Q",result(d,q,8))[0] for q in pair]
                if b <= a:
                    raise RuntimeError("Invalid GPU duration")
                if run:
                    samples[profile].append(1000*(b-a)/hz)
            if not run:
                print("draws",len(calls),"triangles",sum(n*m//3 for n,m,*_ in calls))
                image = read(d,color)
                if image.getextrema()[0][0] == image.getextrema()[0][1]:
                    raise RuntimeError("Empty draw")
                images.append(image)
    for name,times in zip(("meshes","cards"),samples):
        times.sort()
        print(name,len(times),"GPU ms p50 %.4f p99 %.4f" %
              (statistics.median(times),times[math.ceil(.99*len(times))-1]))
    return images


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    parser.add_argument("--rounds",type=int,default=15)
    parser.add_argument("--winter",action="store_true")
    parser.add_argument("--capture",type=Path)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("Use positive rounds")
    season = "winter" if args.winter else "summer"
    device = Device()
    try:
        with Image.open(args.directory / f"{season}.png") as atlas:
            images = bench(device,atlas,args.winter,args.rounds)
        if args.capture:
            args.capture.mkdir(parents=True,exist_ok=False)
            for name,img in zip(("meshes","cards"),images):
                img.save(args.capture / f"{name}.png")
    finally:
        device.close()
