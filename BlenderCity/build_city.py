"""Low-poly city generator: roads, buildings, a hero car and looping traffic.

Run:  python build_city.py            (needs `pip install bpy`)
  or: blender -b -P build_city.py
Output: city.blend next to this script. Animation: frames 1-240 @ 24 fps, seamless loop.
"""
import math
import os
import random

import bpy
from mathutils import Vector

random.seed(7)
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "city.blend")

# ---- layout ---------------------------------------------------------------
NX, NY = 4, 4          # blocks
BLOCK = 24.0           # block (building plot) size
ROAD = 10.0            # road width
PITCH = BLOCK + ROAD
LANE = 2.2             # lane offset from road centre
FRAMES = 240

# ---- scene reset ----------------------------------------------------------
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.frame_start, scene.frame_end = 1, FRAMES
scene.render.fps = 24
scene.render.resolution_x, scene.render.resolution_y = 1280, 720

coll = bpy.data.collections.new("City")
scene.collection.children.link(coll)


def link(obj, c=None):
    (c or coll).objects.link(obj)
    return obj


def mat(name, rgb, rough=0.9):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*rgb, 1)
    b.inputs["Roughness"].default_value = rough
    m.diffuse_color = (*rgb, 1)
    return m


M = {
    "asphalt": mat("Asphalt", (0.07, 0.07, 0.08)),
    "line": mat("RoadLine", (0.9, 0.8, 0.25)),
    "walk": mat("Sidewalk", (0.55, 0.55, 0.52)),
    "grass": mat("Grass", (0.2, 0.42, 0.18)),
    "glass": mat("Glass", (0.25, 0.4, 0.55), 0.2),
    "tire": mat("Tire", (0.02, 0.02, 0.02)),
    "trunk": mat("Trunk", (0.3, 0.18, 0.08)),
    "leaf": mat("Leaf", (0.1, 0.5, 0.15)),
}
BUILDING_COLS = [(0.75, 0.7, 0.62), (0.6, 0.45, 0.4), (0.5, 0.55, 0.62),
                 (0.82, 0.8, 0.75), (0.45, 0.5, 0.45), (0.7, 0.55, 0.35)]
CAR_COLS = [(0.8, 0.05, 0.05), (0.05, 0.25, 0.8), (0.9, 0.75, 0.05),
            (0.9, 0.9, 0.9), (0.05, 0.55, 0.25), (0.9, 0.4, 0.05),
            (0.15, 0.15, 0.18), (0.55, 0.1, 0.65)]


def box(name, size, loc, material, c=None):
    """Axis-aligned cuboid; size = (x, y, z) full dimensions, loc = centre."""
    me = bpy.data.meshes.new(name)
    sx, sy, sz = (s / 2 for s in size)
    v = [(-sx, -sy, -sz), (sx, -sy, -sz), (sx, sy, -sz), (-sx, sy, -sz),
         (-sx, -sy, sz), (sx, -sy, sz), (sx, sy, sz), (-sx, sy, sz)]
    f = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    me.from_pydata(v, [], f)
    me.update()
    me.materials.append(material)
    for p in me.polygons:
        p.use_smooth = False
    o = bpy.data.objects.new(name, me)
    o.location = loc
    return link(o, c)


# ---- ground, roads, sidewalks, buildings ----------------------------------
# block (i, j) centre
def block_c(i, j):
    return (i * PITCH, j * PITCH)

x_min = -PITCH / 2 - ROAD / 2
x_max = (NX - 1) * PITCH + PITCH / 2 + ROAD / 2
y_min = -PITCH / 2 - ROAD / 2
y_max = (NY - 1) * PITCH + PITCH / 2 + ROAD / 2
mid_x, mid_y = (x_min + x_max) / 2, (y_min + y_max) / 2

box("Ground", (x_max - x_min + 60, y_max - y_min + 60, 0.2), (mid_x, mid_y, -0.2), M["grass"])
box("Asphalt", (x_max - x_min, y_max - y_min, 0.1), (mid_x, mid_y, -0.05), M["asphalt"])

