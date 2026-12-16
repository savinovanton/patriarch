"""Regional studies for the 1703 map, in metres with Z up."""
from math import sin
from pathlib import Path
import sys

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from farmstead import barrel, part
from timber import Frame, lerp

MODES = {"north": 11, "south": 12, "siberia": 13, "chambers": 14}


def hip(f, w, d, z, rise, thatch, winter):
    """Four planar pitches, thick eaves and radiating sheaves on the hips."""
    part(f, "Hipped roof")
    material = "Snow" if winter else ("Rope" if thatch else "Verdigris")
    r = (w-d)*.5
    rim = [(s*w*.5, t*d*.5, z) for s, t in ((-1,-1), (1,-1), (1,1), (-1,1))]
    peak = [(r if x > 0 else -r, 0, z+rise) for x, y, _ in rim]
    lip = .31 if thatch else .16
    for i, b in enumerate(rim):
        a, c, e = rim[i-1], peak[i], peak[i-1]
        f.face(material, [a, b, c] if e == c else [a, b, c, e])
        f.face("Trim" if thatch else "Ridge",
               [(x, y, z-lip) for x, y, _ in (a, b)] + [b, a])
        if f.fine:
            n = round((w if a[1] == b[1] else d)/(.086 if thatch else .47))
            for j in range(n):
                t = (j+.5)/n
                start = lerp(a, b, t)
                end = lerp(e, c, t)
                if thatch:
                    mat = "Rope"
                    f.beam(lerp(start, end, f.rng.uniform(-.041, -.01)), lerp(start, end, .96),
                           .081, f.rng.uniform(.045, .12), "Snow" if winter else mat)
                else:
                    f.beam(start, end, .047, .051, material)
            if thatch:
                for level in (.27, .6, .84):
                    f.beam(lerp(a, e, level), lerp(b, c, level), .13, .14, material)
            f.beam(b, c, .17, .15, material)
    f.beam(peak[0], peak[1], .32, .24, material)


def porch(f, x, y, h, width, run):
    part(f, "Porch")
    f.box(x, y-.81, h-.24, width, 1.65, .24, "Trim")
    for s in (-1, 1):
        a = x+s*(width*.5-.13)
        f.box(a, y-1.42, 0, .19, .19, h+2.42, "Oak")
        f.box(a, y-.33, 0, .19, .19, h)
        f.box(a, y-.83, h+.84, .13, 1.53, .13, "Trim")
        if f.fine:
            f.beam((a, y-1.42, h+1.79), (a, y-.71, h+2.33), .115)
            for i in range(5):
                f.box(a, y-.21-i*.22, h, .07, .07, .85, "Cedar")
    f.steps(x, y-1.62, h, width-.2, run)
    f.gable(x, y-.86, h+2.41, width, 1.73, .85, .27, "SlateWood")


def north(f, winter):
    part(f, "House and byre")
    f.wall(0, 0, 0, 13.4, 6.42, 5.15)
    for s in (-1, 1):
        for y in (-1.84, 0, 1.84):
            f.opening(6.7*s, y, 3.13, .72, .91, s)
        f.opening(6.7*s, 0, .64, .48, .48, s)
    for x in (-5.47, -3.76, -2.05):
        f.opening(x, -3.21, 3.12, .74, .94)
        f.opening(x, 3.21, 3.12, .74, .94, rear=True)
    f.opening(0, -3.21, 2.13, 1.18, 1.99, door=True)
    f.opening(4.44, 3.21, .08, 2.31, 2.13, door=True, rear=True)
    f.opening(4.44, -3.21, 3.05, 1.47, 1.43, door=True)
    for x in (1.72, -1.32):
        f.box(x, -3.39, .03, .23, .19, 5.09, "Pitch")
    part(f, "Long roof")
    f.gable(0, 0, 5.15, 13.4, 6.42, 3.49, .85)
    porch(f, 0, -3.21, 2.13, 2.09, 3.02)
    part(f, "Hayloft ramp")
    f.beam((4.44, -3.46, 2.97), (4.44, -10.84, .024), 2.09, .16, "Cedar")
    for x in (3.53, 5.35):
        f.beam((x, -3.45, 3.1), (x, -10.83, .154), .12, .14, "Oak")
        for i in range(3):
            f.box(x, -3.73-i*2.35, 0, .22, .21, 2.82-i*.94, "Pitch")
    if f.fine:
        for i in range(16):
            f.box(4.44, -3.78-i*.437, 2.929-i*.1745, 1.77, .111, .078, "Trim")
    part(f, "Timber stack")
    for j in range(5 if f.fine else 1):
        f.box(-4.29, -3.97, j*.18, 3.31, .87, .165 if f.fine else .88, "Cedar")


