"""Original composite types for the 1703 art review. No external geometry."""
from math import cos, sin, tau

from timber import Frame, add, lerp, ring, sub


def porch(f, x, y, h, width, run, ornate=False):
    if not f.near:
        return
    f.group = "Porch"
    f.box(x,y-.81,h-.22,width,1.67,.22,"Trim")
    f.steps(x,y-1.6,h,width-.12,run)
    if f.near:
        for s in (-1,1):
            xx = x+s*(width/2-.14)
            if f.fine:
                f.box(xx,y-1.46,0,.20,.20,h+2.18,"Trim")
            else:
                f.map_box(xx,y-1.46,0,.20,.20,h+2.18,"Trim",roof=False)
            if f.fine:
                for t in (0,.18,.82,1.89,2.01):
                    f.box(xx,y-1.46,h+t,.28,.28,.094,"Lime" if ornate else "Trim")
                f.box(xx,y-.78,h+.78,.12,1.5,.1,"Trim")
                for i in range(6):
                    f.box(xx,y-.25-i*.20,h,.065,.067,.78,"Lime" if ornate else "Oak")
                f.beam((xx,y-1.46,h+1.46),(xx,y-.84,h+2.12),.12)
        f.spire(x,y-.83,h+2.12,1.35,width*.82,.09,4,"Verdigris" if ornate else "Shake")


def hearth(f,x,y,z):
    if f.near:
        f.box(x,y,z,.67,.67,1.88,"Brick")
        if f.fine:
            for dz,w in ((1.39,.76),(1.54,.87),(1.73,.78)):
                f.box(x,y,z+dz,w,w,.13,"Lime")
            f.box(x,y,z+1.88,.42,.42,.018,"Pitch")


def izba(f):
    if f.fine:
        f.wall(0,0,.18,7.8,5.25,3.04)
        f.box(0,0,0,7.79,5.19,.25,"Stone")
    else:
        f.wall(0,0,0,7.8,5.25,3.19)
    f.group = "Roof"
    f.gable(0,0,3.19,7.8,5.25,2.43,.57)
    for x in (-.4,1.1,2.55):
        f.opening(x,-2.625,1.39,.61,.68)
    for s in (-1,1):
        for y in (-1.35,0,1.35):
            f.opening(3.9*s,y,1.52,.57,.60,s)
        f.opening(3.9*s,0,3.49,.45,.34,s)
    f.opening(-2.53,-2.625,.62,1.02,1.82,door=True)
    for x in (-1.9,1.9):
        f.opening(x,2.625,1.58,.65,.41,rear=True)
    if f.fine:
        for i in range(13):
            for s in (-1,1):
                f.box(-3.59+i*.598,s*2.59,0,.57,.45,f.rng.uniform(.22,.32),"Stone")
    porch(f,-2.53,-2.63,.65,1.89,1.1)
    if f.lod == 0:
        f.group = "Firewood"
        f.map_box(.4,-3.16,0,3.24,.98,1.29,"Oak",roof=False)
        f.face("Shake",[(-1.3,-3.74,1.25),(2.1,-3.74,1.25),
                        (2.1,-2.61,1.42),(-1.3,-2.61,1.42)])
    if f.fine:
        f.group = "Firewood"
        for k in range(6):
            for i in range(12-k):
                x = -.76+(i+.5*k)*.21
                f.log((x,-2.89,.12+k*.183),(x,-3.39-f.rng.random()*.15,.12+k*.183),.206)
        for x in (-1.0,1.8):
            f.box(x,-3.24,0,.11,.13,1.23)
        f.box(.4,-3.18,1.27,3.32,1.06,.08,"Shake")


