"""Six original agricultural studies, metres, Blender +Z up."""
import sys
from pathlib import Path
from math import cos, sin, tau, ceil, hypot
from random import Random

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from timber import Frame, lerp, ring
from farmstead import part, place

MODES = {"field":25, "hay":26, "floor":27, "kiln":28, "byre":29, "orchard":30}


def split(f, m, a, b, c, d):
    f.face(m, [a,b,c])
    f.face(m, [a,c,d])


def profile(f, x, y, z, rows, n, material, seed=0, rough=.035, peak=.013):
    rng = Random(seed)
    last = None
    f.weld = {}
    for h,w,d in rows:
        row = []
        for i in range(n):
            t = i*tau/n
            k = rng.uniform(1-rough,1+rough)
            row.append((x+w*cos(t)*k,y+d*sin(t)*k,z+h))
        if last:
            for i in range(n):
                split(f, material, last[i-1],last[i],row[i],row[i-1])
        last = row
    for i in range(n):
        f.face(material,[row[i-1],row[i],(x,y,z+h+peak)])


def fence(f, a, b, n=None):
    n = n or ceil(hypot(a[0]-b[0],a[1]-b[1])/2.46)
    for i in range(n+1):
        x,y = lerp(a,b,i/n)
        f.box(x,y,0,.136,.136,1.28+.058*sin(i*7.9),"Pitch")
    for h in (.4,.96):
        f.beam((*a,h),(*b,h),.09,.131,"Cedar")
    if f.fine:
        for i in range(0,n,3):
            f.beam((*lerp(a,b,i/n),.29),(*lerp(a,b,(i+1)/n),1.06),.086)


def field(f, winter):
    rng = Random(1703)
    part(f,"Strips")
    for j in range(4):
        x = (j-1.5)*5.47
        start = -6.86+rng.uniform(-.7,.3)
        end = 7+rng.uniform(-.35,.86)
        crop = ("Soil","Rye","Shoots","Stubble")[j]
        count = 26 if f.fine else 7
        for i in range(count):
            a,b = x-2.52+5.04*i/count,x-2.52+5.04*(i+1)/count
            h = (.11,.82,.39,.175)[j] if not winter else .135
            lo = max(.025,h-(.085 if f.fine else .057))
            mat = "Snow" if winter else crop
            p = (a,start,lo)
            q = (a+.28,end,lo)
            u = ((a+b)/2,start,h)
            v = ((a+b)/2+.28,end,h)
            f.face(mat,[p,u,v,q])
            f.face(mat,[u,(b,start,lo),(b+.28,end,lo),v])
            f.face(mat,[(a,start,0),(b,start,0),(b,start,lo),p])
            f.face(mat,[(b+.28,end,0),(a+.28,end,0),q,(b+.28,end,lo)])
            f.face(mat,[p,(b,start,lo),u])
            f.face(mat,[q,v,(b+.28,end,lo)])
        for s in (-1,1):
            a = x+s*2.52
            f.face(mat,[(a,start,0),(a+.28,end,0),(a+.28,end,lo),(a,start,lo)][::s])
        if not f.fine or winter or j==0:
            continue
        blades = Random(140+j)
        for i in range(4600 if j!=3 else 1100):
            t = blades.random()
            a = x+blades.uniform(-2.51,2.51)+.28*t
            b = start+(end-start)*t
            z = h+blades.uniform(.035,.24)+.036*sin(a*4+b*2)
            w = blades.uniform(.023,.059)
            m = "Straw" if j==1 and i%3==0 else crop
            f.face(m,[(a-w,b,h-.108),(a+w,b,h-.11),(a+.08,b+.067,z)])
    part(f,"Boundary")
    fence(f,(-11.4,8.52),(11.3,8.52))


def stack(f, x, y, s, winter, seed):
    rows = [(0,.87),(.58,1.07),(1.41,1.12),(2.28,.95),(3.24,.57),(3.91,.094)]
    if not f.fine:
        rows = [rows[i] for i in (0,2,4,5)]
    profile(f,x,y,0,[(h*s,r*s,1.07*r*s) for h,r in rows],
            18 if f.fine else 8,"Hay",seed,.068)
    f.box(x,y,0,.118,.123,4.27*s,"Pitch")
    if winter:
        profile(f,x,y,0,[(h*s+.057,r*1.09*s,r*1.18*s) for h,r in rows[-3:]],
                16 if f.fine else 8,"Snow",seed)
    if f.fine:
        rng = Random(seed+91)
        for i in range(530):
            j = rng.randrange(1,len(rows))
            h,r = lerp(rows[j-1],rows[j],rng.random())
            t = rng.random()*tau
            def pos(a,b,c):
                return (x+cos(t+a)*(r+b)*s,y+sin(t+a)*(r+b)*s*1.07,(h+c)*s)
            f.face("Straw" if i%4==0 else "Hay",
                   [pos(0,.034,0),pos(.052,.026,0),pos(.075,.115,-min(.31,h))])


