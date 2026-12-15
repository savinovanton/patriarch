"""Petrovian production sites. Original studies, metres, +Z up."""
import sys
from pathlib import Path
from math import sin, pi

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from timber import Frame, lerp
from farmstead import part, barrel
from crossing import bank, wheel

MODES = {"yard": 20, "sawmill": 21, "salt": 22, "cloth": 23, "brick": 24}
RIVER = {"yard", "sawmill"}


def pile(f, x, y, z, length, logs=False):
    if not f.fine:
        f.box(x, y, z, length, 1.53, 1.09, "Pine" if logs else "Trim")
        return
    if logs:
        for i in range(4):
            for j in range(6-i):
                a = y+(j-(5-i)/2)*.3
                h = z+.15+i*.263
                f.log((x-length/2+f.rng.uniform(-.17,.17), a, h),
                      (x+length/2+f.rng.uniform(-.14,.14), a, h), .307)
    else:
        for i in range(7):
            f.box(x+f.rng.uniform(-.075,.075), y, z+i*.16, length, 1.48, .135,
                  f.rng.choice(["Trim","Pine","Cedar"]))
            if i<6:
                for s in (-1,1):
                    f.box(x+s*.36*length, y, z+i*.16+.135, .09, 1.48, .025)


def awning(f, x, y, z, length, width, h, mat="Shake"):
    for i in range(5):
        a = x+length*(i*.25-.5)
        for s in (-1,1):
            b = y+s*width*.5
            f.box(a,b,z,.21,.21,h,"Cedar")
            if f.fine and i!=2:
                f.beam((a,b,z+h-1.09),(a,b-s*.88,z+h-.21),.139)
        f.box(a,y,z+h-.23,.22,width+.41,.22,"Pitch")
    for s in (-1,1):
        f.box(x,y+s*width*.5,z+h-.31,length+.36,.22,.31)
    f.gable(x,y,z+h,length,width,width*.38,.59,mat)


def yard(f):
    part(f,"Slipway")
    def base(x):
        return 1.78-.04*x
    for s in (-1,1):
        f.beam((-13,s*.82,base(-13)),(12,s*.82,base(12)),.34,.32,"Pitch")
    for x in range(-12,13,2):
        f.box(x,0,base(x)-.43,.31,5.25,.31)
        for s in (-1,1):
            start = -.77 if x>=4 else 1.11
            f.box(x,s*1.52,start,.34,.34,base(x)-.39-start,"Oak")
    part(f,"Keel and frames")
    f.beam((-12,0,base(-12)+.26),(8,0,base(8)+.26),.37,.37,"Oak")
    def station(t):
        x = -2+10*t
        width = 3.34*(1-.91*abs(t)**3)
        z = base(x)+.4
        return [(x+dx*t, width*w, z+h+abs(t)**4*rise)
                for dx,w,h,rise in ((0,0,0,0),(.21,.59,.65,.42),
                                    (.52,.92,1.9,.85),(.91,1,3.55,1.11))]
    for s in (-1,1):
        last = None
        count = 20 if f.fine else 10
        for i in range(count+1):
            path = [(x,s*y,z) for x,y,z in station(i*2/count-1)]
            for a,b in zip(path,path[1:]):
                f.beam(a,b,.22,.24,"Trim")
            if last:
                f.beam(last[-1],path[-1],.21,.23,"Pitch")
                for k in (0,1):
                    steps = 4 if f.fine else 1
                    for j in range(steps):
                        def edge(p, t):
                            a,b,c = lerp(p[k],p[k+1],t)
                            return (a,b+s*.115,c)
                        lo,hi = j/steps,(j+.987)/steps
                        a,b,c,d = edge(last,lo),edge(path,lo),edge(path,hi),edge(last,hi)
                        mat = "Cedar" if j%2 else "Oak"
                        f.face(mat,[a,b,c][:: -s])
                        f.face(mat,[a,c,d][:: -s])
            last = path
    for s in (-1,1):
        end = station(s)
        f.beam(end[0],(end[-1][0],0,end[-1][2]+.3),.47,.69,"Pitch")
    part(f,"Staging")
    for side in (-1,1):
        for x in (-8,-4,0,4):
            y = side*4.12
            low = 1.1 if x<4 else -.84
            f.box(x,y,low,.18,.18,4.59-low)
            f.beam((x,y,1.53),(x,side*2.85,3.96),.17)
        f.box(-2,side*4.12,4.5,12.77,.72,.13,"Cedar")
    for x in (-7.5,1.5):
        for s in (-1,1):
            f.beam((x,4.76*s,1.14),(x,3.42*s,9.76),.24)
            if f.fine:
                f.beam((x,3.55*s,8.35),(x,2.24*s,9.55),.18)
        f.box(x,0,9.54,.35,8.28,.32,"Pitch")
        f.box(x,0,7.19,.079,.079,2.6,"Rope")
        f.box(x,0,6.83,.24,.31,.41,"Iron")
    part(f,"Wood store")
    awning(f,-6.8,8.1,1.14,10.43,3.65,3.55)
    pile(f,-6.78,8.14,1.14,9.54)
    pile(f,-7.77,-7.22,1.14,7.97,True)


