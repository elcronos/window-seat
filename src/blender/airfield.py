"""The world outside until the cloud closes in: runway, airport, and the countryside beyond the fence.

    python src/blender/airfield.py view|fisheye [first last [folder [width samples [every]]]]

"view" renders what the camera sees behind the wing. It is small, because the lens is focused on the wet glass and
the renderer blurs it into large discs. "fisheye" renders the half-dome that each raindrop refracts. With "every" above
1, frames are skipped and the renderer blends the two nearest ones. Raindrops are tiny, so 2 is plenty for them.
Lamps are left out of the camera view and written to work/lamps.f32, so the lens can draw each one as a clean disc.
"""

import math
import os
import sys
import time
from pathlib import Path

import bpy  # isort: skip  (the bmesh and mathutils modules exist only once bpy is loaded)
import bmesh
import mathutils
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import timeline as TL
from exr import read_exr
from paths import WORK

MODE = sys.argv[1] if len(sys.argv) > 1 else "view"
LAST = math.ceil((TL.T_CLOUD + 1.2) * TL.FPS) + 2  # nothing outside is visible after this frame
FIRST_FRAME = int(sys.argv[2]) if len(sys.argv) > 2 else 0
LAST_FRAME = min(LAST, int(sys.argv[3])) if len(sys.argv) > 3 else LAST
OUT = Path(sys.argv[4]) if len(sys.argv) > 4 else WORK / "outside"
WIDTH = int(sys.argv[5]) if len(sys.argv) > 5 else {"view": 416, "fisheye": 192}[MODE]
SAMPLES = int(sys.argv[6]) if len(sys.argv) > 6 else 10
EVERY = int(sys.argv[7]) if len(sys.argv) > 7 else {"view": 1, "fisheye": 2}[MODE]
OUT.mkdir(parents=True, exist_ok=True)

EYE = 3.7  # height of the cabin origin above the runway with the wheels down
HAZE = (0.70, 0.775, 0.86)
RUNWAY = (-400, 2500)
rng = np.random.default_rng(3)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.edit.keyframe_new_interpolation_type = "LINEAR"
scene = bpy.context.scene
S = TL.state(np.arange(-1, LAST + 2) / TL.FPS)  # row k is frame k - 1


# ---------------------------------------------------------------------------------------------------------------
# materials: every one of them fades into the same haze with distance
# ---------------------------------------------------------------------------------------------------------------
def haze_group():
    g = bpy.data.node_groups.new("Haze", "ShaderNodeTree")
    g.interface.new_socket("Surface", in_out="INPUT", socket_type="NodeSocketShader")
    g.interface.new_socket("Surface", in_out="OUTPUT", socket_type="NodeSocketShader")
    n, link = g.nodes.new, g.links.new
    inp, out = n("NodeGroupInput"), n("NodeGroupOutput")
    path = n("ShaderNodeLightPath")
    mul = n("ShaderNodeMath")
    mul.operation = "MULTIPLY"
    link(path.outputs["Ray Length"], mul.inputs[0])
    for k in range(len(S["haze"])):
        mul.inputs[1].default_value = -float(S["haze"][k])
        mul.inputs[1].keyframe_insert("default_value", frame=k - 1 + 10)
    exp = n("ShaderNodeMath")
    exp.operation = "EXPONENT"
    link(mul.outputs[0], exp.inputs[0])
    inv = n("ShaderNodeMath")
    inv.operation = "SUBTRACT"
    inv.inputs[0].default_value = 1
    link(exp.outputs[0], inv.inputs[1])
    cam = n("ShaderNodeMath")
    cam.operation = "MULTIPLY"
    link(inv.outputs[0], cam.inputs[0])
    link(path.outputs["Is Camera Ray"], cam.inputs[1])
    glow, mix = n("ShaderNodeEmission"), n("ShaderNodeMixShader")
    glow.inputs[0].default_value = (*HAZE, 1)
    link(cam.outputs[0], mix.inputs[0])
    link(inp.outputs[0], mix.inputs[1])
    link(glow.outputs[0], mix.inputs[2])
    link(mix.outputs[0], out.inputs[0])
    return g


HAZE_GROUP = haze_group()


def material(name, color=(0.5, 0.5, 0.5), rough=0.6, glow=None, strength=0.0, build=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    out = next(n for n in nt.nodes if n.type == "OUTPUT_MATERIAL")
    b = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = rough
    if glow:
        b.inputs["Emission Color"].default_value = (*glow, 1)
        b.inputs["Emission Strength"].default_value = strength
    if build:
        build(nt, b)
    h = nt.nodes.new("ShaderNodeGroup")
    h.node_tree = HAZE_GROUP
    nt.links.new(b.outputs[0], h.inputs[0])
    nt.links.new(h.outputs[0], out.inputs[0])
    if not strength:  # the haze only glows for the camera: without this, Cycles treats every triangle as a lamp
        m.cycles.emission_sampling = "NONE"
    return m


def patchy(c0, c1, scale, detail=5, rough=(0.2, 0.5), bump=0.0, stretch=(1, 1, 1)):
    """Two colours mixed by noise. The same noise drives roughness, so wet patches shine."""

    def build(nt, b):
        link = nt.links.new
        tc, mp, n = [nt.nodes.new("ShaderNode" + k) for k in ("TexCoord", "Mapping", "TexNoise")]
        mp.inputs["Scale"].default_value = stretch
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = detail
        n.inputs["Roughness"].default_value = 0.6
        link(tc.outputs["Object"], mp.inputs[0])
        link(mp.outputs[0], n.inputs["Vector"])
        r = nt.nodes.new("ShaderNodeValToRGB")
        r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = 0.36, 0.66
        r.color_ramp.elements[0].color, r.color_ramp.elements[1].color = (*c0, 1), (*c1, 1)
        link(n.outputs[0], r.inputs[0])
        link(r.outputs[0], b.inputs["Base Color"])
        q = nt.nodes.new("ShaderNodeMapRange")
        for k, v in zip((1, 2, 3, 4), (0.35, 0.65, *rough)):
            q.inputs[k].default_value = v
        link(n.outputs[0], q.inputs[0])
        link(q.outputs[0], b.inputs["Roughness"])
        if bump:
            bp = nt.nodes.new("ShaderNodeBump")
            bp.inputs["Strength"].default_value = bump
            bp.inputs["Distance"].default_value = 0.05
            link(n.outputs[0], bp.inputs["Height"])
            link(bp.outputs[0], b.inputs["Normal"])

    return build


# ---------------------------------------------------------------------------------------------------------------
# geometry helpers: static geometry is collected and merged into one mesh, which keeps Cycles quick
# ---------------------------------------------------------------------------------------------------------------
static = {}


def add(verts, faces, m):
    v, f = static.setdefault(m.name, ([], []))
    o = len(v)
    v.extend(verts)
    f.extend(tuple(i + o for i in q) for q in faces)


def quad(x0, x1, y0, y1, z, m):
    add([(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], [(0, 1, 2, 3)], m)


BOX = [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]


def corners(x0, x1, y0, y1, z0, z1):
    return [(x, y, z) for z in (z0, z1) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))]


