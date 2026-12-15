"""Original trading quarter studies. Metres, Z up, front faces south."""
import sys
from math import cos, sin, tau
from pathlib import Path

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from timber import Frame
from farmstead import barrel, part, place


def cask(f, x, y, s=1):
    if f.fine:
        barrel(f, x, y, 0, s)
    else:
        f.spire(x, y, 0, .88*s, .36*s, .34*s, 6, "Cedar", False)


def booth(lod, cloth):
    f = Frame(lod)
    part(f, "Counter")
    for x in (-1.46, 1.46):
        for y in (-.94, .94):
            f.box(x, y, 0, .11, .11, 2.26, "Cedar")
        if f.fine:
            f.beam((x, -.94, 1.7), (x, -.38, 2.24), .08)
            f.beam((x, -1.21, 2.16), (x, 1.21, 2.16), .10)
    f.box(0, -.72, 0, 2.78, .45, .81, "Oak")
    f.box(0, -.73, .81, 3.14, .88, .085, "Trim")
    for i, mat in enumerate(("Ochre", "Bale", "Verdigris", "Canvas")):
        x = (i-1.5)*.695
        f.box(x, -.75, .9, .64, .69, .18, mat)
        if f.fine:
            f.box(x, -1.19, .43, .64, .04, .64, mat)
            for z in (.49, .56):
                f.box(x, -1.215, z, .64, .014, .029, "Lime")
    part(f, "Canopy")
    f.box(0, 0, 2.73, 3.62, .10, .12)
    for x in (-1.46, 1.46):
        f.box(x, 0, 2.12, .09, .09, .65)
    for sign in (-1, 1):
        for i in range(5):
            mat = cloth if i % 2 == 0 else "Canvas"
            x = (i-2)*.72
            f.beam((x, 0, 2.86), (x, sign*1.36, 2.24), .721, .05, mat)
            f.box(x, sign*1.36, 2.02, .72, .04, .23, mat)
    return f


