# Brake system (BMBS layout), air piping and hardware. Executed by build.py in its namespace.
# All sizes here are ASSUMED; the layout follows public descriptions of the BMBS, not an RDSO drawing.
AIR = ("Stainless steel pipe", 7900); HOSE = ("Reinforced rubber", 1300)

def _shape(x):
    return x.val() if isinstance(x, cq.Workplane) else x
def _hit(a, b):
    A, B = a.BoundingBox(), b.BoundingBox()
    return not (A.xmin >= B.xmax or B.xmin >= A.xmax or A.ymin >= B.ymax or B.ymin >= A.ymax
                or A.zmin >= B.zmax or B.zmin >= A.zmax)
def _largest(sh, name):
    so = sh.Solids()
    big = max(so, key=lambda q: q.Volume())
    lost = sum(q.Volume() for q in so) - big.Volume()
    if lost > 0.02*big.Volume():
        print("warning: trimmed", name, "lost", round(lost))
    return big
def drill(group, name, shape, mat, rgb):
    """Add a pin or bolt: existing parts get a hole for it."""
    shape = _shape(shape)
    for i, (g, n, s, m, c) in enumerate(parts):
        if _hit(s, shape) and s.intersect(shape).Volume() > 1:
            parts[i] = (g, n, _largest(s.cut(shape), n), m, c)
    add(group, name, shape, mat, rgb)
def fit(group, name, shape, mat, rgb):
    """Add a part trimmed to whatever it meets."""
    shape = _shape(shape)
    for g, n, s, m, c in parts:
        if _hit(s, shape) and s.intersect(shape).Volume() > 1:
            shape = _largest(shape.cut(s), name)
    add(group, name, shape, mat, rgb)

def tube(pts, rad, smooth=True):
    v = [cq.Vector(*p) for p in pts]
    if not smooth:                        # straight runs with a ball at each bend
        out = cq.Workplane().add(run(pts[0], pts[1], rad))
        for a, b in zip(pts[1:], pts[2:]):
            out = out.union(cq.Workplane().add(cq.Solid.makeSphere(rad, cq.Vector(*a), angleDegrees1=-90,
                            angleDegrees2=90, angleDegrees3=360))).union(cq.Workplane().add(run(a, b, rad)))
        return out.val()
    path = cq.Wire.assembleEdges([cq.Edge.makeSpline(v)])
    prof = cq.Wire.makeCircle(rad, path.positionAt(0), path.tangentAt(0))
    return cq.Solid.sweep(cq.Face.makeFromWires(prof), path, isFrenet=False)
def run(a, b, rad):                       # straight pipe or rod between two points
    d = cq.Vector(*b) - cq.Vector(*a)
    return cq.Solid.makeCylinder(rad, d.Length, cq.Vector(*a), d.normalized())

def pin(name, x, z, y0, y1, rad=14):
    """Clevis pin: head on top, split pin through the bottom end."""
    drill("Brake hardware", f"Split pin {name}", run((x-rad-8, y0-6, z), (x+rad+8, y0-6, z), 3), STEEL, (.9, .9, .9))
    body = cyl(rad, (x, y0-14, z), (0, 1, 0), y1-y0+14).union(cyl(rad+8, (x, y1, z), (0, 1, 0), 9))
    split = parts[-1][2]
    drill("Brake hardware", f"Pin {name}", body.val().cut(split), STEEL, (.8, .8, .85))

# ---- brake cylinder with integral slack adjuster (254 mm bore), floating between two bell cranks
YB = -57.0
G = "Brake cylinder"
body = cyl(135, (625, YB, -230), (0, 0, 1), 390)
body = body.union(cyl(150, (625, YB, -245), (0, 0, 1), 25)).union(cyl(150, (625, YB, 140), (0, 0, 1), 25))
add(G, "Brake cylinder body", body.union(cyl(28, (625, YB, -350), (0, 0, 1), 130)).union(cyl(30, (625, YB+120, 0), (0, 1, 0), 40)),
    CAST, (.85, .1, .1))
