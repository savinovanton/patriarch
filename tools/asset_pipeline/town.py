"""Urban studies in metres, Blender +Z up. Entrance faces -Y."""
import sys
from pathlib import Path
from math import cos, sin, pi, tau

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from timber import Frame, ring
from farmstead import part, place, barrel
from regional import porch

MODES = {"court": 15, "office": 16, "church": 17, "belfry": 18, "monastery": 19}


def lathe(f, x, y, profile, mat, sides=16, cap=True):
    """Continuous shell with a single top cap. Profiles are (height, radius)."""
    f.weld = {}
    last = None
    for z, r in profile:
        row = ring(x, y, z, r, sides, pi/sides)
        if last:
            for i in range(sides):
                f.face(mat, (last[i-1], last[i], row[i], row[i-1]))
        last = row
    if cap:
        f.face(mat, last)


def cross_finial(f, x, y, z, h):
    f.box(x, y, z, .068*h, .068*h, h, "Brass")
    f.box(x, y, z+.59*h, .59*h, .072*h, .064*h, "Brass")
    if f.fine:
        f.box(x, y, z+.82*h, .33*h, .077*h, .055*h, "Brass")
        f.beam((x-.19*h, y, z+.36*h), (x+.19*h, y, z+.19*h), .057*h, mat="Brass")


def crown(f, x, y, z, r, metal=False):
    n = 24 if f.fine else 8
    profile = [(0,.53),(.13,.74),(.36,.93),(.62,1),(.89,.93),
               (1.19,.7),(1.51,.34),(1.77,.14),(1.97,.07)]
    if not f.fine:
        profile = [profile[i] for i in (0, 3, 5, 8)]
    skin = "Brass" if metal else "Verdigris"
    lathe(f, x, y, [(z+a*r, b*r) for a,b in profile], skin, n)
    if f.fine:
        for i in range(12):
            t = (i+.25)*tau/12
            path = [(x+cos(t)*b*r, y+sin(t)*b*r, z+a*r) for a,b in profile]
            for a,b in zip(path, path[1:]):
                f.beam(a, b, .026*r, mat=skin)
    cross_finial(f, x, y, z+1.91*r, r*1.25)


def arch(f, x, y, z, span, depth, mat="Lime"):
    """Open arch springing from z. No hidden wall across the opening."""
    radius = span*.5
    n = 12 if f.fine else 5
    top = z+radius+.23
    for i in range(n):
        def section(k):
            t = pi*k/n
            a, b = x-radius*cos(t), z+radius*sin(t)
            return [(a, y-depth*.5, b), (a, y+depth*.5, b),
                    (a, y+depth*.5, top), (a, y-depth*.5, top)]
        left, right = section(i), section(i+1)
        for j in (0, 1, 2):
            f.face(mat, [left[j-1], left[j], right[j], right[j-1]])
        if f.fine:
            a,b = left[0],right[0]
            f.beam(a, b, .11, .13, "Lime")
    f.box(x, y, top, span, depth, .065, mat)


def arched_light(f, x, y, z, w, h, side=False):
    """Inset dark glazing, raised masonry arch and stone sill."""
    def at(u, v, out):
        return (x+out, y+u, z+v) if side else (x+u, y-out, z+v)
    n = 10 if f.fine else 4
    curve = [(-.5*w, 0)] + [(-.5*w*cos(pi*i/n), h-.5*w+.5*w*sin(pi*i/n))
                             for i in range(n+1)] + [(.5*w, 0)]
    f.weld = {}
    f.face("Mica", [at(u, v, .055) for u, v in reversed(curve)])
    if f.fine:
        for a,b in zip(curve,curve[1:]):
            f.beam(at(*a,.095), at(*b,.095), .132, .14, "Lime")
        f.beam(at(0,0,.091), at(0,h,.091), .047, mat="Trim")
        f.beam(at(-w*.5,h*.56,.091), at(w*.5,h*.56,.091), .054, mat="Trim")
        f.beam(at(-w*.68,0,.105), at(w*.68,0,.105), .23, .15, "Lime")