def sawmill(f):
    part(f,"Mill floor")
    f.box(-2.87,0,1.12,12.44,6.25,1.16,"Stone")
    if f.fine:
        for i in range(46):
            f.box(-8.98+i*.274,0,2.24,.269,6.61,.14,"Cedar" if i%3 else "Oak")
    else:
        f.box(-2.82,0,2.24,12.61,6.61,.14,"Cedar")
    awning(f,-2.86,0,2.38,12.12,5.96,4.18,"SlateWood")
    part(f,"Saw frame")
    for s in (-1,1):
        f.box(-.25,s*1.09,2.38,.29,.26,3.84,"Pitch")
        f.box(-2.41,s*.61,2.79,11.1,.14,.29,"Trim")
        f.box(-.25,s*.66,2.54,.13,.14,3.08,"Cedar")
    for x in range(-7,4,2):
        f.box(x,0,2.38,.19,1.69,.49)
    for z in (2.53,5.5):
        f.box(-.25,0,z,.23,1.61,.22,"Cedar")
    f.box(-.25,0,3.76,.14,.064,1.79,"Iron")
    f.beam((-7.77,0,3.41),(2.65,0,3.41),.73,mat="Cedar",sides=14 if f.fine else 6)
    wheel(f)
    part(f,"Yard")
    for i in range(5):
        f.box(-1.3,-3.52-i*.31,1.14,2.1,.32,1.04-i*.21,"Trim")
    pile(f,-6.66,-5.7,1.14,6,True)
    pile(f,-6.66,-7.93,1.14,6)
    pile(f,-5.61,5.2,1.14,8,True)
    f.box(3.38,0,1.14,.32,5.92,1.21,"Pitch")
    f.box(-.25,0,5.86,.34,2.56,.22,"Oak")
    for i in range(5):
        f.box(-2.87,3.02,2.48+i*.34,12.12,.12,.31,"Pine")


def taper(f,x,y,z,w,d,h,top,mat):
    def row(a,b,c):
        return [(x+u*a*.5,y+v*b*.5,c) for u,v in ((-1,-1),(1,-1),(1,1),(-1,1))]
    f.solid(row(w,d,z),row(w*top,d*top,z+h),mat)