def hay(f, winter):
    part(f,"Stacks")
    for i,(x,y,s) in enumerate(((-7,3,1),(-3.3,3.54,.88),(1,3.08,1.14),
                                 (6.2,2.52,.98),(4.1,-1.27,.83))):
        stack(f,x,y,s,winter,i)
    part(f,"Windrows")
    for i in range(4):
        length = 11 if i<2 else 17
        n = 17 if f.fine else 5
        for j in range(n):
            x = -8.97+length*(j+.5)/n
            y = -.49-i*1.61+.23*sin(x*.69+i)
            f.box(x,y,0,length/n+.015,.32+.1*cos(j),.13+.057*sin(j*4),
                  "Snow" if winter else "Hay")
    part(f,"Rails")
    fence(f,(-9.85,5.83),(9.94,5.83))


def sheaf(f,x,y,z,s=1):
    rows = [(0,.35),(.83,.13),(1.36,.34)]
    profile(f,x,y,z,[(h*s,r*s,r*s) for h,r in rows],10 if f.fine else 5,"Straw")
    if f.fine:
        f.spire(x,y,z+.76*s,.11*s,.186*s,.17*s,10,"Rope",False)
        for i in range(19):
            t = i*tau/19
            f.beam((x+.115*s*cos(t),y+.115*s*sin(t),z+.85*s),
                   (x+.34*s*cos(t),y+.34*s*sin(t),z+s*(1.42+.11*sin(i*7))),
                   .054*s,mat="Hay")


def roof(f,x,y,z,length,width,rise,e,mat="Shake"):
    f.gable(x,y,z,length,width,rise,e,mat)
    if f.fine:
        return
    # Match the grain of the detailed roof and retain the seams in map view.
    points, faces = f.parts[f.group]
    for i, (name, ids, uv, normal) in enumerate(faces):
        if name == mat and normal[2] > .44:
            faces[i] = name, ids, [(v,u) for u,v in uv], normal
    half = width/2+e
    n = round((length+2*e)/.5)
    for sign in (-1,1):
        for i in range(1,n):
            a = x+(length+2*e)*(i/n-.5)
            b = y+sign*half
            f.face("Ridge",[(a-.031,b,z+.019),(a+.031,b,z+.019),
                            (a+.031,y,z+rise+.019),(a-.031,y,z+rise+.019)][::-sign])


def floor(f,winter):
    part(f,"Threshing floor")
    f.box(0,1.3,0,13.43,7.3,.24,"Pitch")
    if f.fine:
        for i in range(52):
            f.box((i-25.5)*.258,1.3,.23,.252,7.32,.104,"Cedar" if i%4 else "Pine")
    else:
        f.box(0,1.3,.23,13.43,7.32,.104,"Cedar")
    for s in (-1,1):
        for x in (-6.45,-3.22,3.22,6.45):
            f.box(x,1.3+s*3.4,.33,.23,.23,3.98)
            if f.fine:
                f.beam((x,1.3+s*3.4,3.26),(x,1.3+s*2.52,4.11),.144)
                f.beam((x,1.3+s*3.4,3.27),(x-.87*(1 if x>0 else -1),1.3+s*3.4,4.11),.134)
        f.box(0,1.3+s*3.4,4,13.84,.22,.33,"Pitch")
        for i in range(11 if f.fine else 1):
            f.box(s*6.49,1.3,.34+i*.29,.14,6.81,.275 if f.fine else 3.14,"Cedar")
        f.box(s*4.87,4.69,.34,3.18,.16,3.64,"Pine")
    roof(f,0,1.3,4.31,13.22,7.02,3.28,.75,"Shake")
    f.beam((0,-2.36,.29),(0,-4.21,.04),4.12,.112,"Trim")
    part(f,"Sheaves")
    for s in (-1,1):
        for j in range(4):
            for i in range(3 if f.fine else 1):
                sheaf(f,s*(3.28+j*.78),-.98+i*.78,.34,1+.07*sin(j*4+i))
    stack(f,5.32,-4.33,.79,winter,71)
    stack(f,-5.17,-4.82,.73,winter,69)


