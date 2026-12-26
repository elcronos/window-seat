"""Two shots of the film the way a 3D artist sees them: materials, solids and triangles.

    python src/blender/viewport.py rain|sunset material|solid|triangles first last [folder]

The models, the raindrops and the camera are the ones of the film, so every picture lines up with the finished frame.
The clouds are a volume and have no surface: here they get one, where the density field crosses a threshold.
Needs the water of the shot first: build/film 1 water <first> <end>. render.sh vertical runs all of it.
"""

import math
import sys
import time
from pathlib import Path

import bpy  # isort: skip
import mathutils
import numpy as np
from scipy.interpolate import PchipInterpolator

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import framing
import timeline as TL
from paths import WORK

SHOT, LOOK, FIRST, LAST = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
OUT = Path(sys.argv[5]) if len(sys.argv) > 5 else WORK / "viewport"
START = {"rain": 14, "sunset": 2715}[SHOT]  # the film frame shown first
MARGIN = {"rain": 120, "sunset": 100}[SHOT]
CROP, WIDTH, HEIGHT = 972, 540, 1200  # width of the crop in the 4K picture; size of the result
GREY = 0.225  # the background of the viewport
FAR = {"rain": 1500, "sunset": 9000}[SHOT] * (0.6 if LOOK == "triangles" else 1)  # metres until things fade into it
FLIGHT = (3766, 7223)  # as in film.cpp
FEW = LOOK == "triangles"  # fewer triangles, so that single ones can be seen
OUT.mkdir(parents=True, exist_ok=True)
S = {k: np.broadcast_to(v, (TL.FRAMES,)) for k, v in TL.state(np.arange(TL.FRAMES) / TL.FPS).items()}
LEFT = framing.crop(CROP, MARGIN)

# ---------------------------------------------------------------------------------------------------------------
# the airfield, built by the film's own script up to the point where it adds the sky and the camera
# ---------------------------------------------------------------------------------------------------------------
if SHOT == "rain":
    source = (HERE / "airfield.py").read_text().split("# overcast sky, camera, render")[0].rsplit("# ----", 1)[0]
    arguments, sys.argv = sys.argv, ["airfield.py", "fisheye", "0", "2", str(OUT)]
    exec(compile(source, "airfield.py", "exec"), {"__name__": "airfield", "__file__": str(HERE / "airfield.py")})
    sys.argv = arguments
else:
    bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
import wing_model

WING, CABIN, WATER, FLOOR = 1, 2, 3, 4  # object indices, which the wire colours go by


def mesh(name, verts, triangles, material):
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(verts))
    me.vertices.foreach_set("co", np.asarray(verts, "f4").ravel())
    me.loops.add(triangles.size)
    me.loops.foreach_set("vertex_index", triangles.astype("i4").ravel())
    me.polygons.add(len(triangles))
    me.polygons.foreach_set("loop_start", np.arange(0, triangles.size, 3, dtype="i4"))
    me.update(calc_edges=True)
    me.polygons.foreach_set("use_smooth", np.ones(len(triangles), bool))
    me.materials.append(material)
    return me


def place(name, me, index=0):
    ob = bpy.data.objects.new(name, me)
    ob.pass_index = index
    scene.collection.objects.link(ob)
    return ob


def paint(name, colour):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED").inputs["Base Color"].default_value = (
        *colour,
        1,
    )
    return m


# ---- the wing ----
grid = wing_model.mesh_grid
if FEW:
    keep = {"wing_in": (34, 26), "wing_out": (16, 24), "flap": (18, 18), "winglet": (20, 20), "fair": (12, 14)}
    pick = lambda n, want: np.unique(np.linspace(0, n - 1, min(n, want)).round().astype(int))

    def coarse(name, points, uv, material, smooth=True, flip=False):
        rows, columns = (pick(n, want) for n, want in zip(points.shape[:2], keep.get(name, points.shape[:2])))
        some = np.ix_(rows, columns)
        return grid(name, points[some], uv[some], material, smooth, flip)

    wing_model.mesh_grid = coarse
others = set(scene.objects)
wing_model.build(0.0, float(S["flex"][START + FIRST : START + LAST].mean()))
aboard = [o for o in scene.objects if o not in others]  # everything that moves with the aircraft
for o in aboard:
    o.pass_index = WING