def salt(f):
    part(f,"Pan house")
    f.wall(-3,1,0,10.94,7.36,3.75)
    for x in (-6.35,.35):
        f.opening(x,-2.68,.06,1.74,2.54,door=True)
    for x in (-4.2,-2.99,-1.78):
        f.box(x,-2.87,.36,.91,.16,.94,"Brick")
        f.box(x,-2.97,.41,.62,.06,.65,"Pitch")
    # Four roof slopes around the raised steam vent.
    rim = [(-9.24,-3.46,3.79),(3.24,-3.46,3.79),(3.24,5.46,3.79),(-9.24,5.46,3.79)]
    top = [(-5.3,.24,6.53),(-.7,.24,6.53),(-.7,1.76,6.53),(-5.3,1.76,6.53)]
    for i in range(4):
        a,b,c,d = rim[i-1],rim[i],top[i],top[i-1]
        f.face("Shake",[a,b,c,d])
        f.beam(a,b,.19,.19,"Ridge")
        f.beam(b,c,.19,.21,"Ridge")
        if f.fine:
            count = 47 if i%2 else 34
            for j in range(1,count):
                t = j/count
                f.beam(lerp(a,b,t),lerp(d,c,t),.045,.051,"Shake")
    part(f,"Steam vent")
    f.box(-3,1,6.47,4.62,1.55,1.16,"Pitch")
    for s in (-1,1):
        for i in range(7):
            f.box(-5.22+i*.74,1+s*.81,6.49,.13,.15,1.22,"Trim")
    f.gable(-3,1,7.59,4.79,1.65,.86,.38,"SlateWood")
    part(f,"Brine tower")
    f.wall(7.5,2.72,0,4.32,4.23,7.71)
    f.opening(7.5,.605,.08,1.26,2,door=True)
    f.box(7.5,2.72,7.68,5.28,5.19,.25,"Pitch")
    for s in (-1,1):
        for t in (-1,1):
            f.box(7.5+s*2.18,2.72+t*2.15,7.86,.23,.23,2.15,"Oak")
            if f.fine:
                f.beam((7.5+s*2.18,2.72+t*2.15,8.91),
                       (7.5+s*1.28,2.72+t*2.15,9.86),.14)
    f.gable(7.5,2.72,9.94,4.71,4.52,2.39,.58)
    f.box(7.5,2.72,7.94,.27,.27,2.1,"Rope")
    part(f,"Trough")
    f.box(4.18,-2.61,0,2.44,5.41,.4,"Pitch")
    f.box(4.18,-2.61,.39,2.32,5.31,1.62,"Cedar")
    f.box(4.18,-2.61,2.01,2.09,5.06,.04,"Pitch")
    for x in (3.09,5.27):
        for i in range(4):
            f.box(x,-5.17+i*1.72,.24,.21,.23,1.89,"Oak")
    for s in (-1,1):
        f.beam((5.38,1.68+s*.18,5.38),(4.18,1.68+s*.18,5.04),.13,.32,"Trim")
        f.beam((4.18+s*.18,1.68,5.04),(4.18+s*.18,-2.41,3.11),.13,.32,"Trim")
    f.box(4.18,1.68,0,.29,.41,4.96,"Oak")
    f.box(4.18,-.21,2.03,.22,.21,2.05,"Oak")
    f.beam((3.14,-1.76,1.72),(2.43,-1.76,1.64),.25,.25,"Trim")
    if f.fine:
        for i in range(4):
            f.box(4.18,-4.88+i*.41,2.05,2.41,.4,.11,"Trim")
    pile(f,-4.73,-6.06,0,5.46,True)


