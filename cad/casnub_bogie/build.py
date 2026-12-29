"""Parametric educational model of a CASNUB 22NLB-type bogie, 20.3 t axle load.

Axes: X along track, Y up (axle centres at Y=0), Z along axles. Units: mm.
Usage: python build.py OUTPUT.step      (needs: pip install cadquery)
NOT an RDSO drawing: values under ASSUMED are estimates, not for manufacture.
"""
import csv, math, sys
import cadquery as cq

# ---- REFERENCE values (from public summaries of CASNUB documents) ----
WHEEL_GAUGE = 1600.0      # between flange backs
TREAD_D = 1000.0
FLANGE_H = 28.5
WHEELBASE = 2000.0
JOURNAL_CTRS = 2260.0
SIDE_BEARER_CTRS = 1474.0
H_OUTER, H_INNER, H_SNUB = 260.0, 262.0, 294.0   # spring free heights
# ---- ASSUMED values (replace from drawings when available) ----
RIM_W = 127.0
JOURNAL_D, SEAT_D, DUST_D, AXLE_D = 144.5, 188.0, 175.0, 165.0
CUP_R = 130.0
SPRINGS = {"Outer": (24.0, 110.0, 4.5), "Inner": (16.0, 66.0, 6.0), "Snubber": (16.5, 96.0, 6.0)}  # bar, mean dia, turns

XA = WHEELBASE / 2; ZJ = JOURNAL_CTRS / 2; ZB = WHEEL_GAUGE / 2
PLANK_TOP = -150.0; BOL_BOT = PLANK_TOP + H_OUTER; BOL_TOP = 350.0
ROOF = 211.0              # pedestal roof above axle centre

STEEL = ("Steel", 7850); CAST = ("Cast steel", 7850); SPRING = ("Spring steel 60Si7", 7850)
RUBBER = ("Elastomer", 1200); BRAKE = ("Cast iron / composite", 7200)
BEARING = ("Bearing steel", 7850)

parts = []  # (group, name, shape, material, rgb)
def add(group, name, shape, mat, rgb):
    shape = shape.val() if isinstance(shape, cq.Workplane) else shape
    parts.append((group, name, shape, mat, rgb))

def box(x0, x1, y0, y1, z0, z1):
    return cq.Workplane().add(cq.Solid.makeBox(x1-x0, y1-y0, z1-z0, cq.Vector(x0, y0, z0)))
def cyl(r, p, d, length):
    return cq.Workplane().add(cq.Solid.makeCylinder(r, length, cq.Vector(*p), cq.Vector(*d)))
def prism(pts, z0, z1):      # X-Y profile extruded along Z
    return cq.Workplane("XY", origin=(0, 0, z0)).polyline(pts).close().extrude(z1 - z0)
def revolve_z(pts, x=0.0):   # (z, r) profile revolved about the axis parallel to Z through (x,0)
    return (cq.Workplane("XZ").polyline([(r, z) for z, r in pts]).close()
            .revolve(360, (0, 0), (0, 1)).translate((x, 0, 0)))
def mz(s):  return s.mirror("XY")
def mx(s):  return s.mirror("YZ")

# ================= 1. WHEELSET =================
def axle():
    half = [(0, AXLE_D/2), (ZB-15, AXLE_D/2), (ZB-15, SEAT_D/2), (975, SEAT_D/2), (975, DUST_D/2),
            (1040, DUST_D/2), (1040, JOURNAL_D/2), (ZJ+90, JOURNAL_D/2), (ZJ+90, 0)]
    pts = [(0, 0)] + half
    a = revolve_z(pts)
    return a.union(mz(a)).clean()

def wheel():                  # +Z wheel; flange back at z = ZB
    s = lambda d: ZB + d
    rt = TREAD_D / 2
    pts = [(s(-10), SEAT_D/2), (s(168), SEAT_D/2), (s(168), 135), (s(105), 155), (s(88), 420),
           (s(RIM_W), 440), (s(RIM_W), rt-4.9), (s(101), rt-1.9), (s(63.5), rt), (s(42), rt+1.1),
           (s(34), rt+3), (s(28), rt+9), (s(21), rt+22), (s(15), rt+FLANGE_H), (s(9), rt+FLANGE_H-1),
           (s(3), rt+22), (s(0), rt+12), (s(0), 440), (s(35), 425), (s(52), 165), (s(-10), 135)]
    return revolve_z(pts)

