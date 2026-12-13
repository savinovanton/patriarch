"""An original timber farmstead study. Blender metres, Z up, entrance towards -Y."""
from math import ceil, cos, hypot, sin, tau

import sys
from pathlib import Path

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from models import build
from timber import Frame, add, lerp


def part(frame, name):
    frame.group = name
    frame.weld = {}


def place(scene, module, label, xy, turns=0, height=0):
    """Rigid quarter turns preserve the local grain coordinates."""
    def rotate(p):
        x, y, z = p
        for _ in range(turns % 4):
            x, y = -y, x
        return x, y, z

    for group, (points, faces) in module.parts.items():
        name = f"{label} / {group}"
        if name in scene.parts:
            raise ValueError(name)
        scene.parts[name] = (
            [add(rotate(p), (*xy, height)) for p in points],
            [(mat, ids, uv, rotate(normal)) for mat, ids, uv, normal in faces],
        )


def barrel(f, x, y, z, s=1):
    for a, b, r, t in ((0, .42, .32, .39), (.42, .88, .39, .32)):
        f.spire(x, y, z+s*a, s*(b-a), s*r, s*t, 14, "Cedar", False)
    # Fine spires already include their end caps. A second lid fails Mesh.validate().
    for h, radius in ((.09, .35), (.39, .401), (.73, .36)):
        f.spire(x, y, z+s*h, .052*s, s*radius, s*radius, 14, "Iron", False)


def granary():
    f = Frame()
    part(f, "Footings")
    for x in (-1.84, 0, 1.84):
        for y in (-1.36, 1.36):
            f.box(x, y, 0, .52, .48, .24, "Stone")
            f.box(x, y, .21, .29, .29, .56, "Pitch")
            f.box(x, y, .63, .67, .62, .14, "Oak")
    for y in (-1.37, 1.37):
        f.log((-2.5, y, .84), (2.5, y, .84), .31)
    part(f, "Store")
    f.box(0, 0, .89, 4.65, 3.65, .13)
    f.wall(0, 0, .97, 4.45, 3.42, 2.45)
    f.opening(0, -1.71, .98, 1.34, 1.72, door=True)
    for sign in (-1, 1):
        for i in range(-1, 2):
            f.box(2.38*sign, i*.25, 2.8, .045, .12, .29, "Pitch")
    part(f, "Plank roof")
    f.gable(0, 0, 3.42, 4.45, 3.42, 1.76, .58)
    part(f, "Landing")
    for j in range(5):
        f.box(0, -1.82-.216*j, .89, 3.56, .208, .11, "Cedar")
    for x in (-1.54, 1.54):
        f.box(x, -2.54, 0, .22, .22, .9)
        f.box(x, -2.21, .73, .21, 1.26, .17)
    f.steps(0, -2.78, 1, 1.75, 1.38)
    barrel(f, 1.35, -2.29, 1, .83)
    return f


def shed():
    f = Frame()
    part(f, "Posts")
    for x in (-2.22, 0, 2.22):
        for s in (-1, 1):
            h = 2.28 if s > 0 else 3.15
            f.box(x, s*1.04, 0, .18, .18, h, "Cedar")
            f.beam((x, s*1.04, h-.78), (x, s*.43, h-.14+s*.20), .118)
        f.beam((x, -1.38, 3.28), (x, 1.38, 2.13), .13)
    for s in (-1, 1):
        f.box(0, s*1.04, 2.09 if s > 0 else 2.97, 4.86, .17, .18)
    for i in range(8):
        f.box(0, 1.12, .14+i*.24, 4.67, .075, .224, "Oak")
    part(f, "Lean-to")
    for i in range(24):
        x = (i-11.5)*.216
        f.beam((x, -1.46, 3.43), (x, 1.46, 2.214), .208, .096,
               f.rng.choice(["Shake", "Shake", "SlateWood"]))
    part(f, "Supplies")
    for i in range(5):
        for j in range(8-i):
            x = -1.93+(j+i*.5)*.22
            f.log((x, -.76-f.rng.random()*.14, .12+i*.19), (x, .95, .12+i*.19), .217)
    for x, y in ((.56, .28), (1.45, .55), (1.22, -.38)):
        barrel(f, x, y, 0, f.rng.uniform(.85, 1.09))
    return f