def cloth(f):
    part(f,"Weaving hall")
    f.box(0,3.77,0,20.56,6.41,.51,"Stone")
    f.box(0,3.77,.5,20,6.06,5.48,"Brick")
    for z in (.52,3.06,5.78):
        f.box(0,3.77,z,20.44,6.49,.21,"Lime")
    for i in range(-5,6):
        x = i*1.79
        for z in (1.14,3.77):
            if i or z>3:
                f.opening(x,.74,z,.79,1.36,ornate=True)
            f.opening(x,6.8,z,.79,1.36,rear=True)
    for s in (-1,1):
        for t in (-1,1):
            for z in (1.14,3.77):
                f.opening(10*s,3.77+t*1.46,z,.79,1.36,s,True)
            f.box(s*9.88,3.77+t*2.89,.49,.42,.48,5.43,"Lime")
    f.opening(0,.74,.39,1.45,2.27,door=True)
    f.box(0,.05,0,2.06,1.17,.4,"Stone")
    f.box(0,-.7,0,2.19,.44,.2,"Stone")
    f.gable(0,3.77,6,20.27,6.33,3.29,.55,"Verdigris")
    for x in (-7.16,7.16):
        f.box(x,4.87,7.6,.81,.81,2.31,"Brick")
        f.box(x,4.87,9.66,.97,.97,.19,"Lime")
        f.box(x,4.87,9.9,.54,.54,.05,"Pitch")
    part(f,"Drying frames")
    for s in (-1,1):
        for j in range(2):
            x = s*5.77
            y = -3.1-j*3.4
            f.box(x,y,2.55,7.22,.13,.14,"Cedar")
            for t in (-1,1):
                f.box(x+t*3.41,y,0,.15,.15,2.89)
                if f.fine:
                    f.beam((x+t*3.41,y-.81,0),(x+t*3.41,y,1.41),.101)
            for i in range(4):
                a = x+(i-1.5)*1.61
                mat = ("Canvas","Ochre","Verdigris","Bale")[(i+j+s)%4]
                count = 10 if f.fine else 2
                def sample(k,top):
                    t = k/count
                    fold = .061*sin(6*pi*t)
                    return (a+1.47*(t-.5),y-.107+fold if top else y-.43+fold*2,
                            2.67-.12*sin(pi*t) if top else .42+.13*sin(pi*t)+fold)
                for k in range(count):
                    p,q,r,u = sample(k,False),sample(k+1,False),sample(k+1,True),sample(k,True)
                    f.face(mat,[p,q,r])
                    f.face(mat,[p,r,u])
                if f.fine:
                    f.box(a,y+.13,2.04,1.47,.05,.61,mat)


def brick(f):
    part(f,"Kiln")
    f.box(-3.85,1.09,0,8.77,7.44,.38,"Stone")
    taper(f,-3.85,1.09,.37,8.52,7.26,3.51,.94,"Brick")
    for i in range(4):
        x = -6.93+i*2.05
        f.box(x,-2.56,.35,1.34,.42,1.44,"Ochre")
        f.box(x,-2.79,.38,1.06,.08,1.12,"Pitch")
        f.box(x,-2.66,1.74,1.52,.46,.21,"Trim")
        if f.fine:
            for j in range(6):
                f.box(x-.61+j*.24,-2.93,1.53,.21,.23,.27,"Brick")
        for j in range(3):
            f.box(x, j*2.07-1,3.87,.51,.51,.22,"Pitch")
    part(f,"Kiln shelter")
    awning(f,-3.85,1.09,0,9.44,8.23,5.89,"SlateWood")
    part(f,"Drying shed")
    awning(f,6.11,1.05,0,7.42,5.31,3.36)
    for y in (-.81,1.36):
        f.box(6.11,y,0,6.73,1.19,1.44,"Cedar")
        for z in (.42,.87,1.31):
            f.box(6.11,y,z,6.91,1.33,.16,"Bale")
    for s in (-1,1):
        for z in (.61,2.57):
            f.box(-3.85+s*4.29,1.09,z,.21,7.31,.24,"Pitch")
        for y in (-2.35,.02,2.34,4.54):
            f.beam((-3.85+s*4.33,y,.24),(-3.85+s*4.08,y,3.91),.22,.19)
    part(f,"Fired stock")
    for x in (3.15,6.17,9.19):
        for j in range(6 if f.fine else 1):
            if f.fine:
                for i in range(6):
                    f.box(x+(i-2.5)*.381,-4.06,j*.189,.369,1.28,.177,
                          f.rng.choice(["Brick","Brick","Ochre"]))
            else:
                f.box(x,-4.06,0,2.28,1.28,1.12,"Brick")
    pile(f,-4.23,-6.11,0,6.86,True)


def build(name, lod=-1, winter=False):
    f = Frame(lod)
    {"yard":yard, "sawmill":sawmill, "salt":salt, "cloth":cloth, "brick":brick}[name](f)
    if name in RIVER:
        bank(f,False,winter)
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
        yaw, elevation = {"front": (49 if args.scene == "sawmill" else 23, 31),
                          "back": (152, 32), "map": (-24, 53), "snow": (-24, 53)}[args.view]
        rgba = pixels(args.scene, args.size, lod, yaw, elevation, args.view == "snow")
        args.out.write_bytes(png(args.size, rgba))
    else:
        parser.error("Choose .png or .blend")


if __name__ == "__main__":
    main()
