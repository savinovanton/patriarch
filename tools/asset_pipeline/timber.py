"""Parametric joinery in metres. Z up, local grain runs along the first UV axis."""
from math import cos, sin, tau, sqrt
from random import Random


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(a, k):
    return tuple(x * k for x in a)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y*w-z*v, z*u-x*w, x*v-y*u


def unit(a):
    return mul(a, 1 / sqrt(dot(a, a)))


def lerp(a, b, t):
    return add(a, mul(sub(b, a), t))


def ring(x, y, z, r, n, turn=0):
    return [(x+r*cos(turn+i*tau/n), y+r*sin(turn+i*tau/n), z) for i in range(n)]


class Frame:
    def __init__(self, lod=-1):
        self.lod = lod
        self.fine = lod == -1
        self.near = lod < 1
        self.group = "Structure"
        self.parts = {}
        self.rng = Random(1703)
        self.weld = {}

    def face(self, mat, pts, grain=None):
        pts = list(pts)
        n = unit(cross(sub(pts[1], pts[0]), sub(pts[2], pts[0])))
        u = grain if grain is not None else sub(pts[1], pts[0])
        v = unit(cross(n, u))
        u = cross(v, n)
        off = self.rng.random() * 20
        uv = [(off + dot(a, u), dot(a, v)) for a in pts]
        verts, faces = self.parts.setdefault(self.group, ([], []))
        ids = []
        for p in pts:
            key = tuple(p)
            if key not in self.weld:
                self.weld[key] = len(verts)
                verts.append(p)
            ids.append(self.weld[key])
        faces.append((mat, ids, uv, n))

    def solid(self, bottom, top, mat, ends=None, axis=None, cap=True):
        self.weld = {}
        if self.fine or cap:
            self.face(ends or mat, reversed(bottom))
            self.face(ends or mat, top)
        for i in range(len(top)):
            self.face(mat, (bottom[i-1], bottom[i], top[i], top[i-1]), axis)

    def beam(self, a, b, w, h=None, mat="Oak", sides=0, across=None):
        d = unit(sub(b, a))
        if across is None:
            across = (0, 0, 1) if abs(d[2]) < .99 else (0, 1, 0)
        u = unit(cross(across, d))
        v = cross(d, u)
        coords = ([(cos(tau*i/sides), sin(tau*i/sides)) for i in range(sides)]
                  if sides else [(-1,-1), (1,-1), (1,1), (-1,1)])
        offsets = [add(mul(u, .5*w*x), mul(v, .5*(h or w)*y)) for x,y in coords]
        self.solid([add(a, p) for p in offsets], [add(b, p) for p in offsets],
                   mat, "Cut" if sides and mat in ("Oak", "Pine", "Cedar") else mat, d)

    def box(self, x, y, z, w, d, h, m="Oak"):
        # z is the base. Choose the long axis for the grain.
        if h > max(w, d):
            self.beam((x,y,z), (x,y,z+h), w, d, m, across=(0,1,0))
        elif w >= d:
            self.beam((x-w/2,y,z+h/2), (x+w/2,y,z+h/2), d,h,m)
        else:
            self.beam((x,y-d/2,z+h/2), (x,y+d/2,z+h/2), w,h,m)

    def log(self, a, b, dia=.29, m=None):
        self.beam(a, b, dia, mat=m or self.rng.choice(["Pine","Oak","Oak","Cedar"]), sides=12)

    def wall(self, x, y, z, w, d, h, m="Oak"):
        if not self.fine:
            self.box(x,y,z,w,d,h,m)
            return
        count = round(h/.252)
        step = h/count
        for i in range(count):
            for sign in (-1,1):
                level = z + (i+.5)*step
                end = self.rng.uniform(.22,.31)
                yy, xx = y+sign*d/2, x+sign*w/2
                self.log((x-w/2-end,yy,level), (x+w/2+end,yy,level), step*1.14)
                level += step*.36
                self.log((xx,y-d/2-end,level), (xx,y+d/2+end,level), step*1.13)
        self.box(x,y,z,w-.10,d-.10,h,"Pitch")

    def gable(self, x, y, z, length, width, rise, e=.45, m="Shake"):
        # Ridge along X. Ends close with progressively shorter logs.
        half = width/2+e
        a, b = x-length/2-e, x+length/2+e
        for xx in (x-length/2,x+length/2):
            self.weld = {}
            tri = [(xx,y-half,z), (xx,y+half,z), (xx,y,z+rise)]
            self.face("Oak", tri if xx>x else tri[::-1])
            if self.fine:
                count = max(2, round(rise/.24))
                for i in range(count):
                    span = max(.035,half*(1-(i+1.04)/count))
                    level = z+rise*(i+.48)/count
                    self.log((xx,y-span,level),(xx,y+span,level),rise/count*1.12)
        for sign in (-1,1):
            yy = y+sign*half
            if not self.fine:
                self.weld = {}
                pts = [(a,yy,z),(b,yy,z),(b,y,z+rise),(a,y,z+rise)]
                self.face(m, pts if sign<0 else pts[::-1])
                continue
            count = round((b-a)/.235)
            step = (b-a)/count
            for i in range(count):
                xx = a+step*(i+.5)
                j = self.rng.uniform(-.035,.035)
                self.beam((xx,yy+sign*j,z-j*rise/half),(xx,y,z+rise),step-.009,.115,
                          self.rng.choice([m,m,"SlateWood"]) if m=="Shake" else m)
                if i%2 == 0:
                    self.beam((xx-step/2,yy,z+.073),(xx-step/2,y,z+rise+.073),.046,.055,m)
            self.log((a-.08,yy,z-.05),(b+.08,yy,z-.05),.19,"Pitch")
            for xx in (a-.049,b+.049):
                self.beam((xx,yy+sign*.20,z-.21),(xx,y,z+rise-.09),.095,.24,"Trim")
                for i in range(1,10):
                    t = i/11
                    self.box(xx,yy+(y-yy)*t,z+rise*t-.238,.10,.072,.10,"Trim")
        if self.fine:
            self.log((a-.23,y,z+rise+.04),(b+.23,y,z+rise+.04),.26,"Ridge")

    def spire(self, x, y, z, h, r, top, sides=8, mat="Shake", ribs=True):
        turn = tau/(2*sides)
        lo, hi = [ring(x,y,zz,rr,sides,turn) for zz,rr in [(z,r),(z+h,top)]]
        self.solid(lo,hi,mat,cap=False)
        if not self.fine and top < .5:
            self.face(mat,hi)
        if ribs and self.fine:
            for i in range(sides):
                self.beam(lo[i-1],lo[i],.105,.135,"Ridge")
        if self.fine and ribs:
            for i in range(sides):
                self.beam(lo[i],hi[i],.105,.115,"Ridge")
                count = max(2,round(r*tau/sides/.26))
                for k in range(1,count):
                    t = k/count
                    self.beam(lerp(lo[i-1],lo[i],t),lerp(hi[i-1],hi[i],t),.034,.046,mat)

    def opening(self, x,y,z, width=.74, height=.88, side=0, ornate=False, door=False, rear=False):
        if not self.fine:
            if self.near:
                sign = 1 if rear else -1
                def corner(dx, dz):
                    if side:
                        return x+side*.025,y+dx,z+dz
                    return x+dx,y+sign*.025,z+dz
                self.weld = {}
                rect = [corner(-width/2,0),corner(width/2,0),
                        corner(width/2,height),corner(-width/2,height)]
                self.face("Pitch",rect[::-1] if side<0 or rear else rect)
            return

        def board(dx, out, dz, w, d, h, m):
            if side:
                self.box(x+side*out,y+dx,z+dz,d,w,h,m)
            else:
                self.box(x+dx,y+out if rear else y-out,z+dz,w,d,h,m)

        frame = "Lime" if ornate else "Trim"
        board(0,.15,0,width+.14,.12,height+.12,"Pitch")
        board(0,.22,.07,width,.035,height,"Door" if door else "Mica")
        for s in (-1,1):
            board(s*(width/2+.035),.24,-.05,.10,.15,height+.24,frame)
        board(0,.25,-.03,width+.34,.23,.12,frame)
        board(0,.25,height+.10,width+.32,.19,.12,frame)
        if door:
            for k in range(6):
                board(width*((k+.5)/6-.5),.255,.08,width/6-.012,.048,height-.01,"Door")
            for v in (.25,.78):
                board(-width*.18,.29,v*height,width*.63,.034,.067,"Iron")
            board(width*.32,.32,height*.49,.075,.09,.11,"Iron")
        else:
            board(0,.255,.07,.045,.065,height,frame)
            for i in range(1,3 if ornate else 2):
                board(0,.255,.07+height*i/(3 if ornate else 2),width,.06,.044,frame)
        if ornate:
            board(0,.25,height+.22,width+.40,.23,.07,"Ochre")
            for k in range(-3,4):
                board(k*width/7,.26,height+.28,.08,.14,.08+.04*(3-abs(k)),frame)
            for sign in (-1,1):
                board(sign*(width/2+.032),.25,-.25,.071,.11,.21,"Ochre")

    def steps(self,x,y,h,w,run):
        if not self.fine:
            if self.near:
                self.beam((x,y-run,.04),(x,y,h),w,.16)
            return
        n = max(3,round(h/.19))
        for i in range(n):
            self.box(x,y-run*(1-(i+.5)/n),h*(i+1)/n-.09,w,run/n+.035,.09,"Trim")
        for s in (-1,1):
            xx = x+s*(w/2-.09)
            self.beam((xx,y-run,.03),(xx,y,h-.15),.14,.20)
            self.beam((xx,y-run,.84),(xx,y,h+.84),.11,.115,"Trim")
            for i in range(n+1):
                self.box(xx,y-run*(1-i/n),h*i/n,.085,.085,.86,"Oak")
