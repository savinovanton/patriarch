"""Two original settlement studies, built in metres from shared pilot modules."""
import sys
from math import sin
from pathlib import Path

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from farmstead import barrel, fence, gate, part, place, save_blend, shed
from models import build, porch
from timber import Frame, lerp


def wing(stable):
    f = Frame()
    part(f, "Building")
    f.box(0, 0, 0, 8.04, 4.65, .42, "Stone")
    f.wall(0, 0, .38, 8, 4.6, 3.14)
    if stable:
        for x in (-2.32, 0, 2.32):
            f.opening(x, -2.3, .18, 1.83, 2.42, door=True)
            f.box(x, -2.57, .025, 2, .53, .15, "Oak")
    else:
        f.opening(0, -2.3, .55, 1.24, 2.19, door=True, ornate=True)
        for x in (-3.05, -1.6, 1.6, 3.05):
            f.opening(x, -2.3, 1.38, .76, 1.09, ornate=True)
        porch(f, 0, -2.33, .6, 2.07, 1.04, True)
    for sign in (-1, 1):
        for y in (-1.05, 1.05):
            f.opening(sign*4, y, 1.46, .71, .98, sign, not stable)
    part(f, "Roof")
    f.gable(0, 0, 3.52, 8, 4.6, 2.17, .51, "Shake" if stable else "Verdigris")
    return f


def estate():
    f = Frame()
    place(f, build("manor"), "Manor", (0, 6.1))
    place(f, wing(False), "Wing", (-12, -3.4), 1)
    place(f, wing(True), "Stable", (12, -3.4), -1)
    place(f, gate(), "Gateway", (0, -11.2))
    part(f, "Pale fence")
    line = [(-1.76, -11.2), (-15.65, -11.2), (-15.65, 11.6),
            (15.65, 11.6), (15.65, -11.2), (1.76, -11.2)]
    for i, (a, b) in enumerate(zip(line, line[1:])):
        fence(f, a, b, skip_start=i == 0)
    part(f, "Entry piers")
    for x in (-3.75, 3.75, -15.65, 15.65):
        f.box(x, -11.2, 0, .66, .66, .29, "Stone")
        f.box(x, -11.2, .29, .48, .48, 1.66, "Lime")
        f.box(x, -11.2, 1.94, .61, .61, .14, "Ochre")
        f.spire(x, -11.2, 2.08, .68, .58, .048, 4, "Verdigris")
    part(f, "Hitching rails")
    for x in (4.6, 7.3):
        f.box(x, -6.17, 0, .2, .2, 1.28)
    f.log((4.36, -6.17, 1.11), (7.54, -6.17, 1.11), .18)
    barrel(f, 8.88, -7, 0)
    return f


def warehouse():
    f = Frame()
    part(f, "Store")
    f.wall(0, 0, 0, 10.2, 5.3, 3.63)
    for x in (-2.54, 2.54):
        f.opening(x, -2.65, 0, 2.34, 2.65, door=True)
        f.box(x, -2.94, 0, 2.53, .48, .12, "Trim")
        for sign in (-1, 1):
            f.beam((x, -2.99, 2.46), (x+sign*1.03, -2.99, .28), .10, mat="Oak")
    for s in (-1, 1):
        for y in (-1.22, 1.22):
            f.opening(s*5.1, y, 2.06, .69, .66, s)
    part(f, "Roof")
    f.gable(0, 0, 3.63, 10.2, 5.3, 2.63, .73)
    return f


