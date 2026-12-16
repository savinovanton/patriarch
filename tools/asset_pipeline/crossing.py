"""Road and river studies. Metres, Z up. The Shore group is preview scenery."""
import sys
from math import cos, sin, tau
from pathlib import Path

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from farmstead import part, place
from posad import cask, cart
from timber import Frame

MODES = {"forge": 7, "inn": 8, "watermill": 9, "bridge": 10}


def bank(f, bridge, winter):
    part(f, "Shore")
    material = "Snow" if winter else "Ground"
    for s in ((-1, 1) if bridge else (-1,)):
        def edge(y):
            d = (8.5 if bridge else -3.58) + max(0, min(1, (abs(y)-3)*.22))*(
                .59*sin(.48*y+s)+.16*sin(y*1.03))
            return [(s*(d-(2.08 if bridge else .86)), y, -.4), (s*d, y, 1.14), (s*70, y, 1.14)]

        for i in range(-120, 120):
            a, b = edge(i*.5), edge((i+1)*.5)
            for j in (0, 1):
                for tri in ([a[j], a[j+1], b[j+1]], [a[j], b[j+1], b[j]]):
                    f.face(material, tri[::s])


def bridge(f, winter=False):
    part(f, "Trestles")
    for x in (-8, -4, 0, 4, 8):
        f.box(x, 0, .74, .4, 4.65, .29)
        for s in (-1, 1):
            f.beam((x, s*1.92, -.85), (x, s*1.92, 1.09), .38,
                   mat="Pitch", sides=10 if f.fine else 0)
            f.beam((x, s*1.88, .07), (x, s*.78, .81), .23)
            if f.fine:
                f.beam((x, s*1.92, .09), (x+1.24, s*1.92, 1.1), .19)
                f.beam((x, s*1.92, .09), (x-1.24, s*1.92, 1.1), .19)
    part(f, "Deck")
    for y in (-1.9, 0, 1.9):
        f.box(0, y, 1, 19.2, .28, .24, "Pitch")
    if f.fine:
        for i in range(80):
            width = f.rng.uniform(4.44, 4.55)
            wood = f.rng.choice(["Oak", "Cedar", "Pine"])
            f.box((i-39.5)*.24, 0, 1.23, .234, width, .14, "Snow" if winter else wood)
    else:
        f.box(0, 0, 1.23, 19.2, 4.5, .14, "Snow" if winter else "Cedar")
    for s in (-1, 1):
        f.beam((s*9.6, 0, 1.3), (s*11.44, 0, 1.07), 4.48, .14, "Snow" if winter else "Cedar")
        y = s*2.05
        for i in range(-5, 6):
            x = i*1.87
            f.box(x, y, 1.34, .17, .18, 1.16)
            if f.fine:
                f.box(x, y, 2.45, .22, .23, .11, "Trim")
                if i < 5:
                    f.beam((x, y, 1.49), (x+1.87, y, 2.27), .095)
        for z in (1.55, 2.27):
            f.box(0, y, z, 19.16, .13, .14, "Trim")
    for s in (-1, 1):
        for y in (-2.46, 2.46):
            f.box(s*10.15, y, .94, .36, .34, 1.29, "Pitch")
            f.box(s*10.15, y, 2.23, .42, .41, .12, "Trim")


def wheel(f):
    part(f, "Wheel")
    n = 24 if f.fine else 12
    for x in (4.72, 5.86):
        def point(i, r):
            a = tau*i/n
            return (x, cos(a)*r, 1.96+sin(a)*r)

        for i in range(n):
            f.beam(point(i, 2.11), point(i+1, 2.11), .18, .19, "Pitch")
            if i % (3 if f.fine else 2) == 0:
                f.beam(point(0, 0), point(i, 2.12), .17, .2, "Trim")
            if f.fine:
                f.beam(point(i, 1.83), point(i+1, 1.83), .11, .13, "Oak")
        if x == 4.72:
            for i in range(n):
                a = tau*i/n
                f.beam(point(i, 2.21), (5.99, *point(i, 2.21)[1:]), .49, .088,
                       "Cedar", across=(0, -sin(a), cos(a)))
    f.beam((3.3, 0, 1.96), (6.59, 0, 1.96), .49, mat="Oak", sides=12 if f.fine else 6)
    part(f, "Bearing")
    for y in (-.68, .68):
        f.box(6.31, y, -.55, .28, .26, 2.38, "Pitch")
    f.box(6.31, 0, 1.54, .41, 1.89, .22)