def manor(f):
    f.group = "Great hall"
    f.box(0,.15,0,10.05,6.27,1.83,"Lime")
    f.wall(0,.15,1.83,10,6.25,3.58)
    f.gable(0,.15,5.41,8.52,6.25,3.32,.48,"Verdigris", ridge_extension=.91)
    for x in (-3.13,-1.62,1.62,3.13):
        f.opening(x,-2.975,2.92,.82,1.24,ornate=True)
    f.opening(0,-2.975,1.86,1.26,2.05,door=True,ornate=True)
    for i in range(-2,3):
        f.opening(i*1.52,3.275,2.82,.83,1.28,ornate=True,rear=True)
        if i%2==0:
            f.opening(i*1.52,3.275,.61,.58,.54,rear=True)
    hearth(f,2.65,.85,7.88)
    for s in (-1,1):
        f.group = "West chambers" if s<0 else "East chambers"
        x = s*6.92
        top = 7.59 if s<0 else 6.24
        f.box(x,0,0,5.07,5.76,1.76,"Lime")
        f.wall(x,0,1.76,5,5.65,top-1.76)
        f.spire(x,0,top,4.07,4.85,.29,4,"Verdigris")
        if not f.fine and f.near:
            for i in (-1,0,1):
                f.opening(x+i*1.25,-2.825,top-2.67,.75,1.31,ornate=True)
                f.opening(x+i*1.25,2.825,top-2.67,.75,1.31,ornate=True,rear=True)
                f.opening(x+2.5*s,i*1.43,top-2.67,.75,1.31,s,True)
        if f.fine:
            for z in (1.72,top-.63,top-.25,top-.055):
                f.box(x,0,z,5.65,6.29,.135,"Lime" if z<top-.3 else "Ochre")
            f.beam((x,0,top+4),(x,0,top+4.96),.105,mat="Iron")
            for z in (4.15,4.63):
                f.spire(x,0,top+z,.21,.18,.065,8,"Ochre",False)
            for i in (-1,0,1):
                f.opening(x+i*1.25,2.825,top-2.67,.69,1.26,ornate=True,rear=True)
                f.opening(x+i*1.25,-2.825,top-2.67,.69,1.26,ornate=True)
                f.opening(x+2.5*s,i*1.43,top-2.67,.74,1.26,s,True)
                if i:
                    f.opening(x+i*1.34,-2.87,.57,.59,.53)
                    f.opening(x+2.5*s,i*1.45,.57,.59,.53,s)
            if s<0:
                for i in (-1,0,1):
                    f.opening(x+i*1.28,2.825,2.55,.60,1.03,ornate=True,rear=True)
                    f.opening(x+i*1.28,-2.825,2.55,.60,1.03,ornate=True)
                    f.opening(x+2.5*s,i*1.43,2.55,.6,1.03,s,True)
    if f.fine:
        for x in (-6.92,6.92):
            for i in (-1,1):
                f.opening(x+i*1.34,2.87,.57,.59,.53,rear=True)
        for i in (-1,1):
            f.box(i*2.59,-3.16,1.74,2.81,.38,.14,"Trim")
            f.box(i*2.59,3.41,1.74,2.81,.38,.14,"Trim")
    porch(f,0,-3,1.94,2.85,3.4,True)