# road centre lines: between blocks and around the edge
xs = [i * PITCH - PITCH / 2 for i in range(NX + 1)]
ys = [j * PITCH - PITCH / 2 for j in range(NY + 1)]
for x in xs:  # dashed centre lines running along Y
    y = y_min + 3
    while y < y_max - 3:
        box("Dash", (0.25, 2.0, 0.02), (x, y + 1, 0.02), M["line"])
        y += 5
for y in ys:
    x = x_min + 3
    while x < x_max - 3:
        box("Dash", (2.0, 0.25, 0.02), (x + 1, y, 0.02), M["line"])
        x += 5

SW = 1.6  # sidewalk width
plot = BLOCK - 2 * SW
for i in range(NX):
    for j in range(NY):
        bx, by = block_c(i, j)
        box(f"Sidewalk_{i}_{j}", (BLOCK, BLOCK, 0.3), (bx, by, 0.05), M["walk"])
        # choose 1 or 2x2 buildings on the plot
        n = random.choice([1, 2, 2])
        cell = plot / n
        for a in range(n):
            for b in range(n):
                px = bx - plot / 2 + cell * (a + 0.5)
                py = by - plot / 2 + cell * (b + 0.5)
                w = cell * random.uniform(0.7, 0.92)
                d = cell * random.uniform(0.7, 0.92)
                h = random.choice([5, 7, 9, 12, 16, 22]) * (1.3 if n == 1 else 1.0)
                col = random.choice(BUILDING_COLS)
                bm = mat(f"Bld_{i}{j}{a}{b}", col)
                box(f"Building_{i}_{j}_{a}{b}", (w, d, h), (px, py, 0.2 + h / 2), bm)
                if random.random() < 0.5:  # stepped roof / rooftop box
                    box("Roof", (w * 0.5, d * 0.5, 1.2), (px, py, 0.2 + h + 0.6), bm)
                # window band (single dark strip each side keeps poly count low)
                box("Windows", (w + 0.06, d * 0.6, h * 0.55), (px, py, 0.2 + h * 0.55), M["glass"])

# low-poly trees on the sidewalk corners
def tree(x, y):
    box("Trunk", (0.35, 0.35, 1.6), (x, y, 1.0), M["trunk"])
    me = bpy.data.meshes.new("Leaf")
    r = 1.1
    me.from_pydata([(r, 0, 0), (0, r, 0), (-r, 0, 0), (0, -r, 0), (0, 0, 2.4)],
                   [], [(0, 1, 2, 3), (0, 4, 1), (1, 4, 2), (2, 4, 3), (3, 4, 0)])
    me.update()
    me.materials.append(M["leaf"])
    o = bpy.data.objects.new("Leaf", me)
    o.location = (x, y, 1.8)
    link(o)

for i in range(NX):
    for j in range(NY):
        bx, by = block_c(i, j)
        o = BLOCK / 2 - 0.7
        for sx, sy in [(-1, -1), (1, -1), (-1, 1), (1, 1)]:
            if random.random() < 0.6:
                tree(bx + sx * o, by + sy * o)