# ---- the window surround: outline and profile from window.h ----
HALF_X, HALF_Z, RADIUS = 0.113, 0.161, 0.086
AWAY = [
    0,
    0.0035,
    0.0050,
    0.0120,
    0.0215,
    0.0255,
    0.0310,
    0.0390,
    0.0600,
    0.0790,
    0.0800,
    0.0812,
    0.0822,
    0.1100,
    0.1500,
    0.2000,
]
DEPTH = [1.9265, 1.9215, 1.9185, 1.8990, 1.8725, 1.8662, 1.8632, 1.8628, 1.8645, 1.8668, 1.8700, 1.8700, 1.8678,
         1.8690, 1.8730, 1.8790]  # fmt: skip
depth = PchipInterpolator(AWAY, DEPTH)


def outline(q, n):
    """n points at distance q around the opening."""
    a = np.linspace(0, 2 * np.pi, n + 1)
    c, s, near, far = np.cos(a), np.sin(a), np.zeros(n + 1), np.full(n + 1, 0.6)
    for _ in range(30):
        m = (near + far) / 2
        x, z = np.abs(c * m) - (HALF_X - RADIUS), np.abs(s * m) - (HALF_Z - RADIUS)
        d = np.where((x > 0) & (z > 0), np.hypot(x, z), np.maximum(x, z)) - RADIUS
        near, far = np.where(d < q, m, near), np.where(d < q, far, m)
    return np.stack([c * near, np.full(n + 1, float(depth(q))), s * near + 0.55], -1)


plastic, rubber = paint("plastic", (0.70, 0.69, 0.665)), paint("rubber", (0.018, 0.018, 0.019))
groove = paint("groove", (0.13, 0.13, 0.125))
for q0, q1, rings, material in [
    (0, 0.0040, 2, rubber),
    (0.0040, 0.0068, 2, plastic),
    (0.0068, 0.0088, 2, groove),
    (0.0088, 0.0792, 9, plastic),
    (0.0792, 0.0818, 2, groove),
    (0.0818, 0.2, 6, plastic),
]:
    points = np.array([outline(q, 104 if FEW else 220) for q in np.linspace(q0, q1, rings)])
    aboard.append(grid("surround", points, np.zeros((*points.shape[:2], 2)), material))
    aboard[-1].pass_index = CABIN

if SHOT == "rain" and FEW:  # the ground is a few huge triangles, so it is drawn as the floor grid of a viewport
    y = np.concatenate([np.arange(6, 62, 4.0), np.arange(62, 180, 8.0), np.arange(180, 430, 16.0)])
    x, y = np.meshgrid(np.arange(-240, 640, 8.0), y, indexing="ij")
    floor = grid("floor", np.stack([x, y, np.full_like(x, 0.02)], -1), np.zeros((*x.shape, 2)), plastic, smooth=False)
    floor.pass_index = FLOOR


