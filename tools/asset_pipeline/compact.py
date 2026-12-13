"""Hand-shaped map silhouettes at the E36-T13 triangle budgets."""
from math import cos, sin, tau

from models import build
from timber import Frame, add, ring, sub


def peak(f, x, z, radius, height, sides=4, material="Shake"):
    base = ring(x, 0, z, radius, sides, tau / (2*sides))
    for i, point in enumerate(base):
        f.face(material, [base[i-1], point, (x, 0, z + height)])


def opening(f, x, y, z, width, height, side=0, material="Pitch"):
    # A two-sided card, slightly proud of the wall to avoid z-fighting.
    dx, dy = (0, side) if side else (1 if y < 0 else -1, 0)
    f.face(material, [(x + u*width*dx, y + u*width*dy, z + v*height)
                     for u, v in ((-.5, 0), (.5, 0), (.5, 1), (-.5, 1))])


def panel(f, x, half, a, b, z, top, material):
    f.face(material, [(x-half, a, z), (x+half, a, z), (x+half, b, top), (x-half, b, top)])


def izba(lod):
    f = build("izba", 1)
    if not lod:
        for x in (-.4, 1.1, 2.55):
            opening(f, x, -2.68, 1.33, .75, .83)
        opening(f, -2.53, -2.68, .56, 1.04, 1.94)
        opening(f, 1.2, 2.68, 1.42, .84, .68)
        for side in (-1, 1):
            opening(f, 3.96*side, 0, 1.45, .81, .74, side)
        panel(f, -2.53, 1.16, -4.55, -2.57, 2.39, 3.22, "Shake")
        panel(f, -2.53, .92, -5.24, -2.6, 0, .62, "Trim")
        for x in (-3.34, -1.72):
            panel(f, x, .115, -4.19, -4.19, .18, 2.55, "Oak")
    return f


def church(lod):
    f = Frame(1)
    if lod:
        # Merge the apse and refectory under one roof at sub-16-pixel scale.
        f.wall(-.45, 0, 0, 16.3, 5.2, 4.5)
        f.gable(-.45, 0, 4.5, 16.3, 5.2, 2.73)
        f.spire(1.34, 0, 4.25, 7.8, 4.71, 4.45, 4, "Oak")
        f.spire(1.34, 0, 12.05, 10.2, 5.1, .9, 4, "SlateWood")
        peak(f, 1.34, 22.25, 1.35, 2.15, material="Aspen")
    else:
        f.wall(-4.85, 0, 0, 5.86, 5.2, 4.67)
        f.gable(-4.85, 0, 4.67, 5.86, 5.2, 3.02)
        f.spire(5.36, 0, 0, 4.18, 2.33, 2.33, 5, "Oak")
        f.spire(5.36, 0, 4.18, 2.42, 2.86, .42, 5)
        f.wall(1.34, 0, 0, 6.56, 6.56, 7.26)
        f.spire(1.34, 0, 7.26, 1.04, 5.58, 3.02, 4)
        f.spire(1.34, 0, 7.85, 4.2, 3.38, 3.62, 8, "Oak")
        f.spire(1.34, 0, 12.05, 1, 4.36, 3.28)
        f.spire(1.34, 0, 13.05, 9.2, 3.28, .63, 8, "SlateWood")
        f.spire(1.34, 0, 22.25, .64, .65, 1.05, 5, "Aspen")
        peak(f, 1.34, 22.89, 1.05, 1.51, 5, "Aspen")
        for s in (-1, 1):
            for x in (-6.1, -3.8):
                opening(f, x, 2.66*s, 2.03, .72, 1.1)
            for x in (-.58, 1.34, 3.26):
                opening(f, x, 3.34*s, 3.54, .82, 1.6)
            panel(f, -9.38, .14, 1.29*s, 1.29*s, 0, 3.68, "Oak")
        for x in (-.58, 1.34, 3.26):
            opening(f, x, -3.30, 3.42, 1.06, 1.84, material="Lime")
        opening(f, -7.84, 0, .96, 1.28, 2.24, -1)
        f.gable(-8.68, 0, 3.68, 1.85, 3.04, 1.71, .32)
        panel(f, -8.67, .93, -3.29, -1.47, 0, 1, "Trim")
        panel(f, -8.67, .93, -1.47, 1.47, 1, 1, "Oak")
    # Crossed stem reads from both sides of the building.
    for dx, dy in ((.1, 0), (0, .1)):
        f.face("Brass", [(1.34-dx, -dy, 24.3), (1.34+dx, dy, 24.3),
                         (1.34+dx, dy, 26.76), (1.34-dx, -dy, 26.76)])
    if not lod:
        for y, z, rise in ((.75, 25.84, 0), (.38, 26.42, 0), (.44, 25.02, .19)):
            a, b, d = (1.34, -y, z-rise), (1.34, y, z+rise), (0, 0, .09)
            f.face("Brass", [add(a, d), add(b, d), sub(b, d), sub(a, d)])
    return f


def mill(lod):
    f = Frame(1)
    if lod:
        f.spire(0, 0, 0, 7.74, 2.44, 3.55, 4, "Oak")
        peak(f, 0, 7.74, 4.01, 2.1)
    else:
        f.spire(0, 0, 0, 2.4, 2.94, 1.69, 4, "Oak")
        f.map_box(0, 0, 2.4, .89, .89, 1.24, "Oak", False)
        f.wall(0, 0, 3.64, 4.1, 5, 4.1)
        f.gable(0, 0, 7.74, 4.1, 5, 2.1)
        f.face("Oak", ring(0, 0, 2.4, 1.69, 4, tau/8))
        panel(f, 0, 2.05, 2.5, -2.5, 3.64, 3.64, "Oak")
        opening(f, 0, 2.56, 3.67, 1.16, 1.92)
    panel(f, 0, .33, -3.76, -2.36, 7.09, 7.09, "Pitch")
    f.face("Pitch", [(0, y, z) for y, z in
                     ((-3.76, 6.76), (-2.36, 6.76), (-2.36, 7.42), (-3.76, 7.42))])
    for i in range(2 if lod else 4):
        angle = i*tau/4 + .64

        def pt(t, b):
            return (t*cos(angle)-b*sin(angle), -3.23+.18*b, 7.09+t*sin(angle)+b*cos(angle))

        if lod:
            f.face("Canvas", [pt(-6.31, -1.02), pt(6.31, .03), pt(6.31, 1.02), pt(-6.31, -.03)])
        else:
            f.face("Oak", [pt(0, -.13), pt(6.41, -.13), pt(6.41, .125), pt(0, .125)])
            f.face("Canvas", [pt(2.45, .125), pt(6.31, .125), pt(6.31, 1.06), pt(2.45, 1.06)])
    return f


def tower(lod):
    f = Frame(1)
    if lod:
        f.spire(0, 0, 0, 10.64, 3.97, 5.02, 4, "Oak")
        peak(f, 0, 10.64, 6.42, 9.05)
    else:
        f.wall(0, 0, 0, 5.88, 5.88, 7.54)
        f.spire(0, 0, 7.54, 3.1, 5.46, 5.46, 4, "Pitch")
        peak(f, 0, 10.64, 6.42, 7.18)
        peak(f, 0, 17.12, 1.34, 2.57)
    return f


BUILDERS = {"izba": izba, "church": church, "mill": mill, "tower": tower}