def bearing():                # centred on z = ZJ, axis through origin
    ti, to = math.tan(math.radians(10)), math.tan(math.radians(13))
    S0, S1 = 476.0, 534.0
    ro0, ro1 = S0*to, S1*to
    half_bore = [(0, ro0), (4, ro0), (62, ro1), (90, ro1)]
    cup = [(ZJ-d, r) for d, r in reversed(half_bore)] + [(ZJ+d, r) for d, r in half_bore[1:]]
    cup += [(ZJ+90, CUP_R), (ZJ-90, CUP_R)]
    out = [("Outer cup", revolve_z(cup))]
    out.append(("Cone spacer", revolve_z([(ZJ-4, JOURNAL_D/2), (ZJ+4, JOURNAL_D/2), (ZJ+4, S0*ti), (ZJ-4, S0*ti)])))
    for sgn, tag in ((1, "outboard"), (-1, "inboard")):
        apex = ZJ + sgn*(4 - S0)
        out.append((f"Cone {tag}", revolve_z([(ZJ+sgn*4, JOURNAL_D/2), (ZJ+sgn*4, S0*ti),
                                              (ZJ+sgn*62, S1*ti), (ZJ+sgn*62, JOURNAL_D/2)])))
        am, h = math.radians(11.5), math.radians(1.5)
        t0, t1 = 489.0, 537.0
        d = cq.Vector(math.sin(am), 0, sgn*math.cos(am))
        roller = cq.Solid.makeCone(t0*math.tan(h), t1*math.tan(h), t1-t0, cq.Vector(0, 0, apex) + d*t0, d)
        for i in range(20):
            out.append((f"Roller {tag} {i+1:02d}", roller.rotate((0, 0, 0), (0, 0, 1), 18*i)))
        out.append((f"Wear ring {tag}", revolve_z([(ZJ+sgn*62, JOURNAL_D/2), (ZJ+sgn*90, JOURNAL_D/2),
                                                   (ZJ+sgn*90, 95), (ZJ+sgn*62, 95)])))
        out.append((f"Seal {tag}", revolve_z([(ZJ+sgn*68, 95), (ZJ+sgn*86, 95), (ZJ+sgn*86, ro1), (ZJ+sgn*68, ro1)])))
    out.append(("End cap", cyl(100, (0, 0, ZJ+90), (0, 0, 1), 20)))
    return out

AX, WH, BRG = axle(), wheel(), bearing()
for x, end in ((XA, "A"), (-XA, "B")):
    g = f"Wheelset {end}"
    add(g, f"Axle {end}", AX.translate((x, 0, 0)), STEEL, (.55, .55, .58))
    for side, f in (("L", lambda s: s), ("R", mz)):
        add(g, f"Wheel {end}{side}", f(WH).translate((x, 0, 0)), STEEL, (.75, .35, .38))
        for n, s in BRG:
            s = s if isinstance(s, cq.Workplane) else cq.Workplane().add(s)
            add(g, f"Bearing {end}{side} - {n}", f(s).translate((x, 0, 0)), BEARING,
                (.9, .75, .25) if n in ("Outer cup", "End cap") else (.85, .85, .9))

# ================= 2. SPRINGS =================
def spring(kind, H):
    d, D, n = SPRINGS[kind]
    run = H - d/2
    helix = cq.Wire.makeHelix(run/n, run, D/2)
    prof = cq.Wire.makeCircle(d/2, helix.positionAt(0), helix.tangentAt(0))
    s = cq.Solid.sweep(cq.Face.makeFromWires(prof), helix, isFrenet=True).moved(cq.Location(cq.Vector(0, 0, d/4)))
    s = s.intersect(cq.Solid.makeBox(2*D, 2*D, H, cq.Vector(-D, -D, 0)))   # ground ends
    return s.rotate((0, 0, 0), (1, 0, 0), -90)                              # axis -> +Y

load_pos = [(x, z) for x in (-150, 0, 150) for z in (-145, 145)]
inner_pos = [(x, z) for x in (-150, 150) for z in (-145, 145)]
snub_pos = [(-190.5, 0), (190.5, 0)]
SP = {"Outer": (spring("Outer", H_OUTER), load_pos), "Inner": (spring("Inner", H_INNER), inner_pos),
      "Snubber": (spring("Snubber", H_SNUB), snub_pos)}
for side, sz in (("L", 1), ("R", -1)):
    for kind, (s, pos) in SP.items():
        for i, (x, dz) in enumerate(pos):
            add(f"Suspension {side}", f"{kind} spring {side}{i+1}",
                s.moved(cq.Location(cq.Vector(x, PLANK_TOP, sz*ZJ + dz))), SPRING,
                {"Outer": (.55, .2, .5), "Inner": (.95, .55, .1), "Snubber": (.1, .6, .65)}[kind])