# ---- the clouds: rings of triangles that get bigger with distance ----
def clouds(origin):
    from skimage.measure import marching_cubes

    size, layers, dx, dz = 1024, 84, 8.0, 6.0  # as in grid.h
    field = np.fromfile(WORK / "clouds/field.bin", "<i2").reshape(layers, size, size)
    verts, triangles, count = [], [], 0
    for near, far, k in ((0, 1000, 1), (960, 2700, 2), (2620, 6400, 4), (6250, 17000, 8)):
        n, kz = size // k, min(k, 4)
        small = [field[z * kz : (z + 1) * kz].astype("f4").mean(0) for z in range(layers // kz)]
        small = np.stack([a.reshape(n, k, n, k).mean((1, 3)) / 64 for a in small])
        a, b = (
            int(f((origin[0] + v) / (dx * k))) for f, v in ((np.floor, -0.35 * far - 60), (np.ceil, 0.95 * far + 500))
        )
        c, d = (int(f((origin[1] + v) / (dx * k))) for f, v in ((np.floor, -60 if near == 0 else 0), (np.ceil, far)))
        block = small[:, np.arange(c, d + 1) % n][:, :, np.arange(a, b + 1) % n]  # the box repeats in every direction
        block = np.concatenate([block, np.full((1, *block.shape[1:]), -40, "f4")])  # closed at the top
        v, f = marching_cubes(block, level=5.0)[:2]
        p = np.stack([(v[:, 2] + a + 0.5) * dx * k, (v[:, 1] + c + 0.5) * dx * k, (v[:, 0] + 0.5) * dz * kz], 1)
        p -= (*origin, 0)
        middle = p[f].mean(1)
        away = np.hypot(middle[:, 0], middle[:, 1])
        f = f[(away >= near) & (away < far) & (middle[:, 2] > 110) & (middle[:, 1] > -60)]
        used, f = np.unique(f, return_inverse=True)
        verts.append(p[used])
        triangles.append(f.reshape(-1, 3) + count)
        count += len(used)
    return np.concatenate(verts), np.concatenate(triangles)


ORIGIN = (0, 0)
if SHOT == "sunset":
    ORIGIN = (FLIGHT[0] + S["cloud_x"][START], FLIGHT[1] + S["cloud_y"][START])
    place("clouds", mesh("clouds", *clouds(ORIGIN), paint("cloud", (0.86, 0.87, 0.90))))


# ---- the rain: a small dome for every drop, a ribbon for every running one ----
def rain(frame, left, right):
    """The water of a frame, between two positions on the pane in millimetres."""
    raw = (WORK / f"viewport/water_{frame:04d}.bin").read_bytes()
    drops, trails = np.frombuffer(raw, "i4", 2)
    q = np.frombuffer(raw, "f4", drops * 10, 8).reshape(drops, 10)
    at = 8 + drops * 40
    q = q[(q[:, 2] > (0.17 if FEW else 0.12)) & (q[:, 0] > left) & (q[:, 0] < right)]
    verts, triangles, count = [], [], 0
    for some, sides, rings in (
        (q[:, 2] < 0.42, 7, 1 if FEW else 2),
        (q[:, 2] >= 0.42, 9 if FEW else 18, 1 if FEW else 4),
    ):
        if not some.any():
            continue
        a = np.linspace(0, 2 * np.pi, sides, endpoint=False)
        u, v, r, contact, way, stretch, a2, p2, a3, p3 = q[some].T[:, :, None]
        out = r * (1 + a2 * np.cos(2 * a - p2) + a3 * np.cos(3 * a - p3))
        x, y = out * np.cos(a) * stretch, out * np.sin(a) / np.sqrt(stretch)
        x, y = x * np.cos(way) - y * np.sin(way), x * np.sin(way) + y * np.cos(way)
        tall = np.tan(contact / 2) * r
        dome = [np.stack([u + x * k, v + y * k, np.broadcast_to(tall * (1 - k * k), x.shape)], -1)
                for k in np.linspace(1, 1 / rings, rings)]  # fmt: skip
        dome = np.concatenate([*dome, np.stack([u, v, tall], -1)], 1)
        i, each = np.arange(sides), sides * rings + 1
        j, f = (i + 1) % sides, []
        for k in range(rings - 1):
            a0, a1, b0, b1 = i + k * sides, j + k * sides, i + (k + 1) * sides, j + (k + 1) * sides
            f += [np.stack([a0, a1, b1], -1), np.stack([a0, b1, b0], -1)]
        f.append(np.stack([i + (rings - 1) * sides, j + (rings - 1) * sides, np.full(sides, each - 1)], -1))
        f = np.concatenate(f)[None] + np.arange(len(dome))[:, None, None] * each
        verts.append(dome.reshape(-1, 3))
        triangles.append(f.reshape(-1, 3) + count)
        count += len(dome) * each
    for _ in range(trails):
        n = int(np.frombuffer(raw, "i4", 1, at)[0])
        path = np.frombuffer(raw, "f4", n * 4, at + 4).reshape(n, 4)  # u, v, half width, steepness
        at += 4 + n * 16
        if FEW and n > 8:
            path = path[np.linspace(0, n - 1, n // 6 + 4).round().astype(int)]
            n = len(path)
        along = np.gradient(path[:, :2], axis=0)
        along /= np.linalg.norm(along, axis=1)[:, None] + 1e-6
        k, w = np.linspace(-1, 1, 7), path[:, 2:3]
        ribbon = np.stack([path[:, :1] - along[:, 1:] * w * k, path[:, 1:2] + along[:, :1] * w * k,
                           path[:, 3:4] * w * (1 - k * k)], -1)  # fmt: skip
        i = np.arange(n * 7).reshape(n, 7) + count
        a, b, c, d = i[:-1, :-1], i[1:, :-1], i[1:, 1:], i[:-1, 1:]
        verts.append(ribbon.reshape(-1, 3))
        triangles += [np.stack([a, b, c], -1).reshape(-1, 3), np.stack([a, c, d], -1).reshape(-1, 3)]
        count += n * 7
    v = np.concatenate(verts) * 1e-3
    return np.stack([v[:, 0], 1.930 + v[:, 2], 0.55 + v[:, 1]], 1), np.concatenate(triangles)


# ---------------------------------------------------------------------------------------------------------------
# looks: a colour depends only on the way a surface faces, as in a modelling viewport. Nothing casts light.
# ---------------------------------------------------------------------------------------------------------------
class Nodes:
    """Just enough to write shader arithmetic on one line."""

    def __init__(self, tree):
        self.tree = tree

    def __call__(self, kind, *inputs, output=0, **settings):
        n = self.tree.nodes.new("ShaderNode" + kind)
        for k, v in settings.items():
            setattr(n, k, v)
        for socket, v in zip(n.inputs, inputs):
            if hasattr(v, "links"):
                self.tree.links.new(v, socket)
            elif v is not None:
                socket.default_value = v
        return n.outputs[output]

    def maths(self, operation, *inputs, clamp=False):
        return self("Math", *inputs, operation=operation, use_clamp=clamp)

    def blend(self, k, a, b):
        return self("Mix", k, None, None, None, a, b, output=1, data_type="VECTOR")


def shading(n, gain):
    """Three soft studio lights that stay with the camera."""
    facing = n(
        "VectorTransform",
        n("NewGeometry", output="Normal"),
        vector_type="NORMAL",
        convert_from="WORLD",
        convert_to="CAMERA",
    )
    total = 0.24 * gain
    for light, power in (((-0.45, 0.65, -0.61), 0.62), ((0.72, 0.12, -0.68), 0.24), ((0, -0.8, -0.6), 0.10)):
        lit = n("VectorMath", facing, mathutils.Vector(light).normalized(), output="Value", operation="DOT_PRODUCT")
        total = n.maths("ADD", total, n.maths("MULTIPLY", lit, power * gain, clamp=True))
    return total


def finish(n, colour):
    """Fade into the background with distance, and send the colour straight to the camera."""
    near = n.maths("EXPONENT", n.maths("DIVIDE", n("LightPath", output="Ray Length"), -FAR))
    out = next(k for k in n.tree.nodes if k.type == "OUTPUT_MATERIAL")
    n.tree.links.new(n("Emission", n.blend(near, (GREY, GREY, GREY), colour)), out.inputs[0])


def tint(n, colour, shade):
    scaled = n.tree.nodes.new("ShaderNodeVectorMath")
    scaled.operation = "SCALE"
    if hasattr(colour, "links"):
        n.tree.links.new(colour, scaled.inputs[0])
    else:
        scaled.inputs[0].default_value = colour
    n.tree.links.new(shade, scaled.inputs["Scale"])
    return scaled.outputs[0]


def blank(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    for k in [k for k in m.node_tree.nodes if k.type != "OUTPUT_MATERIAL"]:
        m.node_tree.nodes.remove(k)
    return m, Nodes(m.node_tree)


water = paint("water on the pane", (0.62, 0.74, 0.84))
if LOOK == "material":
    for m in bpy.data.materials:
        b = next((k for k in m.node_tree.nodes if k.type == "BSDF_PRINCIPLED"), None) if m.use_nodes else None
        if not b:
            continue
        n, base = Nodes(m.node_tree), b.inputs["Base Color"]
        colour = base.links[0].from_socket if base.links else base.default_value
        colour = tint(n, n("Gamma", colour, 1 / 2.2), shading(n, 1.14))
        if b.inputs["Emission Strength"].default_value > 0.3:  # lit rooms and signs stay lit
            glow = [min(1, x**0.45) * 0.75 for x in b.inputs["Emission Color"].default_value[:3]]
            colour = n("VectorMath", colour, glow, operation="ADD")
        finish(n, colour)
else:
    m, n = blank(LOOK)
    if FEW:
        index = n("ObjectInfo", output="Object Index")
        is_wing, is_floor = (n.maths("COMPARE", index, k, 0.1) for k in (WING, FLOOR))
        line = n("Wireframe", n.maths("MULTIPLY_ADD", is_floor, 1.6, 1.05), use_pixel_size=True)
        wire = n.blend(is_wing, (0.70, 0.72, 0.75), (1.0, 0.56, 0.13))
        finish(n, n.blend(line, tint(n, (0.21, 0.21, 0.215), shading(n, 1.0)), wire))
    else:
        finish(n, tint(n, (0.80, 0.80, 0.80), shading(n, 1.0)))
    bpy.context.view_layer.material_override = m
for m in bpy.data.materials:
    m.cycles.emission_sampling = "NONE"  # everything glows here, and nothing is a lamp

# ---------------------------------------------------------------------------------------------------------------
# camera and render
# ---------------------------------------------------------------------------------------------------------------
world = bpy.data.worlds.new("viewport")
scene.world = world
world.use_nodes = True
next(k for k in world.node_tree.nodes if k.type == "BACKGROUND").inputs[0].default_value = (GREY, GREY, GREY, 1)
aircraft, lens = bpy.data.objects.new("aircraft", None), bpy.data.cameras.new("camera")
camera = bpy.data.objects.new("camera", lens)
for o in (aircraft, camera):
    scene.collection.objects.link(o)
for o in (*aboard, camera):
    o.parent = aircraft
scene.camera = camera
lens.clip_start, lens.clip_end, lens.sensor_fit = 0.02, 40000, "HORIZONTAL"
scene.render.engine = "CYCLES"
c = scene.cycles
c.samples, c.use_adaptive_sampling, c.use_denoising, c.max_bounces, c.use_light_tree = 12, False, False, 0, False
scene.render.use_persistent_data = True
scene.view_settings.view_transform = "Raw"
scene.render.resolution_x, scene.render.resolution_y = WIDTH, HEIGHT
picture = scene.render.image_settings
picture.file_format, picture.color_mode, picture.color_depth = "PNG", "RGB", "8"
V = mathutils.Vector


def pose(x, y, z, at):
    m = mathutils.Matrix((x, y, z)).transposed().to_4x4()
    m.translation = at
    return m


drops = None
for k in range(FIRST, LAST):
    path = OUT / f"{SHOT}_{LOOK}_{k:03d}.png"
    if path.exists():
        continue
    clock, f = time.time(), START + k
    now = {n: float(v[f]) for n, v in S.items()}
    scene.frame_set(f + 10)  # airfield.py starts its animation at frame 10

    pitch, roll, heading = (math.radians(now[n]) for n in ("pitch", "roll", "heading"))
    if SHOT == "rain":
        heading, position = 0, V((now["runway_x"], 0, 3.7 + now["height"]))
    else:
        position = V((FLIGHT[0] + now["cloud_x"] - ORIGIN[0], FLIGHT[1] + now["cloud_y"] - ORIGIN[1], now["cloud_z"]))
    x = V((math.cos(pitch) * math.cos(heading), math.cos(pitch) * math.sin(heading), math.sin(pitch)))
    level = V((-math.sin(heading), math.cos(heading), 0))
    y = level * math.cos(roll) - x.cross(level) * math.sin(roll)
    aircraft.matrix_world = pose(x, y, x.cross(y), position)

    yaw, aim, cant = (math.radians(now[n]) for n in ("yaw", "aim", "cant"))
    ahead = V((math.cos(yaw) * math.cos(aim), math.sin(yaw) * math.cos(aim), math.sin(aim)))
    right = ahead.cross(V((0, 0, 1))).normalized()
    up = right.cross(ahead)
    right, up = right * math.cos(cant) + up * math.sin(cant), up * math.cos(cant) - right * math.sin(cant)
    eye = V((now["cam_x"], now["cam_y"], now["cam_z"]))
    camera.matrix_local = pose(right, up, -ahead, eye)
    focal = framing.FOCAL * (1 + 0.0065 * now["focus"])
    lens.angle = 2 * math.atan(CROP / 2 / focal)
    lens.shift_x = (LEFT[f] + CROP / 2 - framing.WIDE / 2) / CROP

    seen = []  # the part of the pane inside the crop
    for px in (LEFT[f], LEFT[f] + CROP):
        for py in (0, framing.HIGH / 2, framing.HIGH):
            d = ahead + right * ((px - framing.WIDE / 2) / focal) + up * ((framing.HIGH / 2 - py) / focal)
            seen.append((eye.x + d.x * (1.930 - eye.y) / d.y) * 1000)
    me = mesh("rain", *rain(f, min(seen) - 3, max(seen) + 3), water)
    if drops:
        old, drops.data = drops.data, me
        bpy.data.meshes.remove(old)
    else:
        drops = place("rain", me, WATER)
        drops.parent = aircraft
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)
    print("VIEWPORT", SHOT, LOOK, k, round(time.time() - clock, 2), flush=True)