def gable_row(lod):
    f = Frame(lod)
    count = 14 if f.fine else 6
    for x in (-3.72, 0, 3.72):
        arc = [(x+1.79*cos(i*pi/count), -5.69, 10.77+1.43*sin(i*pi/count))
               for i in range(count+1)]
        f.weld = {}
        f.face("Lime",arc)
        f.face("Lime",[(a,b+.23,c) for a,b,c in reversed(arc)])
        for p,q in zip(arc,arc[1:]):
            f.face("Verdigris",[p,q,(q[0],q[1]+.23,q[2]),(p[0],p[1]+.23,p[2])])
            if f.fine:
                f.beam(p,q,.32,.115,"Verdigris")
                def trim(t):
                    return (x+(t[0]-x)*.83,t[1]-.042,10.77+(t[2]-10.77)*.82)
                f.beam(trim(p),trim(q),.09,.106,"Brick")
        if f.fine:
            f.box(x,-5.75,10.88,.16,.135,.69,"Brick")
            f.box(x,-5.75,11.23,.54,.139,.14,"Brick")
    return f


def church(f, domes=5):
    if domes not in (1, 3, 5):
        raise ValueError("A church must have one, three or five domes")
    part(f, "Sanctuary")
    f.box(0, 0, 0, 11.59, 11.59, .66, "Stone")
    f.box(0, 0, .64, 11, 11, 10.04, "Lime")
    for z, ext, h, mat in ((.66,.48,.26,"Brick"), (1,.55,.18,"Lime"),
                           (4.11,.38,.16,"Brick"), (9.67,.31,.16,"Brick"),
                           (9.96,.56,.27,"Lime"), (10.36,.74,.34,"Lime")):
        f.box(0, 0, z, 11+ext, 11+ext, h, mat)
    for x in (-5.35,-1.81,1.81,5.35):
        for s in (-1,1):
            f.box(x, s*5.52, .9, .39, .39, 9.24, "Lime")
            f.box(s*5.52, x, .9, .39, .39, 9.24, "Lime")
            if f.fine:
                for z in (1, 9.34):
                    f.box(x, s*5.6, z, .62, .51, .33, "Brick")
                    f.box(s*5.6, x, z, .51, .62, .33, "Brick")
    rear = Frame(f.lod)
    for x in (-3.61, 0, 3.61):
        arched_light(f, x, -5.5, 6.29, 1.06, 2.45)
        arched_light(f, 5.5, x, 5.91, 1.04, 2.87, True)
        arched_light(rear, 5.5, x, 5.91, 1.04, 2.87, True)
        arched_light(rear, x, -5.5, 7.61, .73, 1.59)
        arched_light(rear, x, -6.9, 2.47, .61, 1.78)
        if x:
            arched_light(f, x, -5.5, 1.65, .71, 1.63)
        lathe(f, x, 5.26, [(.35,1.68),(6.16,1.68)], "Lime", 16 if f.fine else 8)
        lathe(f, x, 5.26, [(6.16,1.88),(7.53,.39)], "Verdigris", 16 if f.fine else 8)
        if f.fine:
            for z in (.6,5.75):
                lathe(f,x,5.26,[(z,1.76),(z+.18,1.76)],"Brick",16)
    place(f,rear,"Apse and north lights",(0,0),2)
    part(f, "Entry")
    f.box(0,-6.64,0,4.87,2.38,4.34,"Lime")
    f.opening(0, -7.83, .76, 1.78, 2.75, door=True)
    f.steps(0, -8.13, .76, 2.52, 1.19)
    f.gable(0,-6.67,4.33,4.91,2.34,1.28,.27,"Verdigris")
    part(f, "Domes")
    f.box(0, 0, 10.66, 11.91, 11.91, .21, "Verdigris")
    row = gable_row(f.lod)
    for i in range(4):
        place(f,row,f"Zakomary {i}",(0,0),i)
    f.solid([(-5.46,-5.46,10.83),(5.46,-5.46,10.83),(5.46,5.46,10.83),(-5.46,5.46,10.83)],
            [(-1.77,-1.77,12.41),(1.77,-1.77,12.41),(1.77,1.77,12.41),(-1.77,1.77,12.41)],
            "Verdigris")
    crowns = [(0, 0, 2.19, 5.49)]
    crowns += [(s*3.54,t*3.54,1.29,3.54) for s in (-1,1) for t in (-1,1)
               if domes == 5 or (domes == 3 and s == t)]
    for x,y,r,h in crowns:
        n = 24 if f.fine else 8
        a = r*.72
        lathe(f,x,y,[(10.80,a),(10.96+h,a)],"Lime",n)
        if f.fine:
            for i in range(8):
                t = i*tau/8
                f.beam((x+a*cos(t), y+a*sin(t), 12.73 if x==0 else 12.08),
                       (x+a*cos(t), y+a*sin(t), 10.47+h), .17*r, .075, "Mica")
            for z in (12.41 if x==0 else 11.85,10.53+h):
                lathe(f,x,y,[(z,a*1.11),(z+.18,a*1.11)],"Brick",n)
        crown(f,x,y,10.93+h,r,metal=x==0)