def kiln(f,winter):
    part(f,"Drying chamber")
    f.box(0,1.25,0,5.13,4.98,1.61,"Stone")
    f.box(0,-1.27,.1,1.2,.19,.95,"Pitch")
    f.box(0,-1.34,1.05,1.61,.23,.18,"Oak")
    for i in range(6):
        x = (i-2.5)*.91
        f.box(x,1.25,1.57,.26,6.51,.3,"Pitch")
    f.wall(0,1.25,1.82,5.99,5.75,3.64)
    f.opening(0,-1.625,2.14,1.84,1.93,door=True)
    for s in (-1,1):
        for i in range(4):
            f.box(s*3.15,-.48+i*1.14,4.46,.064,.62,.22,"Pitch")
    roof(f,0,1.25,5.46,6.12,5.83,2.93,.72,"SlateWood")
    part(f,"Landing")
    f.box(0,-2.68,1.91,5.58,2.18,.24,"Cedar")
    for s in (-1,1):
        f.box(s*2.51,-3.5,0,.24,.24,4.47)
        f.beam((s*2.51,-3.5,3.83),(s*2.51,-2.54,4.54),.13)
        f.box(s*1.83,-3.51,2.91,1.38,.13,.14,"Trim")
        f.box(s*1.19,-3.51,2.14,.11,.13,.79)
        sheaf(f,s*1.87,-2.47,2.15,.88)
    f.box(0,-3.51,4.39,5.68,.22,.2)
    n = 27 if f.fine else 1
    for j in range(n):
        x = (j-(n-1)*.5)*6.12/n
        f.beam((x,-1.67,5.14),(x,-4.18,4.49),6.08/n,.13,"Shake")
    # The stair silhouette is visible even from the map angle.
    stairs = Frame(-1)
    stairs.steps(0,-3.77,2.15,1.99,2.87)
    place(f,stairs,"Stairs",(0,0))
    for i in range(5 if f.fine else 1):
        f.box(3.88,1.46,i*.18,1.13,3.65,.17 if f.fine else .89,"Cedar")


def cow(lod,coat):
    f = Frame(lod)
    part(f,"Cattle")
    # Sections along the spine, then neck, poll and muzzle.
    sections = [(-.93,.95,.18,.23),(-.74,.94,.33,.35),(-.16,.89,.34,.43),
                (.44,.96,.29,.37),(.64,1.07,.23,.28),(.86,1.18,.17,.22),
                (1.05,1.16,.19,.21),(1.29,.975,.14,.12),(1.39,.94,.118,.098)]
    if not f.fine:
        sections = [sections[i] for i in (0,1,3,5,6,8)]
    n = 12 if f.fine else 5
    previous = None
    for index,(x,z,w,h) in enumerate(sections):
        row = [(x,w*cos(i*tau/n),z+h*sin(i*tau/n)) for i in range(n)]
        if previous:
            for i in range(n):
                split(f,coat if index!=len(sections)-1 else "Cream",
                      previous[i-1],previous[i],row[i],row[i-1])
        else:
            f.face(coat,row[::-1])
        previous = row
    f.face("Pitch",row)
    for s in (-1,1):
        for x in (-.68,.44):
            y = s*.197
            k = .087*s
            joint = (x+k*.47,y,.43)
            f.beam((x,y,.92),joint,.17,.19,coat)
            f.beam(joint,(x+k,y,.06 if f.fine else .006),.078,.097,coat)
            if f.fine:
                f.box(x+k+.02,y,0,.13,.13,.093,"Pitch")
        f.beam((.96,s*.129,1.28),(.91,s*.341,1.32),.127,.057,coat)
        if f.fine:
            f.box(1.088,s*.16,1.18,.055,.036,.044,"Pitch")
    f.beam((-.87,0,1.09),(-1.01,.087,.33),.047,mat=coat)
    if f.fine:
        f.beam((-1.01,.087,.33),(-.98,.11,.19),.08,mat="Pitch")
    return f


def byre(f,winter):
    part(f,"Cattle shed")
    f.wall(0,4.84,0,13.4,4.84,3.15)
    for x in (-4.61,0,4.61):
        f.opening(x,2.42,.09,2.16,2.34,door=True)
        for s in (-1,1):
            f.beam((x+s*.91,2.074,.34),(x-s*.91,2.074,2.24),.108,mat="Oak")
    roof(f,0,4.84,3.15,13.46,4.84,2.45,.62)
    part(f,"Pen")
    for s in (-1,1):
        fence(f,(s*7.26,-5.83),(s*7.26,2.3))
        fence(f,(s*7.26,-5.83),(s*1.52,-5.83))
    f.box(-5.65,-2.11,0,1.07,3.86,.57,"Cedar")
    f.box(-5.65,-2.11,.57,.88,3.69,.026,"Mica")
    stack(f,5.51,-3.91,.73,winter,18)
    if not winter:
        for i,(x,y,turn,skin) in enumerate(((-2.01,-2.93,2,"Hide"),(2.63,-1.36,-1,"Cream"),
                                             (-3.81,.46,0,"Oak"))):
            place(f,cow(f.lod,skin),f"Cow {i}",(x,y),turn)