fit(G, "Slack adjuster and piston rod", cyl(48, (625, YB, 165), (0, 0, 1), 130).union(cyl(28, (625, YB, 290), (0, 0, 1), 85)),
    STEEL, (.9, .5, .5))

# ---- bell cranks pivoting under beam A, push rods to beam B
for tag, sz in (("L", 1), ("R", -1)):
    crank = cq.Workplane("XZ", origin=(0, -44, 0)).polyline(
        [(390, sz*218), (452, sz*218), (657, sz*322), (657, sz*382), (390, sz*382)]).close().extrude(26)
    pin(f"crank pivot {tag}", 420, sz*350, -70, 40, 17)
    fit("Brake gear", f"Bell crank {tag}", crank.cut(cyl(17, (420, -100, sz*350), (0, 1, 0), 170)), STEEL, (.2, .7, .9))
    pin(f"cylinder to crank {tag}", 625, sz*350, -72, -28)
    lug = box(-445, -395, -70, -36, sz*250-30, sz*250+30)
    fit("Brake gear", f"Push rod lug on beam B {tag}", lug, CAST, (.95, .6, .1))
    pin(f"push rod A {tag}", 420, sz*250, -74, -40, 9)
    pin(f"push rod B {tag}", -420, sz*250, -74, -36, 9)
    fit("Brake gear", f"Push rod {tag}", run((-440, YB, sz*250), (440, YB, sz*250), 13), STEEL, (.8, .1, .5))
    for bx, end in ((1, "A"), (-1, "B")):                                     # safety straps under each beam
        strap = box(*sorted((bx*250, bx*480)), -160, -150, sz*600-25, sz*600+25)
        fit("Brake hardware", f"Beam safety strap {end}{tag}", strap, STEEL, (.5, .5, .1))

# ---- brake block keys
for bx, end in ((1, "A"), (-1, "B")):
    for tag, sz in (("L", 1), ("R", -1)):
        x0, x1 = sorted((bx*(XA-546), bx*(XA-534)))
        drill("Brake hardware", f"Brake block key {end}{tag}",
              box(x0, x1, -150, 150, sz*877-6, sz*877+6), STEEL, (.9, .9, .2))

# ---- hand brake cable and flexible air hose from the cylinder
drill("Brake cylinder", "Hand brake lever", box(622, 646, YB-10, YB+170, -372, -356), STEEL, (.4, .2, .6))
fit("Brake cylinder", "Hand brake cable", tube([(634, 90, -372), (680, 250, -400), (780, 480, -420), (900, 720, -430)], 9),
    STEEL, (.3, .3, .3))
# ---- WAGON-SIDE equipment (mounted on the underframe, not the bogie; positions are schematic)
W = "Wagon air system (underframe, schematic)"
YP = 700.0
for name, z, col in (("Brake pipe", 350, (.1, .6, .2)), ("Feed pipe", -350, (.95, .85, .1))):
    add(W, name, run((-1700, YP, z), (1700, YP, z), 21), AIR, col)
    for e, tag in ((-1, "rear"), (1, "front")):
        x = e*1745
        drill(W, f"{name} angle cock {tag}", box(x-45, x+45, YP-35, YP+35, z-35, z+35), CAST, col)
        fit(W, f"{name} angle cock handle {tag}", box(x-8, x+8, YP+35, YP+50, z-10, z+90), STEEL, (.8, .1, .1))
        fit(W, f"{name} coupling hose {tag}",
            tube([(x+e*45, YP, z), (x+e*130, YP-40, z), (x+e*170, YP-200, z)], 24), HOSE, (.05, .05, .05))
        fit(W, f"{name} coupling head {tag}", box(x+e*170-35, x+e*170+35, YP-270, YP-200, z-35, z+35), CAST, col)
add(W, "Distributor valve", box(230, 420, YP-60, YP+90, 90, 230), CAST, (.2, .3, .8))
fit("Air piping", "Flexible hose to brake cylinder",
    tube([(625, YB+158, 0), (625, 330, 0), (520, 520, 60), (400, 640, 140)], 20), HOSE, (.05, .05, .05))