def church(f):
    f.group = "Refectory"
    f.wall(-4.89,0,0,5.76,5.2,4.67)
    f.gable(-4.89,0,4.67,5.76,5.2,3.02)
    for x in (-6.5,-4.95,-3.4):
        f.opening(x,2.6,2.03,.72,1.1,rear=True)
        f.opening(x,-2.6,2.03,.72,1.1)
    f.opening(-7.77,0,.96,1.28,2.24,-1,door=True)
    if f.near:
        f.box(-8.66,0,.74,1.87,3.18,.25)
        for s in (-1,1):
            f.box(-9.38,s*1.29,0,.24,.24,3.68)
        f.gable(-8.68,0,3.68,1.85,3.04,1.71,.32)
        f.steps(-8.73,-1.47,1.0,1.68,1.82)
    f.group = "Sanctuary"
    apse_sides = 8 if f.near else 4
    f.spire(5.36,0,0,4.18,2.33,2.33,apse_sides,"Oak",False)
    f.spire(5.36,0,4.18,2.42,2.86,.42,apse_sides)
    f.group = "Nave"
    f.wall(1.34,0,0,6.56,6.56,7.26)
    for x in (-.58,1.34,3.26):
        f.opening(x,3.28,3.54,.82,1.6,rear=True)
        f.opening(x,-3.28,3.54,.82,1.6,ornate=True)
    f.spire(1.34,0,7.26,1.04,5.58,3.02,4)
    if not f.near:
        # Under 16 pixels the apse and cupola matter more than the trim rings.
        f.spire(1.34,0,7.85,4.2,3.44,3.7,6,"Oak",False)
        f.spire(1.34,0,12.05,10.2,4.36,.63,6,"SlateWood")
        f.spire(1.34,0,22.25,.78,.63,1.07,4,"Aspen",False)
        f.spire(1.34,0,23.03,1.37,1.07,.10,4,"Aspen",False)
        for dx,dy in ((.10,0),(0,.10)):
            f.weld = {}
            f.face("Brass",[(1.34-dx,-dy,24.3),(1.34+dx,dy,24.3),
                            (1.34+dx,dy,26.76),(1.34-dx,-dy,26.76)])
        return
    if f.fine:
        for x,y,z,r,h in [(5.36,0,0,2.33,4.18),(1.34,0,7.76,3.35,3.76)]:
            for j in range(round(h/.25)):
                points = ring(x,y,z+.13+.25*j,r,8,tau/16)
                for i in range(8):
                    f.log(lerp(points[i-1],points[i],-.05),lerp(points[i-1],points[i],1.05),.28)
        f.opening(1.34,3.10,9.17,.73,1.15,rear=True)
        f.opening(4.44,0,9.17,.73,1.15,1)
        f.opening(-1.76,0,9.17,.73,1.15,-1)
        f.opening(7.51,0,1.98,.65,1.23,1)
        for z,r,h in [(11.26,3.58,.16),(11.77,3.87,.14),(11.98,4.14,.12)]:
            f.spire(1.34,0,z,h,r,r,8,"Ridge",False)
        f.opening(5.36,-2.16,1.98,.65,1.23)
        f.opening(1.34,-3.10,9.17,.73,1.15)
    else:
        f.spire(1.34,0,7.85,3.64,3.38,3.38,8,"Oak",False)
        for s in (-1,1):
            f.opening(1.34+3.13*s,0,9.17,.82,1.32,s)
            f.opening(1.34,3.13*s,9.17,.82,1.32,rear=s>0)
    f.group = "Tent"
    f.spire(1.34,0,11.38,.67,3.34,3.92,8,"Trim",False)
    f.spire(1.34,0,12.05,1,4.36,3.28)
    f.spire(1.34,0,13.05,8.36,3.28,.63,8,"SlateWood")
    f.group = "Cupola"
    f.spire(1.34,0,21.41,.84,.59,.60,8,"Trim",False)
    profile = [(0,.63),(.23,.94),(.53,1.04),(.79,1.01),(1.1,.84),(1.46,.51),(1.86,.18),(2.15,.06)]
    if not f.fine:
        profile = [(0,.65),(.64,1.05),(1.35,.61),(2.15,.06)]
    for (z,r),(zz,rr) in zip(profile,profile[1:]):
        if not f.fine:
            f.spire(1.34,0,22.25+z,zz-z,r,rr,8,"Aspen",False)
            continue
        for row in range(2):
            a,b = row/2,(row+1)/2
            bottom,top = [ring(1.34,0,22.25+z+(zz-z)*t,r+(rr-r)*t+extra,36,
                               .08*((int(z*100)+row)%2)) for t,extra in [(a,.038),(b,.008)]]
            for i in range(36):
                f.weld = {}
                mid = add(lerp(bottom[i-1],bottom[i],.5),(0,0,-.055))
                f.face(f.rng.choice(["Aspen","Aspen","Silver"]),[bottom[i-1],mid,bottom[i],top[i],top[i-1]])
    if f.lod == 0:
        # Keep all three bars, but use two crossed planes per beam.
        for start,end in [((1.34,0,24.34),(1.34,0,26.76)),
                          ((1.34,-.75,25.84),(1.34,.75,25.84)),
                          ((1.34,-.38,26.42),(1.34,.38,26.42)),
                          ((1.34,-.44,24.83),(1.34,.44,25.21))]:
            f.weld = {}
            offsets = [(.086,0,0), (0,0,.086) if start[1]!=end[1] else (0,.086,0)]
            for delta in offsets:
                f.face("Brass",[add(start,delta),add(end,delta),sub(end,delta),sub(start,delta)])
        return
    f.box(1.34,0,24.34,.116,.116,2.42,"Brass")
    if f.near:
        f.box(1.34,0,25.79,.105,1.49,.105,"Brass")
        f.box(1.34,0,26.37,.102,.76,.092,"Brass")
        f.beam((1.34,-.44,24.83),(1.34,.44,25.21),.10,.10,"Brass")