def box(x0, x1, y0, y1, z0, z1, m):
    add(corners(x0, x1, y0, y1, z0, z1), BOX, m)


def strip(points, width, z, m):
    """A flat ribbon along a polyline: roads."""
    p = np.array(points, float)
    d = np.gradient(p, axis=0)
    n = np.stack([-d[:, 1], d[:, 0]], 1) / np.linalg.norm(d, axis=1)[:, None]
    a, b = p + n * width / 2, p - n * width / 2
    v = [(*q, z) for q in a] + [(*q, z) for q in b]
    k = len(p)
    add(v, [(i, i + 1, k + i + 1, k + i) for i in range(k - 1)], m)


def blob(x, y, rx, ry, z, m, n=22):
    """An irregular flat puddle or pond."""
    a = np.linspace(0, 2 * np.pi, n, endpoint=False)
    r = (
        1
        + 0.22 * np.sin(2 * a + rng.uniform(0, 6))
        + 0.12 * np.sin(3 * a + rng.uniform(0, 6))
        + rng.normal(0, 0.04, n)
    )
    add([(x + rx * k * math.cos(t), y + ry * k * math.sin(t), z) for t, k in zip(a, r)], [tuple(range(n))], m)


def mesh_object(name, parts, location=(0, 0, 0)):
    """One object out of [(verts, faces, material), ...]."""
    me = bpy.data.meshes.new(name)
    v, f, idx = [], [], []
    for verts, faces, m in parts:
        if m.name not in me.materials:
            me.materials.append(m)
        o = len(v)
        v += verts
        f += [tuple(i + o for i in q) for q in faces]
        idx += [me.materials.find(m.name)] * len(faces)
    me.from_pydata(v, [], f)
    me.polygons.foreach_set("material_index", idx)
    ob = bpy.data.objects.new(name, me)
    ob.location = location
    scene.collection.objects.link(ob)
    return ob


def drive(ob, x, y, vx, vy=0.0, z=0.0):
    """Constant speed from the first frame to the last."""
    for k in (-1, LAST + 1):
        t = k / TL.FPS
        ob.location = (x + vx * t, y + vy * t, z)
        ob.keyframe_insert("location", frame=k + 10)


# ---------------------------------------------------------------------------------------------------------------
# lamps
# ---------------------------------------------------------------------------------------------------------------
lamps = []  # x y z  r g b  power glint  vx vy  period duty phase  beam
WARM, COOL, AMBER = (1, 0.93, 0.80), (0.93, 0.97, 1.0), (1, 0.62, 0.28)
BLUE, RED, GREEN = (0.06, 0.16, 1.0), (1, 0.05, 0.03), (0.05, 1.0, 0.35)
globes = {}


def lamp(p, color, power, glint, v=(0, 0), blink=(0, 1, 0), beam=0, globe=None):
    """power: how bright the lens sees it. glint: how bright a raindrop sees it. globe: light the wet ground too."""
    lamps.append([*p, *color, power, glint, *v, *blink, beam])
    if globe:
        radius, strength = globe
        key = (color, radius)
        if key not in globes:
            me = bpy.data.meshes.new("globe")
            bm = bmesh.new()
            bmesh.ops.create_uvsphere(bm, u_segments=8, v_segments=6, radius=radius)
            bm.to_mesh(me)
            bm.free()
            me.materials.append(material(f"globe{len(globes)}", (1, 1, 1), 0.5, color, strength))
            globes[key] = me
        ob = bpy.data.objects.new("globe", globes[key])
        ob.location = p
        ob.visible_camera = False
        scene.collection.objects.link(ob)