def branch(f, base, tip, width, material):
    if f.fine:
        f.beam(base,tip,width,mat=material)
    else:
        # Keep every fork in winter without sending six faces per twig.
        points = ring(*base,width*.86,3)
        for i in range(3):
            f.face(material,[points[i-1],points[i],tip])


def orchard(f,winter):
    part(f,"Fence")
    for s in (-1,1):
        fence(f,(s*10.54,-8.13),(s*10.54,8.13))
        fence(f,(s*10.52,-8.13),(s*1.41,-8.13))
    fence(f,(-10.52,8.13),(10.52,8.13))
    rng = Random(1703)
    for i in range(12):
        x = (-7.92,-3.46,3.46,7.92)[i%4]+rng.uniform(-.31,.31)
        y = (i//4-1)*5.13+rng.uniform(-.38,.38)
        s = rng.uniform(.87,1.14)
        part(f,f"Tree {i}")
        root = (x,y,0)
        joint = (x+.14*s,y+.04,1.21*s)
        f.beam(root,joint,.25*s,mat="Oak",sides=7 if f.fine else 0)
        for j in range(5):
            a = tau*j/5+i*1.71
            tip = (x+s*1.06*cos(a),y+s*1.06*sin(a),rng.uniform(2.15,2.88)*s)
            if f.fine or winter:
                branch(f,joint,tip,.128*s,"Cedar")
                for t in (-1,1):
                    b = a+t*.91
                    end = (tip[0]+s*.67*cos(b),tip[1]+s*.67*sin(b),tip[2]+s*.64)
                    branch(f,lerp(joint,tip,.73),end,.056,"Oak")
                    if f.fine:
                        for k in (-1,1):
                            v = b+k*1.11
                            dst = (end[0]+s*.47*cos(v),end[1]+s*.47*sin(v),end[2]+.45*s)
                            f.beam(lerp(lerp(joint,tip,.73),end,.61),dst,.027,mat="Cedar")
            if not winter and f.fine:
                crown(f,tip,s,i*39+j)
        if not winter and not f.fine:
            for j in range(4):
                t = i*1.71+tau*j/4
                a,b = x+.87*s*cos(t),y+.87*s*sin(t)
                z = s*(2.58+.29*sin(t*4.77))
                branch(f,joint,(a,b,z),.126*s,"Oak")
                mat = ("DeepLeaf","Leaf","Sunleaf","Leaf")[(i+j)%4]
                profile(f,a,b,z,[(-1.19*s,.64*s,.69*s),(.12*s,1.4*s,1.31*s)],
                        5,mat,31*i+j,.21,peak=1.11*s)


def crown(f,tip,s,seed):
    rng = Random(seed)
    x,y,z = tip
    for j in range(4):
        t = 1.77*j+seed
        a,b = x+.55*s*cos(t),y+.51*s*sin(t)
        h = z+s*rng.uniform(-.47,.54)
        w = rng.uniform(.65,.94)*s
        mat = rng.choice(["Leaf","DeepLeaf","Leaf","Sunleaf"])
        profile(f,a,b,h,[(h0*w,r*w,r*w) for h0,r in
                ((-.74,.41),(-.08,1.06),(.58,.8),(.96,.27))],7,mat,seed+j,.19)
        for k in range(88):
            theta = rng.uniform(0,tau)
            u = rng.uniform(-.76,.94)
            r = (1-u*u)**.5*rng.uniform(.85,1.21)
            px,py,pz = a+w*r*cos(theta),b+w*r*sin(theta),h+w*u
            color = rng.choice([mat,"Sunleaf","Leaf"])
            f.face(color,[(px-.102,py+.061,pz),(px+.115,py-.07,pz+.05),
                          (px+.041,py+.086,pz+.176)])
            if k%29==0 and u<.39:
                profile(f,px,py,pz,[(-.07,.043,.043),(0,.078,.078),(.073,.035,.035)],
                        5,"Apple",seed)


def build(name, lod=-1, winter=False):
    f = Frame(lod)
    {"field":field, "hay":hay, "floor":floor, "kiln":kiln,
     "byre":byre, "orchard":orchard}[name](f,winter)
    if winter:
        # Match the stand's roof coverage in Blender and the separate winter table.
        for _, faces in f.parts.values():
            for i, (mat, ids, uv, normal) in enumerate(faces):
                if normal[2] > .44 and mat in ("Shake", "SlateWood", "Ridge", "Trim"):
                    faces[i] = ("Snow", ids, uv, normal)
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
        yaw, elevation = {"front": (24, 39 if args.scene in ("field", "orchard", "hay") else 28),
                          "back": (152, 32), "map": (-24, 53), "snow": (-24, 53)}[args.view]
        rgba = pixels(args.scene, args.size, lod, yaw, elevation, args.view == "snow")
        args.out.write_bytes(png(args.size, rgba))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