def mill(f):
    f.group = "Trestle"
    if f.fine:
        for i in range(5):
            w = 3.8-.31*i
            for s in (-1,1):
                f.log((-w/2-.22,w/2*s,.18+i*.47),(w/2+.22,w/2*s,.18+i*.47),.39)
                f.log((w/2*s,-w/2-.22,.39+i*.47),(w/2*s,w/2+.22,.39+i*.47),.39)
        for x in (-1,1):
            for y in (-1,1):
                f.beam((x,y,1.9),(x*.21,y*.21,3.8),.34)
    else:
        f.spire(0,0,0,2.4,2.94,1.69,4,"Oak",False)
    f.box(0,0,0,.89,.89,3.97)
    f.group = "Mill house"
    f.wall(0,0,3.64,4.1,5,4.1)
    f.gable(0,0,7.74,4.1,5,2.1)
    f.opening(2.05,.41,5.23,.56,.58,1)
    if f.fine:
        f.opening(0,2.5,3.67,1.16,1.92,door=True,rear=True)
        f.opening(-2.05,.41,5.23,.56,.58,-1)
        for x in (.65,1.50):
            f.beam((x,5.95,.01),(x,3.73,3.64),.106,.13,"Pitch")
        for i in range(12):
            f.box(1.075,5.95-(i+1)*.185,.235+i*.3,1.03,.208,.089,"Trim")
        for x in (-2,2):
            f.box(x,3.8,3.62,.12,.13,1.02)
            f.box(x,3.21,4.55,.14,1.34,.13)
        f.box(0,3.16,3.49,4.26,1.42,.19)
        for x in (-1.68,1.68):
            f.beam((x,2.48,3.78),(x,4.04,3.49),.22)
            f.beam((x,3.56,3.54),(0,7.52,.25),.15)
        f.beam((0,2.56,3.55),(0,8.35,.17),.25)
        for y in (-1.96,1.96):
            for x in (-2.23,2.23):
                f.box(x,y,3.53,.21,.23,4.42,"Pitch")
        for x in (-2.22,2.22):
            f.beam((x,-1.92,3.82),(x,1.92,7.46),.18,.21,"Trim")
    if f.lod == 0:
        f.opening(0,2.5,3.67,1.16,1.92,door=True,rear=True)
        f.opening(-2.05,.41,5.23,.56,.58,-1)
    f.group = "Rotor"
    z = 7.09
    f.beam((0,-3.76,z),(0,-2.36,z),.71,mat="Pitch",sides=12 if f.fine else 4)
    if f.fine:
        for y in (-3.73,-3.53,-2.87):
            f.beam((0,y,z),(0,y+.085,z),.75,mat="Iron",sides=20)
        f.beam((0,-3.86,z),(0,-3.74,z),.24,mat="Iron",sides=8)
    for i in range(4):
        a = i*tau/4+.64

        def pt(t,b=0,y=0):
            return (t*cos(a)-b*sin(a),-3.23+y+.18*b,z+t*sin(a)+b*cos(a))

        if f.lod == 0:
            # One broad spar plus a dark trailing rail, both two-sided on the map.
            for lo,hi,start in ((-.13,.125,.05),(1.04,1.15,2.4)):
                f.weld = {}
                f.face("Oak",[pt(start,lo),pt(6.41,lo),pt(6.41,hi),pt(start,hi)])
        if f.fine:
            f.beam(pt(0),pt(6.41),.185,.18,"Oak",across=(0,1,0))
        if f.fine:
            for t in (.51,.63,1.11,1.21):
                f.beam(pt(t),pt(t+.066),.209,.207,"Iron",across=(0,1,0))
            for b in (-.22,.42,1.14):
                f.beam(pt(1.48,b),pt(6.38,b),.082,.071,"Trim")
            for j in range(16):
                t = 1.51+j*.32
                f.beam(pt(t,-.31),pt(t,1.21),.056,.058,"Trim")
        spans = 11 if f.fine else 1
        for j in range(spans):
            a0,a1 = 2.45+j*3.86/spans,2.45+(j+1)*3.86/spans
            if not f.near:
                a0 = .13
            f.weld = {}
            f.face("Canvas",[pt(a0,.10,-.04),pt(a1,.10,-.04),
                             pt(a1,1.06,-.035),pt(a0,1.06,-.035)])
            if f.fine:
                f.beam(pt(a0,.10,-.062),pt(a0,1.08,-.062),.024,.023,"Rope")