def wharf(winter=False):
    f = Frame()
    part(f, "Shore")
    def section(x):
        y = 1.25 if abs(x) <= 13 else 1.25 + 1.4*sin((abs(x)-13)*.38) + .32*sin(x*1.6)
        run = .04 if abs(x) <= 13 else 2.7
        return [(x, y-run, -.42), (x, y, 1.13), (x, 85, 1.13)]

    for x in range(-85, 85):
        a, b = section(x), section(x+1)
        for j in (0, 1):
            mat = "Snow" if winter else "Ground"
            f.face(mat, [a[j], b[j], b[j+1]])
            f.face(mat, [a[j], b[j+1], a[j+1]])
    part(f, "Embankment")
    for j in range(6):
        f.log((-13.6, 1.25, .085+j*.194), (13.6, 1.25, .085+j*.194), .22)
    for x in range(-13, 14, 2):
        f.log((x, 1.09, -.5), (x, 1.09, 1.41), .29, "Pitch")
    place(f, warehouse(), "Warehouse", (-5, 6.27), height=1.13)
    place(f, shed(), "Awning", (7.28, 5.74), height=1.13)
    part(f, "Landing")
    for x in (-10, -7.5, -5, -2.5, 0, 2.5, 5, 7.5, 10):
        for y in (-2.45, .55):
            f.log((x, y, -.74), (x, y, 1.59), .33)
        f.box(x, -.95, .63, .25, 4.54, .31)
        f.beam((x, -2.46, .03), (x, .54, .72), .16)
    for y in (-2.06, -.95, .17):
        f.box(0, y, .94, 21, .19, .09)
    for i in range(84):
        x = (i-41.5)*.25
        f.box(x, -.95, 1.03, .242, f.rng.uniform(4.49, 4.63), .102, f.rng.choice(["Oak", "Cedar", "Pine"]))
    part(f, "Freight")
    for x, y in ((-8, -1.44), (-7.15, -1.52), (-7.6, -.69), (8, .14), (8.88, -.12), (8.12, -1)):
        barrel(f, x, y, 1.14)
    for j in range(2):
        for i in range(4-j):
            x = 1.31+i*1.15+j*.56
            f.box(x, -.78, 1.14+j*.61, 1.08, .85, .60, "Bale")
            for sign in (-1, 1):
                f.box(x+sign*.29, -.78, 1.14+j*.61, .06, .88, .61, "Rope")
    if not winter:
        place(f, build("barge"), "Vessel", (0, -7.29))
        part(f, "Gangway")
        for i in range(5):
            x = 3.08+i*.22
            f.beam((x, -2.95, 1.2), (x, -4.74, 1.59), .213, .089, "Trim")
        part(f, "Mooring")
        for s in (-1, 1):
            a, b = (s*10, -2.45, 1.43), (s*8.6, -5.41, 1.51)
            mid = list(lerp(a, b, .5))
            mid[2] -= .26
            f.beam(a, mid, .072, mat="Rope", sides=6)
            f.beam(mid, b, .072, mat="Rope", sides=6)
    return f


def capture(name, view, size):
    from close_view import Device, png, render

    if not 64 <= size <= 4096:
        raise ValueError("Use a size between 64 and 4096")
    port = name == "wharf"
    snow = view == "snow"
    reference = wharf() if port else estate()
    frame = wharf(True) if snow and port else reference
    points = [p for group, (vertices, _) in reference.parts.items() if group != "Shore" for p in vertices]
    yaw, elevation = {"front": (22, 32), "back": (158, 33),
                      "map": (-23, 52), "snow": (-23, 52)}[view]
    device = Device()
    try:
        pixels = render(device, frame, points, size, yaw, elevation,
                        winter=snow, water=port and not snow, farmstead=3 if port else 2)
    finally:
        device.close()
    return png(size, pixels)


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", choices=["estate", "wharf"])
    parser.add_argument("out", type=Path)
    parser.add_argument("--view", choices=["front", "back", "map", "snow"], default="front")
    parser.add_argument("--size", type=int, default=2048)
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else None)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if args.out.suffix.lower() == ".blend":
        if args.view != "front":
            parser.error("Blend export is supported for the summer master only")
        port = args.scene == "wharf"
        save_blend(wharf() if port else estate(), args.out, label=args.scene.title(), water=port)
    elif args.out.suffix.lower() == ".png":
        args.out.write_bytes(capture(args.scene, args.view, args.size))
    else:
        parser.error("Choose a .png or .blend destination")


if __name__ == "__main__":
    main()
