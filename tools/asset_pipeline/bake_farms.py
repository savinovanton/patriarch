"""Generate the fixed-camera review atlas from original detail meshes, Windows x64."""
import argparse
from pathlib import Path

from PIL import Image
from close_view import Device, render
from husbandry import MODES, build
from farmstead import place
from timber import Frame


def bake(winter=False, tile=128):
    atlas = Image.new("RGBA", (tile*len(MODES), tile))
    for i, name in enumerate(MODES):
        summer = build(name)
        points = [p for vertices, _ in summer.parts.values() for p in vertices]
        frame = build(name, winter=True) if winter else summer
        size = tile*4
        device = Device()
        try:
            rgba = render(device, frame, points, size, -24, 53, winter,
                          farmstead=MODES[name], isolated=True)
        finally:
            device.close()
        img = Image.frombytes("RGBA", (size, size), rgba)
        x0, y0, x1, y1 = img.getchannel("A").getbbox()
        if min(x0, y0, size-x1, size-y1) < 2:
            raise ValueError(f"{name} clipped")
        atlas.paste(img.resize((tile, tile), Image.Resampling.LANCZOS), (i*tile, 0))
    return atlas


def overview(winter=False, size=2048):
    # Additional trees frame the six subjects. This is separate from the benchmark.
    scene = Frame()
    for name,x,y,turn in (("byre",-21,10,0),("floor",-3,10,0),("kiln",14,11,0),
                          ("orchard",-23,-12,2),("field",0,-11,2),("hay",25,-9,2)):
        place(scene,build(name,winter=winter),name,(x,y),turn)
    points = [p for vertices,_ in scene.parts.values() for p in vertices]
    trees = build("orchard",winter=winter)
    for i,(x,y) in enumerate(((-34,9),(-30,13),(-17,20),(-13,21),(4,18),(20,13),
                              (23,11),(24,17),(28,15),(33,18),(36,9),(-30,20),(31,-21))):
        group = f"Tree {i%12}"
        tree = Frame()
        tree.parts[group] = trees.parts[group]
        root = tree.parts[group][0][0]
        place(scene,tree,f"Edge {i}",(x-root[0],y-root[1]))
    device = Device()
    try:
        rgba = render(device,scene,points,size,14,39,winter,farmstead=31)
    finally:
        device.close()
    img = Image.frombytes("RGBA",(size,size),rgba).convert("RGB")
    return img.crop((size//18,size//5,size-size//18,size-size//5))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--overview",action="store_true")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=False)
    for winter, season in enumerate(("summer", "winter")):
        bake(bool(winter)).save(args.directory / f"{season}.png")
        if args.overview:
            overview(bool(winter)).save(args.directory / f"overview-{season}.png")