def south(f, winter):
    part(f, "Limewash")
    f.box(0, 0, 0, 9.18, 4.65, .34, "Trim")
    f.box(0, 0, .31, 9, 4.5, 2.43, "Lime")
    f.opening(0, -2.25, .16, 1.03, 1.9, door=True)
    f.box(0, -2.55, 0, 1.53, .77, .17, "Stone")
    for x in (-3.19, -1.68, 2.53):
        f.opening(x, -2.25, .89, .68, .84)
        if f.fine:
            for s in (-1, 1):
                f.box(x+s*.59, -2.46, .88, .29, .084, 1, "Verdigris")
    for s in (-1, 1):
        f.opening(4.5*s, 0, .93, .69, .79, s)
    f.box(2.58, .36, 3.78, .54, .52, 1.94, "Lime")
    f.box(2.58, .36, 5.67, .66, .64, .17, "Brick")
    f.box(2.58, .36, 5.84, .36, .34, .018, "Pitch")
    hip(f, 10.36, 5.86, 2.8, 2.23, True, winter)
    part(f, "Wattle")
    for s in (-1, 1):
        for i in range(8):
            f.box(s*(1.12+i*.68), -4.59, 0, .081, .081, 1.07+.07*sin(i), "Oak")
        for j in range(9 if f.fine else 3):
            z = .1+j*(.098 if f.fine else .29)
            if f.fine:
                def tip(i):
                    return (s*(1.12+i*.68), -4.59+.065*(-1)**(i+j), z)
                for i in range(7):
                    f.beam(tip(i), tip(i+1), .051, .069, "Trim" if j%2 else "Cedar")
            else:
                f.box(s*3.5, -4.59, z, 4.85, .08, .18, "Trim")


def siberia(f, winter):
    part(f, "Cabin")
    f.wall(-2.87, 2.24, 0, 7.3, 5.14, 3.78)
    f.opening(-1.25, -.33, .71, 1.12, 1.98, door=True)
    for x in (-5.4, -3.84):
        f.opening(x, -.33, 1.46, .72, .89)
        f.opening(x, 4.81, 1.46, .72, .89, rear=True)
    for s in (-1, 1):
        f.opening(-2.87+s*3.65, 2.24, 1.46, .69, .78, s)
    f.gable(-2.87, 2.24, 3.78, 7.3, 5.14, 2.63, .67)
    porch(f, -1.25, -.33, .71, 1.88, 1.06)
    part(f, "Raised store")
    for x in (3.15, 6.36):
        for y in (1.19, 4.04):
            f.box(x, y, 0, .4, .4, .77, "Pitch")
            f.box(x, y, .69, .78, .78, .16, "Trim")
    f.box(4.75, 2.63, .84, 4.22, 3.87, .18)
    f.wall(4.75, 2.63, 1, 4, 3.62, 2.51)
    f.opening(4.75, .82, 1, 1.27, 1.82, door=True)
    f.steps(4.75, .7, 1, 1.67, 1.48)
    f.gable(4.75, 2.63, 3.51, 4, 3.62, 1.94, .61, "SlateWood")
    part(f, "Courtyard")
    for s in (-1, 1):
        f.box(8.06*s, .3, 0, .142, 11.55, 1.63, "Cedar")
        f.box(4.87*s, -5.48, 0, 6.43, .14, 1.63, "Cedar")
        f.box(1.65*s, -5.48, 0, .29, .29, 2.67, "Oak")
        for j in range(6):
            f.box(s*8.06, -5.48+j*2.31, 0, .24, .24, 1.82, "Pitch")
        for j in range(3):
            f.box(s*(3.25+j*1.6), -5.48, 0, .22, .22, 1.81, "Pitch")
    f.box(0, 6.05, 0, 16, .15, 1.63, "Cedar")
    f.box(0, -5.48, 2.57, 3.88, .25, .22, "Trim")
    f.gable(0, -5.48, 2.79, 3.72, .97, .69, .28)
    for i in range(3):
        if f.fine:
            barrel(f, -5.74+i*.86, -1.38, 0)
        else:
            f.spire(-5.74+i*.86, -1.38, 0, .88, .36, .34, 6, "Cedar", False)