# ---- car builder (front = +Y) ---------------------------------------------
def make_car(name, color, scale=1.0):
    root = bpy.data.objects.new(name, None)
    root.empty_display_type = "ARROWS"
    root.empty_display_size = 0.5
    link(root)
    body_m = mat(f"{name}_paint", color, 0.5)
    parts = [
        box(f"{name}_body", (1.8, 4.0, 0.7), (0, 0, 0.75), body_m),
        box(f"{name}_cabin", (1.5, 2.0, 0.6), (0, -0.2, 1.4), M["glass"]),
        box(f"{name}_roof", (1.5, 1.6, 0.08), (0, -0.2, 1.74), body_m),
    ]
    wheels = []
    for k, (wx, wy) in enumerate([(-0.95, 1.3), (0.95, 1.3), (-0.95, -1.3), (0.95, -1.3)]):
        bpy.ops.mesh.primitive_cylinder_add(vertices=8, radius=0.38, depth=0.3,
                                            rotation=(0, math.pi / 2, 0), location=(wx, wy, 0.38))
        w = bpy.context.active_object
        w.name = f"{name}_wheel{k}"
        w.data.materials.append(M["tire"])
        for c in w.users_collection:
            c.objects.unlink(w)
        link(w)
        wheels.append(w)
    for p in parts + wheels:
        p.parent = root
        p.matrix_parent_inverse = root.matrix_world.inverted()
    root.scale = (scale, scale, scale)
    return root, wheels


# ---- route curves ----------------------------------------------------------
def rounded_rect(hx, hy, r, ccw=True, n_arc=8, n_side=10):
    """Dense polyline of a rounded rectangle centred at origin, starting mid bottom edge."""
    pts = []
    corners = [(hx - r, -hy + r, -90), (hx - r, hy - r, 0), (-hx + r, hy - r, 90), (-hx + r, -hy + r, 180)]
    start = (0.0, -hy)
    pts.append(start)
    for (ccx, ccy, a0) in corners:
        # side towards this corner (straight), then arc
        for k in range(n_arc + 1):
            a = math.radians(a0 + 90 * k / n_arc)
            pts.append((ccx + r * math.cos(a), ccy + r * math.sin(a)))
        # sides are implicit straight lines between arcs; add a mid point for even spacing
        pts.append(None)
    out, prev = [], None
    # fill straight segments with intermediate points for even speed
    seq = [p for p in pts if p]
    dense = []
    for a, b in zip(seq, seq[1:] + seq[:1]):
        d = math.dist(a, b)
        steps = max(1, int(d / 1.5))
        for s in range(steps):
            t = s / steps
            dense.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))
    if not ccw:
        dense = [dense[0]] + dense[:0:-1]
    return dense


def resample(pts, spacing=1.0):
    """Even arc-length resampling of a closed polyline (constant speed along the curve)."""
    loop = pts + [pts[0]]
    seg = [math.dist(a, b) for a, b in zip(loop, loop[1:])]
    total = sum(seg)
    n = max(8, int(total / spacing))
    out, acc, i = [], 0.0, 0
    for k in range(n):
        target = total * k / n
        while acc + seg[i] < target:
            acc += seg[i]
            i += 1
        t = (target - acc) / seg[i]
        a, b = loop[i], loop[i + 1]
        out.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))
    return out, total


def make_route(name, centre, hx, hy, ccw, phase):
    raw = rounded_rect(hx, hy, 6.5, ccw)
    pts, total = resample(raw, 1.0)
    shift = int(phase * len(pts)) % len(pts)
    pts = pts[shift:] + pts[:shift]
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.path_duration = FRAMES
    sp = cu.splines.new("POLY")
    sp.points.add(len(pts) - 1)
    for p, (x, y) in zip(sp.points, pts):
        p.co = (x, y, 0.0, 1.0)
    sp.use_cyclic_u = True
    o = bpy.data.objects.new(name, cu)
    o.location = (centre[0], centre[1], 0)
    link(o)
    return o, total


def drive(car_root, wheels, route, total_len):
    con = car_root.constraints.new("FOLLOW_PATH")
    con.target = route
    con.use_curve_follow = True
    con.forward_axis = "FORWARD_Y"
    con.up_axis = "UP_Z"
    con.use_fixed_location = True
    con.offset_factor = 0.0
    con.keyframe_insert("offset_factor", frame=1)
    con.offset_factor = 1.0
    con.keyframe_insert("offset_factor", frame=FRAMES + 1)
    # wheel spin: distance / radius, over FRAMES
    spin = total_len / 0.38
    for w in wheels:
        w.rotation_mode = "XYZ"
        w.rotation_euler = (0, 0, 0)
        w.keyframe_insert("rotation_euler", index=0, frame=1)
        w.rotation_euler = (spin, 0, 0)
        w.keyframe_insert("rotation_euler", index=0, frame=FRAMES + 1)
        set_linear(w)
    set_linear(car_root)