def belfry(f):
    part(f, "Lower tower")
    f.box(0,0,0,6.35,6.35,.61,"Stone")
    f.box(0,0,.59,5.91,5.91,7.36,"Brick")
    f.opening(0,-2.96,.14,1.52,2.52,ornate=True,door=True)
    for s in (-1,1):
        for t in (-1,1):
            f.box(s*2.85,t*2.85,.61,.52,.52,7.55,"Lime")
        arched_light(f,2.96,1.1*s,3.98,.63,1.85,True)
    arched_light(f,0,-2.96,4.14,.91,1.96)
    rear = Frame(f.lod)
    arched_light(rear,0,-2.96,4.14,.91,1.96)
    for x in (-1.1,1.1):
        arched_light(rear,2.96,x,3.98,.63,1.85,True)
    place(f,rear,"Upper lights",(0,0),2)
    for z in (.62,3.41,7.47,7.91):
        f.box(0,0,z,6.41,6.41,.29,"Lime")
    lathe(f,0,0,[(8.17,4.25),(8.87,3.13)],"Verdigris",8)
    lathe(f,0,0,[(8.78,3.04),(12.64,3.04)],"Lime",8)
    for z in (8.83,11.86,12.31):
        lathe(f,0,0,[(z,3.31),(z+.24,3.31)],"Brick",8)
    for i in range(8):
        t = i*tau/8
        f.beam((2.81*cos(t),2.81*sin(t),9.44),
               (2.81*cos(t),2.81*sin(t),11.35),.52,.13,"Pitch")
    part(f, "Open ringing tier")
    for s in (-1,1):
        for t in (-1,1):
            f.box(2.16*s,2.16*t,12.52,.72,.72,4.29,"Lime")
            if f.fine:
                for z in (12.52,14.61):
                    f.box(2.16*s,2.16*t,z,.94,.94,.27,"Brick")
        for i in (0,1):
            unit = Frame(f.lod)
            arch(unit,0,2.16*s,14.77,3.6,.68,"Brick")
            place(f,unit,f"Arc {i} {s}",(0,0),i)
    f.box(0,0,16.84,5.48,5.48,.29,"Lime")
    f.box(0,0,16.31,4.39,.38,.38,"Pitch")
    lathe(f,0,0,[(13.15,1.08),(13.37,1.12),(13.95,.76),(15.26,.59),(15.64,.27)],
          "Iron",16 if f.fine else 8)
    f.box(0,0,15.59,.18,.18,.82,"Iron")
    if f.fine:
        lathe(f,0,0,[(13.21,1.12),(13.29,1.14)],"Brass")
        lathe(f,0,0,[(12.85,.08),(13,.18),(13.18,.09)],"Iron",8)
        for s in (-1,1):
            f.box(1.47*s,0,15.18,.09,.09,1.22,"Iron")
            lathe(f,1.47*s,0,[(14.31,.45),(14.41,.46),(15.26,.19)],"Iron",12)
    part(f,"Tent")
    f.spire(0,0,17.1,7.73,3.91,.54,8,"Verdigris",ribs=False)
    if f.fine:
        for i in range(8):
            t = (i+.5)*tau/8
            f.beam((3.91*cos(t),3.91*sin(t),17.1),(.54*cos(t),.54*sin(t),24.83),
                   .11,mat="Verdigris")
            for z, r in ((18.59,3.01),(20.49,2.24)):
                f.beam((r*cos(t-pi/8),r*sin(t-pi/8),z),
                       ((r-.27)*cos(t-pi/8),(r-.27)*sin(t-pi/8),z+.68),
                       .41,.21,"Pitch")
    crown(f,0,0,24.78,.91,True)