# ---------------------------------------------------------------------------------------------------------------
# the airport
# ---------------------------------------------------------------------------------------------------------------
asphalt = material(
    "asphalt", build=patchy((0.030, 0.031, 0.034), (0.062, 0.063, 0.066), 0.35, 8, (0.10, 0.30), 0.10, (0.15, 1, 1))
)
concrete = material("concrete", build=patchy((0.13, 0.13, 0.125), (0.21, 0.21, 0.20), 0.12, 8, (0.12, 0.4), 0.06))
grass = material(
    "grass", build=patchy((0.035, 0.052, 0.017), (0.095, 0.105, 0.036), 0.05, 12, (0.75, 0.95), 0.4, (0.5, 1, 1))
)
paint = material("paint", (0.55, 0.55, 0.55), 0.35)
yellow = material("yellow", (0.55, 0.36, 0.03), 0.4)
water = material("water", (0.035, 0.045, 0.050), 0.04)
wall = [
    material("wall%d" % i, c, 0.6)
    for i, c in enumerate([(0.46, 0.47, 0.48), (0.33, 0.35, 0.38), (0.38, 0.26, 0.19), (0.50, 0.46, 0.38)])
]
roof = [
    material("roof%d" % i, c, 0.45)
    for i, c in enumerate([(0.22, 0.23, 0.25), (0.20, 0.09, 0.06), (0.10, 0.10, 0.11), (0.27, 0.15, 0.10)])
]
glass = material("glass", (0.05, 0.07, 0.085), 0.08, (1, 0.86, 0.62), 0.10)
lit = material("lit", (0.5, 0.5, 0.5), 0.5, (1, 0.80, 0.52), 2.6)
rooms = [
    material("room%d" % i, (0.5, 0.5, 0.5), 0.5, c, e)
    for i, (c, e) in enumerate(
        [((1, 0.80, 0.52), 0.8), ((0.95, 0.96, 0.90), 1.15), ((1, 0.90, 0.74), 1.7), ((1, 0.82, 0.56), 2.4)]
        + [((1, 0.88, 0.68), 3.1)]
    )
]
dark = material("dark", (0.03, 0.03, 0.03), 0.6)
sign_yellow = material("sign_yellow", (0.8, 0.6, 0.05), 0.5, (1, 0.72, 0.08), 3.2)
sign_red = material("sign_red", (0.7, 0.05, 0.03), 0.5, (1, 0.06, 0.04), 2.6)
skin = material("skin", (0.66, 0.67, 0.69), 0.18)

x0, x1 = RUNWAY
quad(x0, x1, -30, 22.5, 0, asphalt)
quad(x0, x1, 22.5, 30, -0.01, asphalt)
quad(x0 - 900, 5200, 30, 2600, -0.05, grass)
quad(x0, x1, 20.6, 21.6, 0.012, paint)  # edge stripe
for i in range(int(x0 / 50), int(x1 / 50)):
    quad(i * 50, i * 50 + 30, -0.45, 0.45, 0.012, paint)
quad(x0, 1420, 98, 121, 0.0, concrete)  # parallel taxiway
quad(x0, 1420, 109.3, 109.7, 0.012, yellow)
for x in (230, 700, 1396):  # links between runway and taxiway
    quad(x, x + 24, 22, 99, 0.005, concrete)
    quad(x + 11.8, x + 12.2, 30, 98, 0.014, yellow)
quad(-160, 1330, 175, 330, 0.0, concrete)  # apron
for x, w in ((60, 26), (560, 26), (1080, 26)):
    quad(x, x + w, 120, 176, 0.004, concrete)
for _ in range(90):  # standing water in the grass
    x, y = rng.uniform(x0, 1500), rng.choice([rng.uniform(34, 94), rng.uniform(125, 172)])
    blob(x, y, rng.uniform(1.5, 8), rng.uniform(0.6, 2.2), -0.03, water)

for x in np.arange(x0, x1, 60):
    lamp((x, 24.0, 0.32), WARM, 0.66, 39, globe=(0.22, 260))
for x in np.arange(x0, 1420, 30):
    lamp((x, 96.6, 0.35), BLUE, 0.33, 3.8, globe=(0.10, 120))
    lamp((x + 15, 122.5, 0.35), BLUE, 0.33, 3.8, globe=(0.10, 120))
for k, x in enumerate((206, 270, 676, 740, 1372, 1436)):  # taxiway signs
    y = 44 + 3 * (k % 2)
    box(x, x + 0.3, y, y + 3.4, 0.35, 1.35, sign_yellow if k % 2 else sign_red)
for i, c in enumerate((WARM, WARM, RED, RED)):  # approach slope lights
    lamp((420, 36 + i * 9, 0.6), c, 0.9 if c == WARM else 0.8, 30, globe=(0.22, 230))

# ---- buildings ----
dice = np.random.default_rng(8)  # for the details, so that adding some does not move the rest of the airfield
frame = material("frame", (0.10, 0.105, 0.115), 0.4)
shutter = [material("shutter%d" % i, c, 0.5) for i, c in enumerate([(0.24, 0.25, 0.27), (0.17, 0.19, 0.22)])]
inside = [material("inside%d" % i, (0.5, 0.5, 0.5), 0.5, (0.93, 0.97, 1.0), e) for i, e in enumerate((0.22, 0.75))]


def window(x0, x1, z0, z1, y, m, panes=2, sill=None):
    """Glass in a wall that faces the runway, in a frame that stands out from it. sill: height of a crossbar."""
    add([(x0, y - 0.05, z0), (x1, y - 0.05, z0), (x1, y - 0.05, z1), (x0, y - 0.05, z1)], [(0, 1, 2, 3)], m)
    for x in np.linspace(x0, x1, panes + 1):
        box(x - 0.13, x + 0.13, y - 0.3, y, z0 - 0.13, z1 + 0.13, frame)
    for z in (z0, z1) if sill is None else (z0, sill, z1):
        box(x0, x1, y - 0.3, y, z - 0.13, z + 0.13, frame)