def gate():
    f = Frame()
    part(f, "Gateway")
    for sign in (-1, 1):
        f.box(sign*1.76, 0, 0, .31, .31, 2.98, "Cedar")
        f.beam((sign*1.76, 0, 2.10), (sign*1.11, 0, 2.87), .14)
    f.box(0, 0, 2.82, 3.98, .28, .23)
    f.gable(0, 0, 3, 3.84, .83, .67, .22)
    part(f, "Open leaves")
    for s in (-1, 1):
        x = s*1.56
        for i in range(9):
            f.box(x, .12+.17*i, .07, .065, .161, 1.82, f.rng.choice(["Pine", "Oak", "Cedar"]))
        for z in (.35, 1.48):
            f.box(x-s*.062, .79, z, .065, 1.54, .12, "Trim")
            f.box(x+s*.05, .28, z, .052, .55, .096, "Iron")
        f.beam((x-s*.065, .08, .45), (x-s*.065, 1.45, 1.47), .082)
    return f


def fence(f, a, b, skip_start=False):
    length = hypot(b[0]-a[0], b[1]-a[1])
    count = ceil(length/2.5)
    for i in range(int(skip_start), count):
        x, y = lerp(a, b, i/count)
        f.box(x, y, 0, .151, .151, f.rng.uniform(1.23, 1.39), "Pitch")
    for z in (.32, .71, 1.1):
        for i in range(count):
            u, v = lerp(a, b, i/count), lerp(a, b, (i+1)/count)
            f.beam((*u, z), (*v, z), .093, .14, f.rng.choice(["Oak", "Cedar"]))


def yard():
    scene = Frame()
    place(scene, build("izba"), "House", (-2.35, 3.12))
    place(scene, granary(), "Granary", (5.74, 3.58))
    place(scene, shed(), "Shed", (-8.38, -2.45), 1)
    place(scene, gate(), "Gate", (2.6, -6.86))
    part(scene, "Enclosure")
    outline = [(.84, -6.86), (-10.48, -6.86), (-10.48, 7.48),
               (9.21, 7.48), (9.21, -6.86), (4.36, -6.86)]
    for a, b in zip(outline, outline[1:]):
        fence(scene, a, b, skip_start=a == outline[0])
    part(scene, "Edge grass")
    for a, b in zip(outline, outline[1:]):
        for _ in range(round(4*hypot(a[0]-b[0], a[1]-b[1]))):
            x, y = lerp(a, b, scene.rng.random())
            x += scene.rng.uniform(-.38, .38)
            y += scene.rng.uniform(-.38, .38)
            for _ in range(7):
                angle = scene.rng.random()*tau
                dx, dy = .14*cos(angle), .14*sin(angle)
                scene.face("Ground", [(x-dy*.31, y+dx*.31, 0), (x+dy*.31, y-dx*.31, 0),
                                      (x+dx, y+dy, scene.rng.uniform(.09, .38))])
    return scene


def capture(frame, view, size):
    from close_view import Device, png, render

    if not 64 <= size <= 4096:
        raise ValueError("Use a size between 64 and 4096")
    yaw, elevation = {"front": (22, 31), "back": (151, 33),
                      "map": (-20, 55), "snow": (-20, 55)}[view]
    points = [p for vertices, _ in frame.parts.values() for p in vertices]
    device = Device()
    try:
        pixels = render(device, frame, points, size, yaw, elevation,
                        winter=view == "snow", farmstead=True)
    finally:
        device.close()
    return png(size, pixels)


def save_blend(frame, destination, *, label="Farmstead", water=False):
    import bpy
    from mathutils import Vector
    from studio import compose, material, realize
    from pilot_palette import PALETTE

    if destination.exists():
        raise FileExistsError(destination)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.world = bpy.data.worlds.new("Sky")
    scene.world.color = (.36, .41, .5)
    mats = {name: material(name) for name in PALETTE}
    collection = bpy.data.collections.new(label)
    scene.collection.children.link(collection)
    realize(frame, collection, mats)
    bpy.ops.mesh.primitive_plane_add(size=220, location=(0, 0, -.015))
    bpy.context.object.data.materials.append(mats["Water" if water else "Ground"])
    bpy.ops.object.light_add(type="SUN", location=(0, 0, 35))
    light = bpy.context.object
    light.data.energy = 4.1
    light.data.angle = .157
    light.data.color = (1, .82, .60)
    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    scene.render.resolution_x = scene.render.resolution_y = 1600
    compose(cam, light, [Vector(p) for group, (vertices, _) in frame.parts.items() if group != "Shore" for p in vertices], 22, 31)
    bpy.ops.wm.save_as_mainfile(filepath=str(destination.resolve()), compress=True)


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--view", choices=["front", "map", "back", "snow"], default="front")
    parser.add_argument("--size", type=int, default=2048)
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else None)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if args.out.suffix.lower() == ".blend":
        save_blend(yard(), args.out)
    elif args.out.suffix.lower() == ".png":
        args.out.write_bytes(capture(yard(), args.view, args.size))
    else:
        parser.error("Choose a .png or .blend destination")