def hall(lod, kind):
    f = Frame(lod)
    house = kind == "House"
    shops = kind == "Shops"
    w = 12 if shops else 8
    h = 5.85 if house else 3.28
    part(f, "Log walls")
    f.box(0, 0, 0, w+.28, 4.68, .28, "Stone")
    f.wall(0, 0, .26, w, 4.4, h-.26)
    for side in (-1, 1):
        for y in (-1.1, 1.1):
            f.opening(side*w/2, y, h-1.96, .76, 1, side, house)
    if house:
        f.box(0, 0, 2.86, w+.5, 4.88, .18, "Trim")
        for x in (-3, -1.5, 0, 1.5, 3):
            f.opening(x, -2.2, 3.68, .83, 1.22, ornate=True)
            f.opening(x, 2.2, 3.68, .83, 1.22, rear=True)
    part(f, "Front")
    for x in ([-4, 0, 4] if shops else [0]):
        f.opening(x, -2.2, .22, 1.44, 2.13, door=True)
        for s in (-1, 1):
            f.opening(x+s*(1.34 if shops else 2.48), -2.2, 1.12, .77, .98)
    part(f, "Gallery")
    f.box(0, -3.1, 0, w+.22, 1.84, .24, "Cedar")
    f.box(0, -4.13, 0, w+.28, .31, .12, "Trim")
    f.box(0, -3.85, 2.36, w+.37, .16, .19)
    for x in range(-w//2, w//2+1, 2):
        f.box(x, -3.85, .24, .16, .16, 2.16)
        if f.fine:
            for s in (-1, 1):
                if abs(x+s) < w/2:
                    f.beam((x, -3.85, 1.87), (x+s*.53, -3.85, 2.38), .096)
            f.box(x, -3.85, 2.23, .31, .31, .13, "Trim")
    count = w*4+4 if f.fine else 1
    step = (w+1)/count
    for i in range(count):
        x = (i-(count-1)/2)*step
        f.beam((x, -2.15, 3.04), (x, -4.38, 2.46), step*.99, .11, "SlateWood")
    part(f, "Roof")
    f.gable(0, 0, h, w, 4.4, 2.62 if house else 2.1, .61,
            "Verdigris" if house else "Shake")
    if kind in ("Potter", "House"):
        x = w*.29
        top = h+(3.17 if house else 2.87)
        f.box(x, .62, h, .67, .69, top-h, "Brick")
        f.box(x, .62, top-.22, .83, .85, .18, "Lime")
        f.box(x, .62, top, .44, .46, .025, "Pitch")
    return f


def cart(lod):
    f = Frame(lod)
    part(f, "Cart")
    f.box(0, 0, .66, 1.33, 2.32, .15, "Trim")
    f.box(0, 0, .51, 2.05, .15, .16)
    for s in (-1, 1):
        f.box(s*.61, 0, .8, .10, 2.32, .46, "Cedar")
        f.beam((s*.49, -.74, .66), (s*.52, -3.49, .08), .096)
        x = s*.88
        if f.fine:
            rim = [(x, .55*cos(tau*i/16), .58+.55*sin(tau*i/16)) for i in range(16)]
            for i, p in enumerate(rim):
                f.beam(p, rim[i-1], .092, .084, "Pitch")
                if i % 2 == 0:
                    f.beam((x, 0, .58), p, .052, mat="Trim")
        else:
            f.beam((x-.05, 0, .58), (x+.05, 0, .58), 1.12, mat="Pitch", sides=8)
    for y in (-.58, .48):
        f.box(0, y, .81, 1.05, .99, .68, "Bale")
        for x in (-.3, .3):
            f.box(x, y, .81, .047, 1.02, .71, "Rope")
    return f


MODES = {"market": 4, "merchant": 5, "craft": 6}


def build(name, lod=-1):
    f = Frame(lod)
    if name == "market":
        place(f, hall(lod, "Shops"), "Rows", (0, 6))
        for i, x in enumerate((-6.7, 6.7)):
            for j, y in enumerate((-5.1, -1.16)):
                cloth = ("Ochre", "Verdigris")[i ^ j]
                place(f, booth(lod, cloth), f"Booth {i}.{j}", (x, y), 1 if not i else -1)
        place(f, cart(lod), "Delivery", (-2.67, -1.4))
        part(f, "Stores")
        for x in (-4.89, 3.5, 4.36):
            cask(f, x, 1, .97)
    elif name == "merchant":
        place(f, hall(lod, "House"), "House", (1.35, 6))
        place(f, hall(lod, "Store"), "Store", (-8.15, -2.7), 1)
        part(f, "Enclosure")
        for x in (-6.6, 6.6):
            f.box(x, -8, 0, 9.2, .15, 1.52, "Cedar")
        for x in (-11.2, 11.2):
            f.box(x, .7, 0, .15, 17.4, 1.52, "Cedar")
        f.box(0, 9.4, 0, 22.4, .15, 1.52, "Cedar")
        for x in (-2, 2):
            f.box(x, -8, 0, .32, .32, 3.02)
        f.gable(0, -8, 3, 4.35, 1.14, .74, .25)
        if f.fine:
            for x in (-11.2, 11.2):
                for i in range(9):
                    f.box(x, -8+i*2.17, 0, .24, .24, 1.74)
            for x in range(-10, 11, 2):
                if abs(x) > 2:
                    f.box(x, -8, 0, .24, .24, 1.74)
        place(f, booth(lod, "Ochre"), "Cloth", (7.5, -2.3), -1)
        part(f, "Freight")
        for i in range(3):
            for j in range(2):
                cask(f, 6+i*.91, 2+j*.9, 1.08)
    elif name == "craft":
        place(f, hall(lod, "Cooper"), "Cooper", (-5, 3))
        place(f, hall(lod, "Potter"), "Potter", (5, 3))
        part(f, "Cooperage")
        for i in range(4):
            for j in range(2):
                cask(f, -8.38+i*.96, -2.39-j*.97, 1.1-j*.21)
        for j in range(5 if f.fine else 1):
            f.box(-3.3, -4, j*.145, 3.07, .78, .138 if f.fine else .72, "Trim")
        part(f, "Pottery")
        for x in (3, 7):
            for s in (-1, 1):
                f.box(x+s*1.27, -3, 0, .18, .67, .81)
            f.box(x, -3, .81, 3.1, .9, .13, "Trim")
            for i in range(6):
                a = x+(i-2.5)*.48
                n = 12 if f.fine else 6
                if not f.fine:
                    f.spire(a, -3, .94, .45, .18, .14, n, "Brick", False)
                    continue
                for z, h, r, t in ((.94, .24, .12, .21), (1.18, .19, .21, .11)):
                    f.spire(a, -3, z, h, r, t, n, "Brick", False)
                if f.fine:
                    f.spire(a, -3, 1.37, .08, .11, .14, n, "Ochre", False)
    else:
        raise ValueError(name)
    return f


def capture(name, view, size, lod):
    from close_view import Device, png, render

    if not 64 <= size <= 4096:
        raise ValueError("Choose 64 to 4096 pixels")
    master = build(name)
    frame = master if lod == -1 else build(name, lod)
    points = [p for vertices, _ in master.parts.values() for p in vertices]
    yaw, elevation = {"front": (24, 31), "back": (156, 35),
                      "map": (-19, 52), "snow": (-19, 52)}[view]
    device = Device()
    try:
        pixels = render(device, frame, points, size, yaw, elevation,
                        winter=view == "snow", farmstead=MODES[name])
    finally:
        device.close()
    return png(size, pixels)


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", choices=MODES)
    parser.add_argument("out", type=Path)
    parser.add_argument("--view", choices=["front", "back", "map", "snow"], default="front")
    parser.add_argument("--size", type=int, default=2048)
    parser.add_argument("--compact", action="store_true")
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else None)
    lod = 0 if args.compact else -1
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if args.out.suffix.lower() == ".blend":
        from farmstead import save_blend
        if args.view != "front":
            parser.error("Blend export supports summer geometry only")
        save_blend(build(args.scene, lod), args.out, label=args.scene.title())
    elif args.out.suffix.lower() == ".png":
        args.out.write_bytes(capture(args.scene, args.view, args.size, lod))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