# Terminal. A room is lit or not, and has one window per bay of ten metres, with a solid pier between them.
box(40, 640, 338, 392, 0, 17, wall[0])
for floor, busy in enumerate((0.35, 0.80, 0.55)):
    room = 0
    while room < 118:
        bays, level = int(rng.integers(2, 9)), rng.random()
        light = int(rng.integers(3)) if level < busy else None
        for i in range(room + room % 2, min(118, room + bays), 2):
            x = 42 + i * 5
            own = dice.random()  # people switch lamps on and off, and lower blinds
            m = glass if light is None or own < 0.10 else rooms[min(4, light + int(own * 3))]
            if floor == 0 and own < 0.62:  # the ground floor is mostly baggage doors
                box(x + 1, x + 7, 337.8, 338, 0, 4.4, shutter[int(own * 9) % 2])
            elif floor == 0:
                window(x + 1.2, x + 6.4, 0.9, 4.1, 338, m)
            elif floor == 1:
                window(x + 0.6, x + 7.0, 6.6, 11.6, 338, m, 3, 9.9)
                if own > 0.86:
                    box(x + 0.6, x + 7.0, 337.8, 337.94, 11.6 - 5 * (own - 0.62), 11.6, wall[3])
            else:
                window(x + 1.0, x + 3.0, 13.6, 15.5, 338, m, 1)
                window(x + 4.6, x + 6.6, 13.6, 15.5, 338, m if own > 0.3 else glass, 1)
        room += bays
box(25, 655, 328, 396, 17, 18.4, roof[0])
for x in np.arange(52, 640, 10):  # columns under the edge of the roof
    box(x - 0.35, x + 0.35, 329.4, 330.1, 0, 17, wall[0])
for x in np.arange(70, 620, 46):  # plant on the roof
    x, w = x + dice.uniform(0, 26), dice.uniform(5, 15)
    box(x, x + w, 350, 360, 18.4, 18.4 + dice.uniform(1.6, 4.2), wall[1])
box(296, 384, 334, 392, 18.4, 25.5, wall[0])  # the main hall stands higher
for i in range(8):
    window(299.4 + i * 10.6, 306.2 + i * 10.6, 20.0, 24.2, 334, rooms[2 + (i * 5) % 3], 3)
box(292, 388, 330, 394, 25.5, 26.6, roof[0])
box(764, 776, 356, 368, 0, 46, wall[0])  # control tower
for z in range(5, 44, 6):
    window(767.6, 772.4, z, z + 2.6, 356, rooms[1] if dice.random() < 0.6 else glass)
box(759.5, 780.5, 351.5, 372.5, 46, 51, glass)
for x in np.linspace(759.5, 780.5, 8):
    box(x - 0.15, x + 0.15, 351.2, 351.5, 46, 51, frame)
box(758, 782, 350, 374, 51, 53, roof[0])
lamp((770, 362, 57), RED, 26, 16, blink=(1.5, 0.5, 0.2), globe=(0.16, 200))

# Hangars: sliding doors with windows in them, daylight strips above, offices in between. One of them is open.
OPEN = 990
for i, x in enumerate((880, 990, 1105, 1215)):
    m = wall[1 - i % 2]
    if x == OPEN:
        for a, b, z0, z1 in ((0, 8, 0, 24), (80, 88, 0, 24), (8, 80, 18, 24)):
            box(x + a, x + b, 345, 430, z0, z1, m)
        box(x + 8, x + 80, 424, 430, 0, 18, inside[0])
        for k in range(3):  # rows of lamps under its roof
            for a in range(12, 78, 11):
                quad(x + a, x + a + 6, 360 + 20 * k, 363 + 20 * k, 17.6, inside[1])
    else:
        box(x, x + 88, 345, 430, 0, 24, m)
    for k in range(8):
        if x == OPEN and 2 <= k <= 5:
            continue
        a = x + 8 + 9 * k
        box(a + 0.15, a + 8.85, 344.2 + 0.4 * (k % 2), 345, 0, 18, shutter[i % 2])
        window(a + 1.9, a + 7.1, 9.2, 12.4, 344.2 + 0.4 * (k % 2), inside[k * (i + 2) % 3 % 2], 2)
    for k in range(9):
        window(x + 4.2 + 9 * k, x + 11.0 + 9 * k, 19.6, 22.4, 345, inside[0], 3)
    if i < 3:  # offices
        a, b = x + 88, (990, 1105, 1215)[i]
        box(a, b, 352, 380, 0, 10.4, wall[0])
        for z in (1.4, 6.4):
            for k in range(int((b - a - 2) / 7)):
                lit_up = dice.random() < 0.6
                window(a + 2 + 7 * k, a + 6.2 + 7 * k, z, z + 2.3, 352, rooms[int(dice.integers(4))] if lit_up else glass)
for x in np.arange(-130, 1320, 75):  # flood-light masts
    box(x - 0.18, x + 0.18, 331.8, 332.2, 0, 22, roof[0])
    for dx in (0, 1.2):
        lamp((x + dx, 331, 22), AMBER, 34, 61, globe=(0.35, 160))