def roofed(f, x, y, w, d, z, rise, mat):
    part(f, "Roof")
    f.gable(x, y, z, w, d, rise, .63, mat)


def stack(f, x, y, z, height):
    part(f, "Chimney")
    f.box(x, y, z, .81, .76, height, "Brick")
    f.box(x, y, z+height-.31, .96, .91, .16, "Lime")
    f.box(x, y, z+height, .53, .47, .037, "Pitch")


def watermill(f):
    part(f, "Mill")
    f.box(0, 0, 1.12, 7.24, 6.29, .64, "Stone")
    f.wall(0, 0, 1.74, 7, 6, 4.94)
    f.opening(-1, -3, 1.74, 1.42, 2.22, door=True)
    for x in (-2.36, 0, 2.36):
        f.opening(x, -3, 4.86, .86, 1.03)
        f.opening(x, 3, 3.17, .86, 1.03, rear=True)
    for s in (-1, 1):
        for y in (-1.54, 1.54):
            f.opening(s*3.5, y, 4.89, .84, .89, s)
    f.box(-1, -3.47, 1.14, 2.45, 1.03, .61)
    for i in range(3):
        f.box(-1, -4.13-i*.31, 1.14, 2.28, .32, .45-i*.15, "Trim")
    roofed(f, 0, 0, 7, 6, 6.68, 3.11, "Shake")
    wheel(f)
    part(f, "Retaining wall")
    for y in range(-4, 5, 2):
        f.box(3.83, y, -.38, .25, .24, 1.82, "Pitch")
    for i in range(5 if f.fine else 1):
        f.box(3.64, 0, i*.23, .22, 8.44, .22 if f.fine else 1.14)
    part(f, "Grain")
    for x in (1.25, 2.29):
        f.box(x, -3.68, 1.14, .96, .89, .75, "Bale")
        for a in (-.27, .27):
            f.box(x+a, -3.68, 1.14, .052, .92, .77, "Rope")


def gallery(f, x, y, width, depth, z):
    part(f, "Canopy")
    for offset in ((-.5, -.27, -.09, .09, .27, .5) if width > 10 else (-.5, -.07, .21, .5)):
        a = x+offset*width
        f.box(a, y-depth, 0, .18, .18, z-.47)
        if f.fine:
            for s in (-1, 1):
                if abs(a-x+s*.48) < width/2:
                    f.beam((a, y-depth, z-1.11), (a+s*.53, y-depth, z-.58), .12)
            f.beam((a, y, z-.14), (a, y-depth-.26, z-.63), .14)
    f.box(x, y-depth, z-.67, width+.33, .22, .21)
    n = round(width*4) if f.fine else 1
    step = (width+.82)/n
    for i in range(n):
        a = x+(i-(n-1)/2)*step
        f.beam((a, y+.1, z), (a, y-depth-.4, z-.53), step*.99, .12, "SlateWood")