# ================= 3. FRICTION WEDGES AND LINERS =================
def both_x(s):  return (("+", s), ("-", mx(s)))
for side, sz in (("L", 1), ("R", -1)):
    zc = sz*ZJ; g = f"Suspension {side}"
    wedge = prism([(247, 144), (247, 300), (205, 300), (140, 144)], zc-60, zc+60)
    wedge = wedge.union(cyl(30, (190, 144, zc), (0, -1, 0), 30))          # spigot into snubber spring
    liner = prism([(205, 300), (140, 144), (134, 144), (199, 300)], zc-60, zc+60)
    colliner = box(247, 255, 100, 380, zc-75, zc+75)
    for t, s in both_x(wedge):    add(g, f"Friction wedge {side}{t}", s, CAST, (.95, .2, .15))
    for t, s in both_x(liner):    add(g, f"Bolster slope liner {side}{t}", s, STEEL, (.2, .2, .2))
    for t, s in both_x(colliner): add(g, f"Column wear liner {side}{t}", s, STEEL, (.2, .2, .2))

# ================= 4. ADAPTERS, PADS, SIDE FRAMES =================
keys = []
for x, end in ((XA, "A"), (-XA, "B")):
    for side, sz in (("L", 1), ("R", -1)):
        zc = sz*ZJ
        ad = box(x-120, x+120, 50, 165, zc-80, zc+80).cut(cyl(CUP_R, (x, 0, zc-90), (0, 0, 1), 180))
        add(f"Side frame assembly {side}", f"Adapter {end}{side}", ad, CAST, (.3, .3, .75))
        add(f"Side frame assembly {side}", f"Elastomeric pad {end}{side}", box(x-100, x+100, 165, ROOF, zc-75, zc+75), RUBBER, (.1, .1, .1))
        key = box(x-150, x+150, -165, -140, zc-40, zc+40)
        keys.append((side, key))
        add(f"Side frame assembly {side}", f"Side frame key {end}{side}", key, STEEL, (.9, .5, .1))

outline = [(-1180, -175), (-1134, -175), (-1134, ROOF), (-866, ROOF), (-866, -175), (-820, -175), (-820, 0),
           (-420, -230), (420, -230), (820, 0), (820, -175), (866, -175), (866, ROOF), (1134, ROOF),
           (1134, -175), (1180, -175), (1180, 270), (1110, 285), (420, 450), (-420, 450), (-1110, 285), (-1180, 270)]
tri = [(330, 370), (760, 262), (430, -90)]
for side, sz in (("L", 1), ("R", -1)):
    zc = sz*ZJ
    f = prism(outline, zc-85, zc+85)
    f = f.cut(box(-255, 255, -170, 410, zc-100, zc+100))                  # bolster window
    f = f.cut(prism(tri, zc-100, zc+100)).cut(prism([(-x, y) for x, y in tri], zc-100, zc+100))
    f = f.union(box(-255, 255, -200, -170, zc-215, zc+215))               # spring seat
    for s, k in keys:
        if s == side: f = f.cut(k)
    for x in (420, -420):                                                 # brake hanger brackets
        f = f.union(cyl(22, (x, 380, sz*(ZJ-85)), (0, 0, -sz), 110))
    add(f"Side frame assembly {side}", f"Side frame {side}", f.clean(), CAST, (.27, .47, .7))

add("Bolster group", "Spring plank", box(-250, 250, PLANK_TOP-20, PLANK_TOP, -(ZJ+215), ZJ+215), STEEL, (.45, .4, .35))

# ================= 5. BOLSTER, CENTRE PIVOT, SIDE BEARERS =================
L = ZJ + 215
belly = [(-L, BOL_BOT), (-880, BOL_BOT), (-700, 40), (700, 40), (880, BOL_BOT), (L, BOL_BOT), (L, BOL_TOP), (-L, BOL_TOP)]
b = (cq.Workplane("ZY", origin=(230, 0, 0)).polyline(belly).close().extrude(460))
b = b.cut(box(-200, 200, 65, 320, -690, 690))                             # cored box section
for sz in (1, -1):
    for x in (1, -1):
        pk = prism([(199, 310), (199, 300), (134, 144), (134, 0), (300, 0), (300, 310)], sz*ZJ-65, sz*ZJ+65)
        b = b.cut(pk if x > 0 else mx(pk))
    for x, dz in inner_pos:                                               # 2 mm seat for taller inner spring
        b = b.cut(cyl(sum(SPRINGS["Outer"][:2])/2 + 1, (x, BOL_BOT, sz*ZJ+dz), (0, 1, 0), H_INNER-H_OUTER))
b = b.cut(cyl(25, (0, 300, 0), (0, 1, 0), 60))
add("Bolster group", "Bolster", b.clean(), CAST, (.15, .55, .25))

sphere = cq.Workplane().add(cq.Solid.makeSphere(400, cq.Vector(0, 780, 0), cq.Vector(0, 1, 0),
                                                angleDegrees1=-90, angleDegrees2=90, angleDegrees3=360))