# ---------------------------------------------------------------------------------------------------------------
# airliners and service vehicles
# ---------------------------------------------------------------------------------------------------------------
def airliner(tail, cabin_lights=False):
    """Simple, correctly proportioned single-aisle jet. The nose points along -x."""
    fin = material("fin", tail, 0.25)
    n, parts = 24, []
    ring = [(-18.5, 0.05, 1.6), (-17.5, 0.9, 1.2), (-14, 1.95, 0.35), (-10, 2.0, 0), (10, 2.0, 0), (14, 1.7, 0.35)]
    ring += [(17.5, 0.9, 1.1), (19, 0.25, 1.6)]
    v = []
    for px, r, dz in ring:
        for k in range(n):
            a = 2 * math.pi * k / n
            v.append((px, r * math.cos(a), 3.7 + dz * 0.8 + r * math.sin(a)))
    f = [
        (i * n + k, i * n + (k + 1) % n, (i + 1) * n + (k + 1) % n, (i + 1) * n + k)
        for i in range(len(ring) - 1)
        for k in range(n)
    ]
    parts.append((v, f, skin))
    fv = [(12, 5.2), (18.2, 5.2), (19.4, 11.6), (16.6, 11.6)]
    parts.append(
        (
            [(x, y, z) for y in (-0.15, 0.15) for x, z in fv],
            [(0, 1, 2, 3), (4, 5, 6, 7), (0, 3, 7, 4), (1, 2, 6, 5), (2, 3, 7, 6)],
            fin,
        )
    )
    for s in (1, -1):
        w = [(-3.5, 1.9, 2.7), (3.2, 1.9, 2.7), (7.5, 17, 4.1), (6, 17, 4.1)]
        w += [(-3.5, 1.9, 3.2), (3.2, 1.9, 3.0), (7.5, 17, 4.2), (6, 17, 4.2)]
        parts.append(([(x, s * y, z) for x, y, z in w], BOX, skin))
        h = [(14.5, 0.5, 5.0), (18.5, 0.5, 5.0), (20, 6, 5.5), (18.6, 6, 5.5)]
        parts.append(([(x, s * y, z) for x, y, z in h], [(0, 1, 2, 3)], skin))
        e = [
            (-4.2 + dx, s * 5.7 + 1.05 * math.cos(a), 2.0 + 1.05 * math.sin(a))
            for dx in (0, 3.8)
            for a in np.linspace(0, 2 * math.pi, 14, endpoint=False)
        ]
        parts.append((e, [(k, (k + 1) % 14, 14 + (k + 1) % 14, 14 + k) for k in range(14)], skin))
        for x in np.arange(-11.5, 12.5, 0.55):  # cabin windows
            y = s * 1.99
            q = [(x, y, 4.15), (x + 0.26, y, 4.15), (x + 0.26, y, 4.52), (x, y, 4.52)]
            parts.append((q, [(0, 1, 2, 3)], lit if cabin_lights else dark))
    return parts


navy, crimson, teal, orange = (0.02, 0.08, 0.30), (0.45, 0.03, 0.03), (0.02, 0.20, 0.20), (0.5, 0.24, 0.02)
stands = [
    (95, navy),
    (185, crimson),
    (275, teal),
    (365, orange),
    (470, navy),
    (585, (0.10, 0.10, 0.12)),
    (1010, teal),
]
for x, c in stands:
    ob = mesh_object("parked", airliner(c), (x, 300, 0))
    ob.rotation_euler = (0, 0, math.radians(90 + rng.normal(0, 2)))
mesh_object("holding", airliner(crimson), (1180, 109.5, 0)).rotation_euler = (0, 0, math.pi)

# one taxis past while we wait: cabin lit, beacon and strobes flashing
TAXI_X, TAXI_V = 67.0, -4.6
drive(mesh_object("taxiing", airliner(orange, True)), TAXI_X, 109.5, TAXI_V)
v = (TAXI_V, 0)
lamp((TAXI_X - 1, 109.5, 5.9), RED, 7, 14, v, (1.05, 0.13, 0.3))
lamp((TAXI_X + 1, 108.5, 1.5), RED, 5, 10, v, (1.05, 0.13, 0.3))
lamp((TAXI_X + 7, 92.5, 4.2), RED, 1.1, 5, v)
lamp((TAXI_X + 7, 126.5, 4.2), GREEN, 0.6, 3, v)
for ph in (0.0, 1.18):
    lamp((TAXI_X + 7.6, 92.5, 4.2), COOL, 46, 60, v, (1.3, 0.035, ph))
lamp((TAXI_X - 17.6, 109.5, 1.3), COOL, 60, 60, v, beam=1)

van = material("van", (0.6, 0.55, 0.10), 0.35)
truck = [(corners(-3, 3, -1.2, 1.2, 0.5, 2.7), BOX, van), (corners(-4.6, -3, -1.1, 1.1, 0.4, 2.1), BOX, skin)]
for x, y, vx, ph in ((150, 166, 6.5, 0.1), (420, 169, -7.5, 0.5), (700, 166, 5.5, 0.8), (980, 169, -8.0, 0.35)):
    ob = mesh_object("truck", truck)
    drive(ob, x, y, vx)
    ob.rotation_euler = (0, 0, math.pi if vx > 0 else 0)
    nose = 4.6 if vx > 0 else -4.6
    lamp((x, y, 2.95), AMBER, 5, 12, (vx, 0), (0.85, 0.16, ph))
    for dy in (-0.8, 0.8):
        lamp((x + nose, y + dy, 0.8), WARM, 9, 12, (vx, 0), beam=1)
        lamp((x - 0.65 * nose, y + dy, 0.9), RED, 1.0, 4, (vx, 0), beam=-1)
for x in (120, 210, 330, 445, 520, 610, 930):
    box(x, x + 5.5, 286, 288.4, 0.4, 2.6, van if rng.random() > 0.5 else skin)

# ---------------------------------------------------------------------------------------------------------------
# beyond the fence: road with traffic, houses, fields, a pond
# ---------------------------------------------------------------------------------------------------------------
road = material("road", (0.055, 0.056, 0.060), 0.22)
xs = np.linspace(1440, 4600, 60)
main_road = np.stack([xs, 176 + 0.050 * (xs - 1440) + 14 * np.sin((xs - 1440) / 420)], 1)
strip(main_road, 17, 0.02, road)
strip(main_road, 0.5, 0.03, paint)
bend = np.linspace(0, np.pi / 2, 14)  # the main road arrives from the north round a bend
approach = np.stack([1440 - 60 * np.sin(bend), 236 - 60 * np.cos(bend)], 1)
strip(np.concatenate([approach, [[1380, 420], [1380, 900]]]), 17, 0.018, road)
strip([[1478, 172], [1478, 640]], 7, 0.016, road)  # and the side streets start from this one
road_y = lambda x: np.interp(x, main_road[:, 0], main_road[:, 1])
for x in np.arange(1450, 4300, 42):
    y = road_y(x) + 10.5
    box(x - 0.09, x + 0.09, y - 0.09, y + 0.09, 0, 9.5, roof[0])
    lamp((x, y - 1.6, 9.4), WARM, 13, 25)