def chambers(f, winter):
    part(f, "Masonry")
    f.box(0, 0, 0, 12.64, 7.39, .42, "Stone")
    f.box(0, 0, .4, 12, 7, 6.37, "Brick")
    for z, h, out in ((.42, .16, .43), (2.84, .19, .45), (3.15, .12, .32),
                      (6.28, .14, .44), (6.52, .26, .68)):
        f.box(0, 0, z, 12+out, 7+out, h, "Lime")
    for x in (-5.85, -1.32, 1.32, 5.85):
        for s in (-1, 1):
            f.box(x, s*3.53, .55, .35, .29, 5.72, "Lime")
            if f.fine:
                for z in (.52, 2.56, 3.2, 6.04):
                    f.box(x, s*3.58, z, .53, .38, .23, "Lime")
    for x in (-4.65, -2.6, 2.6, 4.65):
        f.opening(x, -3.5, 1.32, .62, .68, ornate=True)
        for s in (-1, 1):
            f.opening(x, s*3.5, 4, .9, 1.39, ornate=True, rear=s>0)
            for k in (-1, 1):
                f.beam((x+k*.75, s*3.74, 5.64), (x, s*3.74, 6.03), .14, .15, "Lime")
    for s in (-1, 1):
        for y in (-2.03, 0, 2.03):
            f.opening(6*s, y, 4, .91, 1.39, s, True)
            f.opening(6*s, y, 1.32, .62, .68, s, True)
        for y in (-3.29, 3.29):
            f.box(s*6, y, .56, .28, .26, 5.65, "Lime")
    f.opening(0, -3.5, 3.18, 1.38, 2.13, ornate=True, door=True)
    hip(f, 12.94, 7.94, 6.94, 3.96, False, winter)
    part(f, "Stair")
    f.box(0, -4.5, 0, 2.79, 2.04, 3.18, "Brick")
    f.box(0, -4.5, 3.01, 3.11, 2.26, .19, "Lime")
    if f.fine:
        f.beam((0, -9.69, -.08), (0, -5.59, 3.01), 2.17, .18, "Pitch")
    f.steps(0, -5.59, 3.18, 2.23, 4.12)
    for s in (-1, 1):
        f.box(s*1.25, -5.37, 3.19, .26, .26, 2.63, "Lime")
        f.box(s*1.25, -4.6, 3.19, .21, 1.8, .89, "Brick")
        f.box(s*1.25, -4.6, 4.06, .32, 1.8, .14, "Lime")
    f.gable(0, -4.62, 5.8, 2.82, 2.13, 1.05, .28, "Verdigris")


def build(name, lod=-1, winter=False):
    f = Frame(lod)
    {"north": north, "south": south, "siberia": siberia, "chambers": chambers}[name](f, winter)
    return f


def pixels(name, size, lod, yaw, elevation, winter):
    from close_view import Device, render

    scene = build(name, lod, winter)
    points = [p for verts, _ in build(name).parts.values() for p in verts]
    device = Device()
    try:
        return render(device, scene, points, size, yaw, elevation, winter, farmstead=MODES[name])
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
        save_blend(scene, args.out, label=args.scene.title())
    elif args.out.suffix.lower() == ".png":
        from close_view import png
        if not 64 <= args.size <= 4096:
            parser.error("Choose 64 to 4096 pixels")
        yaw, elevation = {"front": (24, 28),
                          "back": (152, 32), "map": (-24, 53), "snow": (-24, 53)}[args.view]
        rgba = pixels(args.scene, args.size, lod, yaw, elevation, args.view == "snow")
        args.out.write_bytes(png(args.size, rgba))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