def set_linear(obj):
    ad = obj.animation_data
    if not ad or not ad.action:
        return
    for fc in iter_fcurves(ad.action):
        for kp in fc.keyframe_points:
            kp.interpolation = "LINEAR"


def iter_fcurves(action):
    if hasattr(action, "fcurves"):
        yield from action.fcurves
        return
    for layer in getattr(action, "layers", []):  # Blender 4.4+ slotted actions
        for strip in layer.strips:
            for bag in strip.channelbags:
                yield from bag.fcurves


# ---- hero car + traffic ----------------------------------------------------
# Right-hand traffic: counter-clockwise loops use the outer lane, clockwise the inner lane.
jobs = []  # (name, centre, half-extent, ccw, phase)
hero_centre = (PITCH * 1.5, PITCH * 1.5)
jobs.append(("Hero", hero_centre, PITCH + LANE, True, 0.0))
jobs.append(("Hero_oncoming", hero_centre, PITCH - LANE, False, 0.35))
jobs.append(("Hero_follow", hero_centre, PITCH + LANE, True, 0.93))
for i in range(NX):
    for j in range(NY):
        if (i, j) in [(1, 1), (2, 1), (1, 2), (2, 2)] and random.random() < 0.5:
            continue
        c = block_c(i, j)
        if random.random() < 0.7:
            jobs.append((f"Car_{i}{j}a", c, PITCH / 2 + LANE, True, random.random()))
        if random.random() < 0.5:
            jobs.append((f"Car_{i}{j}b", c, PITCH / 2 - LANE, False, random.random()))

cars = {}
for k, (name, centre, half, ccw, phase) in enumerate(jobs):
    col = (0.9, 0.1, 0.1) if name == "Hero" else CAR_COLS[k % len(CAR_COLS)]
    route, length = make_route(f"Route_{name}", centre, half, half, ccw, phase)
    car, wheels = make_car(name, col, 1.15 if name == "Hero" else 1.0)
    drive(car, wheels, route, length)
    cars[name] = car

# ---- lighting, world, cameras ---------------------------------------------
sun_d = bpy.data.lights.new("Sun", "SUN")
sun_d.energy = 4.0
sun = bpy.data.objects.new("Sun", sun_d)
sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(35))
link(sun)

world = bpy.data.worlds.new("Sky")
world.use_nodes = True
bg = world.node_tree.nodes["Background"]
bg.inputs["Color"].default_value = (0.55, 0.75, 0.95, 1)
bg.inputs["Strength"].default_value = 1.0
scene.world = world

def camera(name, loc, rot, lens=28, parent=None):
    cd = bpy.data.cameras.new(name)
    cd.lens = lens
    cd.clip_end = 500
    co = bpy.data.objects.new(name, cd)
    co.location = loc
    co.rotation_euler = rot
    link(co)
    if parent:
        co.parent = parent
    return co

# chase cam parented to hero (car faces +Y; camera looks along +Y => rot X=90deg)
chase = camera("Cam_Chase", (0, -7.5, 3.2), (math.radians(78), 0, 0), 30, cars["Hero"])
chase.scale = (1 / 1.15,) * 3
overview = camera("Cam_Overview", (mid_x + 5, y_min - 55, 70), (math.radians(55), 0, 0), 30)
scene.camera = chase

# render settings (low-poly, quick)
for eng in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT"):
    try:
        scene.render.engine = eng
        break
    except TypeError:
        continue
scene.render.image_settings.file_format = "PNG"
scene.frame_set(1)
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print("saved", OUT, "objects:", len(bpy.data.objects), "cars:", len(cars))