car_paint = [
    material("car%d" % i, c, 0.2) for i, c in enumerate([(0.6, 0.6, 0.62), (0.05, 0.05, 0.06), (0.3, 0.02, 0.02)])
]
car = lambda m: [
    (corners(-2.2, 2.2, -0.9, 0.9, 0.3, 0.95), BOX, m),
    (corners(-1.3, 1.2, -0.8, 0.8, 0.95, 1.5), BOX, m),
]
# cars start where they need to be for the road to be under them by the time we can see it
for way, lane, x, end in ((1, -4.6, 780.0, 3900), (-1, 4.6, 2350.0, 5300)):
    while x < end:
        x += rng.uniform(26, 78)
        vx = way * 19.0
        y = float(road_y(x + vx * 40)) + lane  # placed for the moment we fly past; the bend is gentle
        slope = float(road_y(x + vx * 40 + 20) - road_y(x + vx * 40 - 20)) / 40
        y0 = y - slope * vx * 40
        drive(mesh_object("car", car(car_paint[rng.integers(3)])), x, y0, vx, slope * vx)
        for dy in (-0.65, 0.65):
            lamp((x + way * 2.2, y0 + dy, 0.65), WARM, 7, 14, (vx, slope * vx), beam=1)
            lamp((x - way * 2.2, y0 + dy, 0.8), RED, 1.1, 5, (vx, slope * vx), beam=-1)

blob(1610, 96, 105, 34, -0.02, water, 40)
blob(2360, 520, 150, 60, -0.02, water, 40)


def house(x, y, facing):
    w, d, h = rng.uniform(9, 15), rng.uniform(8, 11), rng.choice([2.9, 2.9, 5.4])
    m, r, e, up = wall[rng.integers(4)], roof[rng.integers(4)], 0.6, rng.uniform(1.8, 2.8)
    box(x, x + w, y, y + d, 0, h, m)
    a, b, c, q = x - e, x + w + e, y - e, y + d + e
    ridge = [(a, (c + q) / 2, h + up), (b, (c + q) / 2, h + up)]
    v = [(a, c, h), (b, c, h), (b, q, h), (a, q, h), *ridge]
    add(v, [(0, 1, 5, 4), (2, 3, 4, 5), (1, 2, 5), (3, 0, 4)], r)
    for k in range(int(w / 3)):
        if rng.random() < 0.45:
            z = 1.0 + (2.6 if h > 4 and rng.random() < 0.5 else 0)
            xx = x + 1 + k * 3
            add(
                [(xx, y - 0.04, z), (xx + 1.5, y - 0.04, z), (xx + 1.5, y - 0.04, z + 1.2), (xx, y - 0.04, z + 1.2)],
                [(0, 1, 2, 3)],
                lit if rng.random() < 0.6 else glass,
            )


for row in range(7):  # streets of houses, parallel to the main road
    for x in np.arange(1500 + 30 * (row % 2), 3900, 19.5):
        base = road_y(x) + 42 + row * 62
        in_pond = (x - 2360) ** 2 / 190**2 + (base - 520) ** 2 / 100**2 < 1
        in_field = 2560 < x < 2860 or (row > 3 and 1780 < x < 2060)
        if in_pond or in_field or rng.random() < 0.10:
            continue
        house(x + rng.uniform(-2, 2), base + rng.uniform(-2, 3), 0)
    line = np.stack([xs[:46], road_y(xs[:46]) + 34 + row * 62], 1)
    strip(line, 6.5, 0.015, road)
    for x in np.arange(1490 + 17 * row, 3850, 58):
        lamp((x, road_y(x) + 38 + row * 62, 7.0), AMBER if row % 2 else WARM, 7, 16)
fields = [
    material("field%d" % i, build=patchy(a, b, 0.03, 9, (0.7, 0.95), 0.3, (0.3, 1, 1)))
    for i, (a, b) in enumerate(
        [
            ((0.075, 0.095, 0.030), (0.120, 0.135, 0.045)),
            ((0.070, 0.052, 0.034), (0.110, 0.082, 0.052)),
            ((0.110, 0.105, 0.050), (0.160, 0.145, 0.070)),
        ]
    )
]
for i, (a, b, c, d) in enumerate(
    [(2560, 2860, 300, 700), (1780, 2060, 430, 660), (1500, 1980, 720, 1080), (2020, 2620, 730, 1120)]
    + [(2660, 3300, 740, 1100), (1450, 2100, 1110, 1500), (2140, 2900, 1140, 1560), (3340, 4100, 700, 1200)]
):
    quad(a, b, c, d, -0.03 + 0.004 * i, fields[i % 3])

# trees: five clumps of displaced blobs, instanced
clumps = []
for k in range(5):
    leaf = material("leaf%d" % k, tuple(np.array([0.022, 0.034, 0.014]) * rng.uniform(0.7, 1.5)), 0.9)
    me, bm = bpy.data.meshes.new("tree"), bmesh.new()
    for q in range(16):
        r = rng.uniform(1.4, 3.0)
        at = mathutils.Matrix.Translation((rng.normal(0, 1.9), rng.normal(0, 1.9), rng.uniform(3, 11)))
        size = mathutils.Matrix.Diagonal((r, r, r * rng.uniform(0.7, 1.1), 1))
        bmesh.ops.create_icosphere(bm, subdivisions=2, radius=1, matrix=at @ size)
    for v in bm.verts:
        v.co += mathutils.Vector(rng.normal(0, 0.28, 3))
    bm.to_mesh(me)
    bm.free()
    me.materials.append(leaf)
    clumps.append(me)