def tower(f):
    f.wall(0,0,0,5.88,5.88,7.54)
    f.opening(0,-2.94,.09,1.49,2.4,door=True)
    f.group = "Overhang"
    f.spire(0,0,7.37,1.04,4.21,5.56,4,"Oak",False)
    if f.fine:
        for s in (-1,1):
            for i in range(-3,4):
                t = i*.91
                f.beam((t,3.02*s,6.69),(t,3.88*s,8.28),.19,.25,"Trim")
                f.beam((3.02*s,t,6.69),(3.88*s,t,8.28),.19,.25,"Trim")
            for i in (-1.75,0,1.75):
                for z in (2.99,5.93):
                    f.box(3.094*s,i,z,.065,.21,.61,"Pitch")
                    f.box(i,3.094*s,z,.21,.065,.61,"Pitch")
    f.wall(0,0,8.37,7.74,7.74,1.29)
    if f.near:
        f.box(0,0,9.66,6.49,6.49,1.04,"Pitch")
        if f.fine:
            for s in (-1,1):
                for i in range(-3,4):
                    f.box(i*1.24,s*3.81,9.59,.23,.22,1.29,"Trim")
                    f.box(s*3.81,i*1.24,9.59,.22,.23,1.29,"Trim")
    else:
        f.box(0,0,9.63,7.62,7.62,1.06)
    if f.lod == 0:
        for side in (-1,1):
            for i in (-1,0,1):
                f.opening(2.94*side,i*1.72,5.43,.34,.81,side)
                f.opening(i*1.72,2.94*side,5.43,.34,.81,rear=side>0)
    f.group = "Watch roof"
    f.spire(0,0,10.64,1.03,6.42,4.81,4)
    f.spire(0,0,11.67,5.05,4.81,.87,4,"SlateWood")
    if not f.near:
        f.spire(0,0,16.71,2.98,1.03,.075,4)
    if f.near:
        f.box(0,0,16.7,1.21,1.21,1.12,"Oak")
        f.spire(0,0,17.82,1.87,1.34,.075,4)
        if f.fine:
            f.box(0,-.61,17.14,.68,.054,.36,"Pitch")
            f.box(0,.61,17.14,.68,.054,.36,"Pitch")
            f.box(-.61,0,17.14,.054,.68,.36,"Pitch")
            f.box(.61,0,17.14,.054,.68,.36,"Pitch")