add(W, "Control reservoir", cyl(75, (160, YP+15, -80), (1, 0, 0), 260), STEEL, (.5, .6, .9))
add(W, "Auxiliary reservoir", cyl(170, (-1000, YP+110, 0), (1, 0, 0), 750), STEEL, (.55, .55, .65))
fit(W, "Dirt collector", box(-60, 30, YP-55, YP+45, 300, 390), CAST, (.5, .3, .1))
fit(W, "Branch pipe - BP to distributor", tube([(-15, YP, 350), (-15, YP, 160), (230, YP, 160)], 14, False), AIR, (.1, .6, .2))
fit(W, "Pipe - distributor to control reservoir", tube([(280, YP, 90), (280, YP, -10)], 10, False), AIR, (.2, .3, .8))
fit(W, "Pipe - distributor to auxiliary reservoir", tube([(230, YP+60, 130), (-250, YP+110, 0)], 14, False), AIR, (.2, .3, .8))
fit(W, "Pipe - feed to auxiliary reservoir", tube([(-1100, YP, -350), (-1100, YP+110, 0), (-1000, YP+110, 0)], 14, False),
    AIR, (.95, .85, .1))
fit(W, "Isolating cock", box(385, 435, 670, 730, 118, 162), CAST, (.8, .1, .1))
fit(W, "APM load sensing valve", box(-80, 80, 515, 640, ZJ-70, ZJ+70), CAST, (.1, .7, .7))
fit(W, "APM plunger", cyl(18, (0, 450, ZJ), (0, 1, 0), 65), STEEL, (.8, .8, .85))
fit(W, "Pipe - distributor to APM", tube([(400, YP+40, 230), (400, YP+40, 800), (0, 600, ZJ-60), (0, 600, ZJ-70)], 10, False),
    AIR, (.1, .7, .7))

# ---- axle end locking plates and bolts, roller cages, side frame key bolts
for x, end in ((XA, "A"), (-XA, "B")):
    for tag, sz in (("L", 1), ("R", -1)):
        z = lambda d, sz=sz: sz*(ZJ+d)
        g = f"Wheelset {end}"
        for k in range(3):
            a = math.radians(90 + 120*k); px, py = x + 55*math.cos(a), 55*math.sin(a)
            bolt = cq.Workplane().add(run((px, py, z(55)), (px, py, z(118)), 10)).union(
                cq.Workplane().add(run((px, py, z(116)), (px, py, z(132)), 18)))
            drill(g, f"End cap bolt {end}{tag}{k+1}", bolt, STEEL, (.3, .3, .3))
        fit(g, f"Locking plate {end}{tag}", cq.Workplane().add(run((x, 0, z(110)), (x, 0, z(116)), 82)), STEEL, (.6, .6, .6))
        am = math.radians(11.5)
        for row, rs in (("outboard", 1), ("inboard", -1)):
            apex = 4 - 476.0
            band = lambda t0, t1, dr: [(t0*math.cos(am), t0*math.sin(am)+dr), (t1*math.cos(am), t1*math.sin(am)+dr)]
            pts = band(483, 543, 2) + band(483, 543, -2)[::-1]
            cage = revolve_z([(sz*(ZJ + rs*(apex + h)), rad) for h, rad in pts], x=x)
            fit(g, f"Roller cage {end}{tag} {row}", cage, ("Pressed steel", 7850), (.3, .7, .4))
        for dx, side_tag in ((-150, "inner"), (150, "outer")):
            px = x + dx
            bolt = cq.Workplane().add(run((px, -184, sz*ZJ), (px, -125, sz*ZJ), 8)).union(
                cq.Workplane().add(run((px, -184, sz*ZJ), (px, -175, sz*ZJ), 15)))
            drill(f"Side frame assembly {tag}", f"Key bolt {end}{tag} {side_tag}", bolt, STEEL, (.3, .3, .3))