def tree(x, y, s=None):
    ob = bpy.data.objects.new("tree", clumps[rng.integers(5)])
    s = s or rng.uniform(0.8, 1.7)
    ob.location, ob.scale = (x, y, -1), (s, s, s * rng.uniform(0.9, 1.3))
    ob.rotation_euler = (0, 0, rng.uniform(0, 6.3))
    if (x - 2360) ** 2 / 165**2 + (y - 520) ** 2 / 70**2 > 1:  # not in the pond
        scene.collection.objects.link(ob)


for _ in range(1500):  # the wood behind the airport
    x, y = rng.uniform(x0 - 700, 1480), rng.uniform(470, 760)
    if not (y < 480 and -100 < x < 1350):
        tree(x, y)
for a, b, c, d in ((2550, 2870, 296, 704), (1770, 2070, 426, 664), (1490, 2630, 714, 1110), (2650, 4110, 716, 1190)):
    for x in np.arange(a, b, 6.5):  # hedges around the fields
        for y in (c, d):
            if rng.random() < 0.8:
                tree(x + rng.normal(0, 1), y + rng.normal(0, 1.2), rng.uniform(0.35, 0.9))
for _ in range(900):  # gardens and roadside
    x = rng.uniform(1450, 3900)
    tree(x, road_y(x) + rng.choice([rng.uniform(-34, -14), rng.uniform(26, 470)]), rng.uniform(0.35, 0.95))
for _ in range(60):  # around the pond by the fence
    a = rng.uniform(0, 6.28)
    tree(1610 + 128 * math.cos(a), 96 + 46 * abs(math.sin(a)) + 4, rng.uniform(0.3, 0.7))

# ---------------------------------------------------------------------------------------------------------------
# further out, for the higher part of the climb: a river, a motorway, a village, woods
# ---------------------------------------------------------------------------------------------------------------
bank = [
    (1905, 655),
    (1960, 800),
    (2090, 960),
    (2170, 1130),
    (2110, 1330),
    (2160, 1560),
    (2330, 1790),
    (2420, 2100),
    (2560, 2600),
]
k = np.linspace(0, len(bank) - 1, 60)
river = np.stack([np.interp(k, range(len(bank)), c) for c in zip(*bank)], 1)
river[2:-2] = sum(river[i : len(river) - 4 + i] for i in range(5)) / 5
strip(river, 40, 0.004, water)
for x, y in river[::2]:
    for side in (-1, 1):
        if rng.random() < 0.7:
            tree(x + side * rng.uniform(24, 34), y + rng.uniform(-8, 8), rng.uniform(0.4, 1.0))

mx = np.linspace(1350, 5000, 70)
motorway_y = lambda x: 1096 + 9 * np.sin((x - 1350) / 500)
strip(np.stack([mx, motorway_y(mx)], 1), 24, 0.03, road)
strip(np.stack([mx, motorway_y(mx)], 1), 1.2, 0.04, paint)
for way, lanes, x, end in ((1, (-4, -8), 100.0, 3900), (-1, (4, 8), 2900.0, 6300)):
    while x < end:
        x += rng.uniform(16, 70)
        lane, vx = lanes[int(rng.random() < 0.35)], way * rng.uniform(25, 30)
        y = float(motorway_y(x + vx * 48)) + lane
        drive(mesh_object("car", car(car_paint[rng.integers(3)])), x, y, vx)
        for dy in (-0.65, 0.65):
            lamp((x + way * 2.2, y + dy, 0.65), WARM, 22, 14, (vx, 0), beam=1)
            lamp((x - way * 2.2, y + dy, 0.8), RED, 3.2, 5, (vx, 0), beam=-1)

for row in range(7):  # the village
    for x in np.arange(2620 + 20 * (row % 3), 3560, 21):
        if rng.random() > 0.16:
            house(x + rng.uniform(-3, 3), 1190 + row * 66 + rng.uniform(-4, 4), 0)
    strip([[2600, 1180 + row * 66], [3580, 1180 + row * 66]], 6.5, 0.02, road)
    for x in np.arange(2610 + 23 * (row % 2), 3580, 46):
        lamp((x, 1184 + row * 66, 7.0), AMBER if row % 3 else WARM, 26, 16)
for x in range(4):  # farm sheds with pale roofs
    a, b = 1560 + 62 * x, 760 + 18 * (x % 2)
    box(a, a + 26, b, b + 58, 0, 6, wall[3])
    box(a - 1, a + 27, b - 1, b + 59, 6, 6.5, wall[0])
for _ in range(1100):  # woods
    x, y = rng.uniform(1300, 4200), rng.uniform(1580, 2500)
    if 0.55 * np.sin(x / 190) + 0.55 * np.sin(y / 140 + 1) + 0.3 * np.sin((x + y) / 90) > -0.15:
        tree(x, y, rng.uniform(0.9, 1.9))
for _ in range(260):  # copses and hedgerow trees
    x, y = rng.uniform(1500, 3400), rng.choice([700, 1108, 1130]) + rng.normal(0, 9)
    tree(x, y, rng.uniform(0.4, 1.1))