def forge(f):
    part(f, "Smithy")
    f.box(0, 1, 0, 7.26, 4.77, .31, "Stone")
    f.wall(0, 1, .3, 7, 4.5, 3.2)
    f.opening(-1.51, -1.25, .26, 1.61, 2.37, door=True)
    f.opening(1.48, -1.25, 1.17, 1.21, .94)
    for s in (-1, 1):
        f.opening(s*3.5, 1, 1.3, .77, 1.08, s)
    roofed(f, 0, 1, 7, 4.5, 3.5, 2.33, "Shake")
    gallery(f, 0, -1.25, 6.84, 2.75, 3.21)
    part(f, "Hearth")
    f.box(3.98, 1, 0, 1.44, 2.37, 2.93, "Stone")
    f.box(3.98, 1, 2.93, 1.17, 1.49, .63, "Brick")
    stack(f, 3.98, 1, 3.52, 3.19)
    part(f, "Benches")
    for x in (-2.46, 2.46):
        for s in (-1, 1):
            f.box(x+s*.62, -3.2, 0, .19, .74, .82)
        f.box(x, -3.2, .82, 1.63, .85, .14, "Trim")
        for i in range(4):
            f.box(x, -3.46+i*.17, .96, 1.23, .102, .084, "Iron")
    cask(f, 4.5, -1.67)
    cask(f, 4.69, -2.54, .83)
    for j in range(4 if f.fine else 1):
        f.box(-4.52, .25, j*.18, .97, 3.86, .17 if f.fine else .71, "Cedar")


def inn(f):
    part(f, "Lodging")
    f.box(0, 2, 0, 12.32, 5.29, .32, "Stone")
    f.wall(0, 2, .31, 12, 5, 6.04)
    f.opening(0, -.5, .28, 1.57, 2.27, door=True)
    f.box(0, -.94, 0, 2.24, .81, .29, "Trim")
    for i in range(-3, 4):
        x = i*1.63
        f.opening(x, -.5, 4.16, .86, 1.27, ornate=True)
        f.opening(x, 4.5, 4.16, .86, 1.27, rear=True)
        if abs(i) >= 2:
            f.opening(x, -.5, 1.32, .77, .89)
    for s in (-1, 1):
        for y in (.63, 3.37):
            f.opening(6*s, y, 4.15, .81, 1.15, s, True)
    roofed(f, 0, 2, 12, 5, 6.35, 3.16, "Shake")
    stack(f, -3.95, 2.79, 6.35, 3.74)
    gallery(f, 0, -.5, 11.61, 1.54, 3.54)
    part(f, "Hitching rail")
    for x in (-5.61, -2.37):
        f.box(x, -4.4, 0, .22, .22, 1.35)
    f.box(-3.99, -4.4, 1.08, 3.65, .19, .19)
    f.box(-4, -4.98, 0, 2.58, .63, .54, "Cedar")
    f.box(-4, -4.98, .54, 2.38, .47, .02, "Pitch")
    cask(f, 5.49, -3.02)
    place(f, cart(f.lod), "Guest", (3.3, -4.17))


def build(name, lod=-1, winter=False):
    f = Frame(lod)
    if name == "bridge":
        bridge(f, winter)
    else:
        {"forge": forge, "inn": inn, "watermill": watermill}[name](f)
    if name in ("watermill", "bridge"):
        bank(f, name == "bridge", winter)
    return f


def pixels(name, size, lod, yaw, elevation, winter):
    from close_view import Device, render

    scene = build(name, lod, winter)
    ref = scene if lod == -1 else build(name)
    points = [p for group, (verts, _) in ref.parts.items() if group != "Shore" for p in verts]
    device = Device()
    try:
        return render(device, scene, points, size, yaw, elevation, winter,
                      "Shore" in scene.parts and not winter, farmstead=MODES[name])
    finally:
        device.close()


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
        scene = build(args.scene, lod)
        save_blend(scene, args.out, label=args.scene.title(), water="Shore" in scene.parts)
    elif args.out.suffix.lower() == ".png":
        from close_view import png
        if not 64 <= args.size <= 4096:
            parser.error("Choose 64 to 4096 pixels")
        yaw, elevation = {"front": (58 if args.scene == "watermill" else 31, 28),
                          "back": (152, 32), "map": (-24, 53), "snow": (-24, 53)}[args.view]
        rgba = pixels(args.scene, args.size, lod, yaw, elevation, args.view == "snow")
        args.out.write_bytes(png(args.size, rgba))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