def wing(lod, count):
    f = Frame(lod)
    part(f,"Stores")
    length = count*3.8
    f.box(0,0,0,length,5.76,.29,"Stone")
    f.box(0,1,.28,length,3.66,3.96,"Brick")
    f.box(0,0,4.22,length+.14,5.67,.27,"Lime")
    for i in range(count+1):
        x = i*3.8-length/2
        f.box(x,-2.51,.28,.53,.61,4.03,"Lime")
        if f.fine:
            f.box(x,-2.51,2.24,.75,.73,.26,"Brick")
            f.box(x,-2.51,.27,.68,.71,.43,"Stone")
        if f.fine:
            f.box(x,2.86,.22,.33,.23,4.13,"Lime")
            f.box(x,2.91,3.92,.47,.29,.29,"Lime")
        if i<count:
            arch(f,x+1.9,-2.51,2.39,3.27,.6)
            f.opening(x+1.9,-.83,.3,1.55,2.35,door=True)
            f.opening(x+1.9,2.83,1.67,.74,.98,rear=True)
    part(f,"Roof")
    f.box(0,2.86,.22,length,.24,.21,"Stone")
    f.gable(0,0,4.47,length,5.65,2.42,.37,"SlateWood")
    return f


def court(f):
    place(f,wing(f.lod,7),"North",(0,11.21))
    for s in (-1,1):
        place(f,wing(f.lod,4),f"Side {s}",(s*10.65,0),-s)
        place(f,wing(f.lod,3),f"Front {s}",(s*8.15,-11.21),2)
    part(f,"Corners")
    for s in (-1,1):
        for t in (-1,1):
            f.box(10.65*s,8.01*t,0,5.66,.86,4.5,"Brick")
            f.box(10.65*s,8.01*t,4.44,6.12,.93,.21,"SlateWood")
    part(f,"Passage")
    for s in (-1,1):
        f.box(s*2.20,-11.21,0,.58,5.83,7.03,"Brick")
        arch(f,0,-11.21+2.56*s,3.93,3.82,.67)
    f.box(0,-11.21,6.12,4.97,5.82,1.54,"Brick")
    f.box(0,-11.21,7.49,5.38,6.17,.23,"Lime")
    f.gable(0,-11.21,7.69,5.11,5.91,2.89,.34,"Verdigris")
    for x in (-1.25,0,1.25):
        f.opening(x,-14.12,6.39,.53,.66,ornate=True)
    part(f,"Goods")
    for s in (-1,1):
        for y in (-2.4,1.29,4.83):
            f.box(s*6.14,y,0,1.94,1.19,1.12,"Bale")
            if f.fine:
                for t in (-1,1):
                    f.box(s*6.14+t*.51,y,0,.093,1.22,1.14,"Rope")
                barrel(f,s*4.62,y,0,1.22)


def office(f):
    part(f,"Chancery")
    f.wall(0,1.15,0,11.4,6.24,5.12)
    for x in (-4.65,-3.02,3.02,4.65):
        f.opening(x,-1.97,2.73,.78,1.19,ornate=True)
        f.opening(x,4.27,2.73,.78,1.19,rear=True)
        f.opening(x,-1.97,.61,.49,.42)
    for s in (-1,1):
        f.box(0,1.15+s*3.26,1.83,11.93,.19,.19,"Trim")
        for y in (-.39,1.15,2.69):
            f.opening(5.7*s,y,2.73,.78,1.19,s,True)
    f.gable(0,1.15,5.12,11.4,6.24,3.28,.73)
    part(f,"Vestibule")
    f.wall(0,-3.22,0,3.74,2.42,4.58)
    f.opening(0,-4.43,1.93,1.31,2.04,door=True)
    f.gable(0,-3.22,4.58,3.74,2.42,1.6,.43,"SlateWood")
    porch(f,0,-4.43,1.93,2.04,2.86)
    part(f,"Chimneys")
    for s in (-1,1):
        x = s*3.65
        f.box(x,1.94,6.64,.71,.69,2.31,"Brick")
        f.box(x,1.94,8.73,.84,.83,.18,"Lime")
        f.box(x,1.94,8.95,.47,.47,.025,"Pitch")
    part(f,"Waiting benches")
    for s in (-1,1):
        f.box(s*4,-2.79,.58,3.2,.51,.12,"Trim")
        for x in (2.68,5.32):
            f.box(s*x,-2.79,0,.18,.43,.58,"Oak")