# beyond that, only the pattern of fields and woods shows through the rain
wood = material("wood", (0.022, 0.034, 0.016), 0.95)
quad(x0 - 900, 11000, 2600, 11000, -0.05, grass)
quad(5200, 11000, 30, 2600, -0.05, grass)
for i in range(70):
    x, y = rng.uniform(1500, 8000), rng.uniform(2620, 7500)
    quad(x, x + rng.uniform(250, 700), y, y + rng.uniform(150, 420), -0.04 + 0.0001 * i, fields[i % 3])
for _ in range(120):
    x, y = rng.uniform(1300, 8500), 2560 + 5000 * rng.random() ** 1.4
    blob(x, y, rng.uniform(80, 420), rng.uniform(25, 110), -0.01, wood, 30)

if MODE == "view":
    np.array(lamps, "f4").tofile(WORK / "lamps.f32")
parts = [(v, f, bpy.data.materials[name]) for name, (v, f) in static.items()]
mesh_object("static", parts)
print(f"{len(lamps)} lamps, {sum(len(p[1]) for p in parts)} static faces, {len(scene.objects)} objects", flush=True)

# ---------------------------------------------------------------------------------------------------------------
# overcast sky, camera, render
# ---------------------------------------------------------------------------------------------------------------
world = bpy.data.worlds.new("overcast")
scene.world = world
world.use_nodes = True
nt = world.node_tree
nt.nodes.clear()
tc, sx, ramp, bg, out = [
    nt.nodes.new("ShaderNode" + k) for k in ("TexCoord", "SeparateXYZ", "ValToRGB", "Background", "OutputWorld")
]
ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[1].position = 0.0, 0.75
ramp.color_ramp.elements[0].color, ramp.color_ramp.elements[1].color = (*HAZE, 1), (0.93, 1.0, 1.09, 1)
nt.links.new(tc.outputs["Generated"], sx.inputs[0])
nt.links.new(sx.outputs[2], ramp.inputs[0])
nt.links.new(ramp.outputs[0], bg.inputs[0])
nt.links.new(bg.outputs[0], out.inputs[0])

lens = bpy.data.cameras.new("camera")
camera = bpy.data.objects.new("camera", lens)
scene.collection.objects.link(camera)
scene.camera = camera
camera.rotation_mode = "QUATERNION"
lens.clip_start, lens.clip_end, lens.sensor_fit = 0.1, 15000, "HORIZONTAL"
V, M = mathutils.Vector, mathutils.Matrix
last_q = None
for k in range(len(S["clock"])):
    g = {n: float(v[k]) for n, v in S.items()}
    p, r = math.radians(g["pitch"]), math.radians(g["roll"])
    fwd, left = V((math.cos(p), 0, math.sin(p))), V((0, 1, 0))
    up = fwd.cross(left)
    y, z = left * math.cos(r) - up * math.sin(r), None
    z = fwd.cross(y)
    aircraft = M((fwd, y, z)).transposed()
    if MODE == "view":
        yaw, aim, cant = (math.radians(g[n]) for n in ("yaw", "aim", "cant"))
        f = V((math.cos(yaw) * math.cos(aim), math.sin(yaw) * math.cos(aim), math.sin(aim)))
        right = f.cross(V((0, 0, 1))).normalized()
        top = right.cross(f)
        rr = right * math.cos(cant) + top * math.sin(cant)
        uu = top * math.cos(cant) - right * math.sin(cant)
        local = M((rr, uu, -f)).transposed()
    else:
        local = M((V((1, 0, 0)), V((0, 0, 1)), V((0, -1, 0)))).transposed()
    q = (aircraft @ local).to_quaternion()
    if last_q and q.dot(last_q) < 0:
        q.negate()
    last_q = q
    base = V((g["runway_x"], 0, EYE + g["height"]))
    camera.location = base + aircraft @ V((g["cam_x"], g["cam_y"], g["cam_z"]))
    camera.rotation_quaternion = q
    camera.keyframe_insert("location", frame=k - 1 + 10)
    camera.keyframe_insert("rotation_quaternion", frame=k - 1 + 10)

scene.render.engine = "CYCLES"
c = scene.cycles
c.samples, c.use_adaptive_sampling, c.adaptive_threshold = SAMPLES, True, 0.03
c.use_denoising = True
c.max_bounces, c.diffuse_bounces, c.glossy_bounces, c.sample_clamp_indirect = 2, 1, 1, 4
scene.render.use_persistent_data = True
scene.view_settings.view_transform = "Raw"
image = scene.render.image_settings
image.file_format, image.color_depth, image.color_mode = "OPEN_EXR", "16", "RGB"
if MODE == "view":
    lens.angle = 2 * math.atan(1920 / 3080)
    scene.render.resolution_x, scene.render.resolution_y = WIDTH, WIDTH * 9 // 16
    scene.render.use_motion_blur, scene.render.motion_blur_shutter = True, 0.30
else:
    lens.type = "PANO"
    lens.panorama_type, lens.fisheye_fov = "FISHEYE_EQUIDISTANT", math.pi
    scene.render.resolution_x = scene.render.resolution_y = WIDTH

tmp = OUT / f"tmp_{MODE}_{os.getpid()}.exr"
scene.render.filepath = str(tmp)
for f in range(FIRST_FRAME - FIRST_FRAME % EVERY, LAST_FRAME, EVERY):
    raw = OUT / f"{MODE}_{f:04d}.f16"
    if raw.exists():
        continue
    t = time.time()
    scene.frame_set(f + 10)
    bpy.ops.render.render(write_still=True)
    read_exr(tmp)[..., :3].astype("f2").tofile(raw.with_suffix(".part"))
    os.replace(raw.with_suffix(".part"), raw)
    print("OUTSIDE", MODE, f, round(time.time() - t, 2), flush=True)
tmp.unlink(missing_ok=True)