def barge(f):
    f.group = "Hull"
    # X follows the current. Flared sides with a flat floor and rising sheer.
    profile = [(-12,.76,.9),(-10,2.45,.27),(-7,2.81,.04),(0,2.9,0),
               (7.4,2.78,.05),(10,2.13,.37),(12.2,.31,1.12)]
    if not f.near:
        profile = profile[::2]

    def hull(p,s,t):
        x,w,rise = p
        return x*(.94+.06*t),s*w*(.78+.22*t),-.58+2.01*t+rise*(.42+.58*t)

    for p,q in zip(profile,profile[1:]):
        f.weld = {}
        f.face("Pitch",[hull(p,-1,0),hull(p,1,0),hull(q,1,0),hull(q,-1,0)])
        f.face("Deck",[hull(p,-1,.86),hull(q,-1,.86),hull(q,1,.86),hull(p,1,.86)])
        for s in (-1,1):
            count = 10 if f.fine else 1
            for j in range(count):
                lo,hi = j/count,(j+1)/count
                points = [hull(p,s,lo),hull(q,s,lo),hull(q,s,hi),hull(p,s,hi)]
                f.face("Pitch" if lo<.35 else "Hull",points if s<0 else points[::-1])
                if f.fine:
                    f.beam(points[2],points[3],.19 if j==9 else .039,.05,"Pitch")
            if f.fine:
                for k in range(max(1,round((q[0]-p[0])/1.35))):
                    pt = lerp(p,q,k/max(1,round((q[0]-p[0])/1.35)))
                    f.beam(hull(pt,s,.34),hull(pt,s,1.06),.15,.18,"Trim")
    for p in (profile[0],profile[-1]):
        f.weld = {}
        points = [hull(p,-1,0),hull(p,1,0),hull(p,1,1),hull(p,-1,1)]
        f.face("Hull",points if p[0]>0 else points[::-1])
    f.group = "Hold"
    f.box(-3.41,0,1.09,9.63,4.23,2.06,"Oak")
    f.gable(-3.41,0,3.15,9.63,4.23,1.09,.21)
    if f.fine:
        for s in (-1,1):
            for i in range(47):
                f.box(-8.1+.204*i,s*2.15,1.13,.194,.104,2.05,f.rng.choice(["Oak","Cedar","Trim"]))
            for z in (1.45,2.84):
                f.box(-3.41,s*2.23,z,9.79,.11,.14,"Pitch")
        f.opening(1.42,0,1.18,1.3,1.67,1,door=True)
        f.opening(-8.22,0,1.34,1.15,1.52,-1,door=True)
        for x in (-7.81,-5.7,-3.4,-1.1,1.0):
            for s in (-1,1):
                f.beam((x,0,4.49),(x,s*2.45,3.25),.067,mat="Rope",sides=6)
                f.beam((x,s*2.45,3.25),(x,s*2.76,1.5),.067,mat="Rope",sides=6)
    if f.lod == 0:
        for x in (-7.81,-3.4,1.0):
            for side in (-1,1):
                f.weld = {}
                panel = [(x-.09,0,4.29),(x+.09,0,4.29),
                         (x+.09,side*2.35,3.19),(x-.09,side*2.35,3.19)]
                f.face("Pitch",panel if side>0 else panel[::-1])
    f.group = "Cargo"
    if not f.fine:
        f.box(7.21,0,1.12,2.13,3.54,1.28,"Bale")
    if not f.near:
        f.box(4.01,-.35,1.11,4.0,2.95,1.08,"Bale")
        return
    for x in (2.94,5.08):
        for y in (-1.12,.42):
            f.box(x,y,1.11,1.86,1.39,1.08,"Bale")
            if f.fine:
                for dx in (-.54,.54):
                    f.box(x+dx,y,1.11,.082,1.43,1.12,"Rope")
                f.box(x,y,1.68,1.9,1.43,.08,"Rope")
    if f.fine:
        for x in (-9.1,9.20):
            for i in range(6):
                r = .32+i*.052
                points = ring(x,-.56,1.35+.02*i,r,24)
                for j in range(24):
                    f.beam(points[j-1],points[j],.066,mat="Rope",sides=6)
        for x in (6.84,8.01):
            for y in (-1.31,0,1.31):
                for z,r,rr,h,m in [(1.13,.41,.52,.67,"Trim"),(1.80,.52,.41,.67,"Trim"),
                                    (1.31,.46,.47,.08,"Iron"),(2.2,.47,.46,.08,"Iron"),
                                    (1.73,.529,.529,.096,"Iron")]:
                    f.spire(x,y,z,h,r,rr,16,m,False)
        for s in (-1,1):
            f.beam((s*9.3,.26,2.56),(s*14.14,.26,.04),.17,mat="Oak",sides=10)
            f.beam((s*13.47,.26,.41),(s*15.25,.26,-.53),.14,.62,"Trim")
            f.box(s*10.47,.26,1.46,.24,.25,.89,"Pitch")


TYPES = dict(izba=izba, manor=manor, church=church, mill=mill, tower=tower, barge=barge)


def build(name, lod=-1):
    frame = Frame(lod)
    TYPES[name](frame)
    return frame