bottom = cyl(200, (0, BOL_TOP, 0), (0, 1, 0), 75).cut(sphere).cut(cyl(25, (0, 340, 0), (0, 1, 0), 120))
top = cyl(160, (0, BOL_TOP, 0), (0, 1, 0), 149).intersect(sphere.union(box(-200, 200, 440, 600, -200, 200)))
top = top.cut(bottom).cut(cyl(25, (0, 340, 0), (0, 1, 0), 200))
top = cq.Workplane().add(max(top.solids().vals(), key=lambda s: s.Volume()))
add("Bolster group", "Centre pivot - bottom", bottom, CAST, (.9, .75, .25))
add("Bolster group", "Centre pivot - top", top, CAST, (.8, .8, .2))
pin = cyl(24, (0, 300, 0), (0, 1, 0), BOL_TOP+149-300).union(cyl(36, (0, BOL_TOP+149, 0), (0, 1, 0), 12))  # head rests on top pivot
add("Bolster group", "Centre pivot pin", pin, STEEL, (.8, .8, .85))
for side, sz in (("L", 1), ("R", -1)):
    z = sz*SIDE_BEARER_CTRS/2
    add("Bolster group", f"Side bearer housing {side}", box(-90, 90, BOL_TOP, 400, z-60, z+60), CAST, (.5, .25, .1))
    add("Bolster group", f"Side bearer pad {side}", box(-75, 75, 400, 435, z-45, z+45), RUBBER, (.1, .1, .1))

# ================= 6. BRAKE GEAR =================
def sector(r0, r1, half_deg, z0, z1):     # annular sector facing -X, about the origin
    a = math.radians(half_deg)
    p = lambda r, t: (-r*math.cos(t), r*math.sin(t))
    return (cq.Workplane("XY", origin=(0, 0, z0)).moveTo(*p(r0, -a)).threePointArc(p(r0, 0), p(r0, a))
            .lineTo(*p(r1, a)).threePointArc(p(r1, 0), p(r1, -a)).close().extrude(z1 - z0))

levers = {end: box(x-30, x+30, -115, 130, -12, 12) for x, end in ((420, "A"), (-420, "B"))}
rod = cyl(18, (-445, -90, 0), (1, 0, 0), 890)
for x, end in ((420, "A"), (-420, "B")):
    g = "Brake gear"
    beam = cyl(40, (x, 0, -985), (0, 0, 1), 1970)
    heads, hangers = [], []
    for side, sz in (("L", 1), ("R", -1)):
        z0, z1 = sorted((sz*(ZB+35), sz*(ZB+120)))
        shoe = sector(506, 540, 14, z0, z1).translate((XA, 0, 0))
        head = sector(540, 575, 11, z0, z1).translate((XA, 0, 0))
        if end == "B": shoe, head = mx(shoe), mx(head)
        hz0, hz1 = sorted((sz*945, sz*965))
        hanger = box(x-32, x+32, 0, 405, hz0, hz1)
        add(g, f"Brake block {end}{side}", shoe, BRAKE, (.15, .15, .15))
        heads.append((side, head)); hangers.append((side, hanger))
    levers[end] = levers[end].cut(rod)
    beam = beam.cut(levers[end])
    for side, sz in (("L", 1), ("R", -1)):
        pin = cyl(22, (x, 380, sz*(ZJ-85)), (0, 0, -sz), 110)
        head, hanger = dict(heads)[side], dict(hangers)[side].cut(pin)
        beam = beam.cut(head).cut(hanger)            # beam is notched to seat the head and hanger
        add(g, f"Brake hanger {end}{side}", hanger, STEEL, (.6, .6, .2))
        add(g, f"Brake head {end}{side}", head, CAST, (.7, .4, .15))
    add(g, f"Brake beam {end}", beam, STEEL, (.95, .6, .1))
    add(g, f"Brake lever {end}", levers[end], STEEL, (.2, .7, .9))
add("Brake gear", "Brake push rod", rod, STEEL, (.8, .1, .5))

def export(path):
    asm = cq.Assembly(name="CASNUB_22NLB_type_bogie")
    groups = {}
    for g, n, s, m, c in parts:
        if g not in groups:
            groups[g] = cq.Assembly(name=g)
        groups[g].add(cq.Workplane().add(s), name=n, color=cq.Color(*c))
    for g in groups.values():
        asm.add(g)
    asm.export(path)
    with open(path.rsplit(".", 1)[0] + "_parts.csv", "w", newline="") as fh:
        w = csv.writer(fh); w.writerow(["Assembly", "Part", "Material", "Density kg/m3", "Mass kg"])
        for g, n, s, m, c in parts:
            w.writerow([g, n, m[0], m[1], round(s.Volume()*m[1]*1e-9, 2)])

if __name__ == "__main__":
    export(sys.argv[1] if len(sys.argv) > 1 else "casnub_bogie.step")
