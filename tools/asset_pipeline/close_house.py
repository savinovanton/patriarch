"""An intermediate timber house for the close-view experiment, dimensions in metres."""
from math import cos, sin, tau

from models import izba
from timber import Frame, add, lerp, mul, ring


class House(Frame):
    def __init__(self):
        super().__init__(0)
        izba(self)

    def wall(self, x, y, z, w, d, h, m="Oak"):
        self.map_box(x, y, z, w, d, h, "Pitch", False)
        rows = round((h-.18)/.25)
        step = (h-.18)/rows
        for sign in (-1, 1):
            for side in (True, False):
                normal = (sign, 0, 0) if side else (0, sign, 0)
                tangent = (0, sign, 0) if side else (-sign, 0, 0)
                radius, half = (w/2, d/2) if side else (d/2, w/2)

                def point(u, v, height):
                    return add((x, y, height), add(mul(tangent, u), mul(normal, radius+v)))

                self.face("Stone", [point(u, .075, level) for u, level in
                                    ((-half, z), (half, z), (half, .26), (-half, .26))])
                for i in range(rows):
                    level = z+.18+step*(i+.48+(.30 if side else 0))
                    length = half+self.rng.uniform(.22, .31)
                    color = self.rng.choice(["Oak", "Pine", "Cedar", "Oak"])
                    # Three strips form the exposed round face of a log.
                    profile = [(-.51, .045), (-.22, .134), (.22, .134), (.51, .045)]
                    for (low, a), (high, b) in zip(profile, profile[1:]):
                        self.face(color, [point(u, v, level+dz*step) for u, v, dz in
                                         ((-length, a, low), (length, a, low),
                                          (length, b, high), (-length, b, high))])
                    for end in (-length, length):
                        # Only the protruding ends expose the inner half of each log.
                        edge = half if end > 0 else -half
                        self.face("Cut", [point(end, .139*cos(k*tau/6), level+.139*sin(k*tau/6))
                                          for k in range(6)])
                        self.face(color, [point(u, v, level+dz) for u, v, dz in
                                         ((edge, -.07, .12), (end, -.07, .12),
                                          (end, .07, .12), (edge, .07, .12))])
                        self.face(color, [point(u, -.08, level+dz) for u, dz in
                                         ((edge, -.12), (end, -.12), (end, .12), (edge, .12))])

    def gable(self, x, y, z, length, width, rise, e=.45, m="Shake", ridge_extension=0):
        super().gable(x, y, z, length, width, rise, e, "Pitch")
        for sign in (-1, 1):
            for j in range(10):
                height = (j+.5)*rise/10
                half = max(.26, (width/2+e)*(1-height/rise))
                self.face(self.rng.choice(["Cedar", "Oak", "Pine"]),
                          [(x+sign*(length/2+.065), y+u, z+height+v) for u, v in
                           ((-half, -.112), (half, -.112), (half-.24, .112), (-half+.24, .112))])
            count = round((length+2*e)/.235)
            step = (length+2*e)/count
            for j in range(count):
                left = x-length/2-e+j*step
                offset = self.rng.uniform(.045, .068)
                a, b = (left, y+sign*(width/2+e), z+offset), (left, y, z+rise+offset)
                along = (step-.009, 0, 0)
                board = [a, b, add(b, along), add(a, along)]
                self.face(self.rng.choice([m, m, "SlateWood"]), board if sign > 0 else board[::-1],
                          (0, -sign*(width/2+e), rise))
            for end in (-1, 1):
                xx = x+end*(length/2+e)
                self.beam((xx, y+sign*(width/2+e+.06), z-.02), (xx, y, z+rise), .12, .23, "Trim")
        self.beam((x-length/2-e-.19, y, z+rise+.06), (x+length/2+e+.19, y, z+rise+.06),
                  .26, mat="Ridge", sides=6)

    def opening(self, x, y, z, width=.74, height=.88, side=0, ornate=False, door=False, rear=False):
        def panel(material, u, v, w, h, depth):
            def point(a, b):
                if side:
                    return x+side*depth, y+a, z+b
                return x+a, y+(depth if rear else -depth), z+b
            self.face(material, [point(u-w/2, v), point(u+w/2, v),
                                 point(u+w/2, v+h), point(u-w/2, v+h)])
        panel("Pitch", 0, -.05, width+.29, height+.28, .155)
        panel("Door" if door else "Mica", 0, .05, width, height, .19)
        for s in (-1, 1):
            panel("Trim", s*(width/2+.045), 0, .10, height+.13, .215)
        for h in (-.04, height+.06):
            panel("Trim", 0, h, width+.32, .12, .29)
            reach = width/2+.16
            def edge(u, depth):
                if side:
                    return x+side*depth, y+u, z+h+.12
                return x+u, y+(depth if rear else -depth), z+h+.12
            self.face("Trim", [edge(-reach, .12), edge(reach, .12),
                               edge(reach, .29), edge(-reach, .29)])
        if not door:
            panel("Trim", 0, .04, .045, height, .21)
            panel("Trim", 0, height/2+.04, width, .045, .207)

    def spire(self, x, y, z, h, r, top, sides=8, mat="Shake", ribs=True):
        # The porch canopy retains its radial boards and dark hip seams.
        base = ring(x, y, z, r, sides, tau/(2*sides))
        apex = (x, y, z+h)
        for i in range(sides):
            a, b = base[i-1], base[i]
            for j in range(8):
                self.face(mat if j%3 else "SlateWood", [lerp(a, b, j/8), lerp(a, b, (j+1)/8), apex])
            self.beam(a, apex, .056, mat="Ridge")
            self.beam(a, b, .09, mat="Ridge")

    def steps(self, x, y, h, w, run):
        for i in range(3):
            start = y-run+i*run/3
            level = (i+1)*h/3
            self.face("Trim", [(x+side*w/2, start+t, level)
                               for side, t in ((-1, 0), (1, 0), (1, run/3), (-1, run/3))])
        for s in (-1, 1):
            xx = x+s*(w/2-.09)
            self.beam((xx, y-run, .03), (xx, y, h-.15), .14, .2)
            self.beam((xx, y-run, .84), (xx, y, h+.84), .11, .115, "Trim")
            self.beam((xx, y, h+.84), (xx, y+1.50, h+.84), .11, .11, "Trim")
            for j in range(4):
                self.box(xx, y-run+j*run/3, h*j/3, .075, .075, .86)
            for j in range(1, 7):
                self.face("Oak", [(xx, y+j*.2+offset, h+dz) for offset, dz in
                                  ((-.035, 0), (.035, 0), (.035, .84), (-.035, .84))])

    def map_box(self, x, y, z, w, d, h, m, roof):
        if self.group != "Firewood":
            return super().map_box(x, y, z, w, d, h, m, roof)
        super().map_box(x, y, z, w*.82, d*.78, h*.94, "Pitch", True)
        for i in range(6):
            for j in range(12-i):
                xx = -.76+(j+.5*i)*.21
                yy = y-.39-self.rng.random()*.033
                self.face("Cut", [(xx+.104*cos(k*tau/6), yy, .12+i*.183+.104*sin(k*tau/6))
                                  for k in range(6)])