def monastery(f):
    place(f,build("church",f.lod),"Temple",(2,6))
    place(f,build("belfry",f.lod),"Bells",(-10,-8))
    for s in (-1,1):
        block = Frame(f.lod)
        part(block,"Cells" if s<0 else "Refectory")
        block.wall(0,0,0,16,5.1,3.4)
        block.gable(0,0,3.4,16,5.1,2.44,.55)
        for i in range(-4,5):
            if i==0:
                block.opening(0,-2.55,.09,1.25,2.21,door=True)
            else:
                block.opening(i*1.72,-2.55,1.21,.65,.83)
        place(f,block,f"House {s}",(s*17,4),-s)
    part(f,"Well")
    lathe(f,10,-7,[(0,1.41),(.91,1.41)],"Stone",10)
    lathe(f,10,-7,[(.91,1.24),(.97,1.24)],"Pitch",10)
    for s in (-1,1):
        f.box(10+s*1.25,-7,.89,.17,.17,2.56,"Oak")
    f.box(10,-7,2.17,2.66,.25,.23,"Trim")
    f.gable(10,-7,3.41,3.31,2.42,1.18,.37,"Shake")
    part(f,"Enclosure")
    for s in (-1,1):
        for z,h,thick,mat in ((0,3.23,.86,"Lime"),(3.21,.24,1.12,"Brick"),(3.45,.21,1.22,"SlateWood")):
            f.box(s*22,0,z,thick,36,h,mat)
            f.box(s*12.18,-18,z,19.66,thick,h,mat)
            if s==1:
                f.box(0,18,z,44,thick,h,mat)
        for t in (-1,1):
            x,y = s*22,t*18
            lathe(f,x,y,[(0,2.34),(5.14,2.34)],"Lime",8)
            lathe(f,x,y,[(4.69,2.49),(5.21,2.49)],"Brick",8)
            f.spire(x,y,5.21,4.52,2.88,.18,8,"Verdigris",False)
            if f.fine:
                for i in range(8):
                    a = i*tau/8
                    f.beam((x+2.17*cos(a),y+2.17*sin(a),3.49),
                           (x+2.17*cos(a),y+2.17*sin(a),4.46),.37,.11,"Pitch")
                lathe(f,x,y,[(9.63,.18),(9.93,.31),(10.4,.043)],"Brass",8)
        f.box(s*2.35,-18,0,.62,2.19,7.2,"Brick")
    arch(f,0,-18,3.75,4.08,2.18)
    f.box(0,-18,6.08,5.34,2.19,1.13,"Brick")
    f.gable(0,-18,7.21,5.26,2.25,1.5,.36,"Verdigris")
    cross_finial(f,0,-18,8.69,1.64)


def build(name, lod=-1, winter=False, *, domes=5):
    f = Frame(lod)
    if name == "church":
        church(f, domes)
    else:
        if domes != 5:
            raise ValueError("Dome count applies only to churches")
        {"court": court, "office": office,
         "belfry": belfry, "monastery": monastery}[name](f)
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
        yaw, elevation = {"front": (24, 38 if args.scene in ("court", "monastery") else 25),
                          "back": (152, 32), "map": (-24, 53), "snow": (-24, 53)}[args.view]
        rgba = pixels(args.scene, args.size, lod, yaw, elevation, args.view == "snow")
        args.out.write_bytes(png(args.size, rgba))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
