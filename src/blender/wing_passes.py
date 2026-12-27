"""Renders the wing once, from one reference camera, as separate passes of light. film.cpp mixes them for each frame.

    python src/blender/wing_passes.py [draft]

  overcast, fog     wet wing under the rain clouds, and inside them
  sky_0 .. sky_4    light from the sky and clouds at five moments (work/wing/around_*.f32, from build/surroundings)
  sun_0 .. sun_9    sunlight of unit strength from ten directions along the flight path
  strobe            the wing-tip strobe
  position          where on the wing each pixel is, so the picture can be bent to follow the camera
  dome_*            the wing as the raindrops see it

Two passes are rendered at full size. The others are rendered at half size and borrow their fine detail.
"""

import math
import os
import sys
import time
from pathlib import Path

import bpy
import cv2
import mathutils
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import wing_model
from exr import read_exr
from paths import WORK

DRAFT = "draft" in sys.argv[1:]
OUT = WORK / "wing"
OUT.mkdir(parents=True, exist_ok=True)
W, H, FOCAL = 4480, 2240, 3080.0
YAW, PITCH = math.radians(71), math.radians(-6.5)
EYE = (-0.25 * math.cos(YAW) + 0.004, 1.930 - 0.25 * math.sin(YAW), 0.505)
FORWARD = mathutils.Vector((math.cos(YAW) * math.cos(PITCH), math.sin(YAW) * math.cos(PITCH), math.sin(PITCH)))
SUNS = np.array([
    [0.026, 0, 0.045], [0.026, 0, 0.080], [0.0265, 0, 0.115], [0.028, 0, 0.150], [0.030, 0, 0.185],
    [0.034, 0, 0.225], [0.050, 0, 0.255], [0.070, 0, 0.275], [0.102, 0, 0.280], [0.135, 0, 0.272],
])  # fmt: skip
SUNS[:, 1] = np.sqrt(1 - (SUNS**2).sum(1))  # so that each has a length of 1
STROBE = (-1.525, 16.32, 0.848)


HEIGHT = np.sin(np.pi / 2 - (np.arange(512) + 0.5) / 512 * np.pi)  # of each row of a sky: 1 is up, 0 the horizon


def layers(brightness, tint):
    """A sky that changes only with height above the horizon."""
    return np.broadcast_to((brightness[:, None] * np.array(tint))[:, None], (512, 1024, 3)).astype("f4")


above, below = np.maximum(HEIGHT, 0), np.minimum(HEIGHT, 0)
OVERCAST = np.where(HEIGHT > 0, 0.56 + 0.44 * above**0.8, 0.115 + 0.30 * np.exp(22 * below))
OVERCAST = layers(OVERCAST, (0.94, 0.99, 1.05))
FOG = layers(0.98 + 0.24 * HEIGHT, (1, 1, 1))
BLACK = np.zeros((512, 1024, 3), "f4")
around = lambda k: np.fromfile(OUT / f"around_{k}.f32", "f4").reshape(512, 1024, 3)


def start(wet, flex=0.62):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    wing_model.build(wet, flex)
    return bpy.context.scene


def surround_with(scene, dome):
    world = bpy.data.worlds.new("around")
    scene.world = world
    world.use_nodes = True
    nt = world.node_tree
    nt.nodes.clear()
    texture, background, output = [
        nt.nodes.new("ShaderNode" + k) for k in ("TexEnvironment", "Background", "OutputWorld")
    ]
    im = bpy.data.images.new("around", 1024, 512, float_buffer=True, is_data=True)
    im.colorspace_settings.name = "Linear Rec.709"
    im.pixels.foreach_set(np.concatenate([dome[::-1], np.ones((512, 1024, 1), "f4")], -1).astype("f4").ravel())
    im.update()
    im.pack()
    texture.image = im
    nt.links.new(texture.outputs[0], background.inputs[0])
    nt.links.new(background.outputs[0], output.inputs[0])


def shine(scene, sun, degrees_wide=0.53):
    light = bpy.data.lights.new("sun", "SUN")
    light.angle, light.energy = math.radians(degrees_wide), 1
    ob = bpy.data.objects.new("sun", light)
    ob.rotation_euler = mathutils.Vector(sun).to_track_quat("Z", "Y").to_euler()
    scene.collection.objects.link(ob)


def camera(scene, w, h, samples, noise=0.012, bounces=4):
    lens = bpy.data.cameras.new("camera")
    ob = bpy.data.objects.new("camera", lens)
    scene.collection.objects.link(ob)
    scene.camera = ob
    ob.location = EYE
    ob.rotation_euler = (-FORWARD).to_track_quat("Z", "Y").to_euler()
    lens.clip_start, lens.sensor_fit, lens.angle = 0.05, "HORIZONTAL", 2 * math.atan(W / 2 / FOCAL)
    c = scene.cycles
    scene.render.engine = "CYCLES"
    c.samples, c.use_adaptive_sampling, c.adaptive_threshold = samples, samples > 1, noise
    c.adaptive_min_samples = min(8, samples)
    c.use_denoising = samples > 1
    c.denoising_input_passes = "RGB_ALBEDO_NORMAL"
    c.max_bounces, c.diffuse_bounces, c.glossy_bounces, c.sample_clamp_indirect = bounces, 2, 3, 10
    scene.render.film_transparent = True
    scene.render.use_persistent_data = True
    scene.render.resolution_x, scene.render.resolution_y = w, h
    scene.view_settings.view_transform = "Raw"
    image = scene.render.image_settings
    image.file_format, image.color_depth, image.color_mode = "OPEN_EXR", "16", "RGBA"
    return ob


def render(scene, name):
    path = OUT / f"{name}.exr"
    scene.render.filepath = str(path)
    t = time.time()
    bpy.ops.render.render(write_still=True)
    print(f"WING {name} {time.time() - t:.0f} s", flush=True)
    pixels = read_exr(path)
    path.unlink()
    return pixels


# ---- bring every pass to full size ----------------------------------------------------------------------------------
def spread(rgb, alpha):
    """Fill the area around the wing with nearby colour, so that scaling does not darken the edges."""
    b, w = cv2.GaussianBlur(rgb * alpha, (0, 0), 4), cv2.GaussianBlur(alpha, (0, 0), 4)
    return np.where(alpha > 0.5, rgb, b / np.maximum(w.reshape(alpha.shape), 1e-4))


def save(name, a, reference=None):
    a = a.astype("f4")
    if a.shape[0] != H:
        colour = spread(a[..., :3] / np.maximum(a[..., 3:4], 1e-3), a[..., 3:4])
        alpha = np.clip(cv2.resize(a[..., 3], (W, H), interpolation=cv2.INTER_CUBIC), 0, 1)[..., None]
        up = np.maximum(cv2.resize(colour, (W, H), interpolation=cv2.INTER_CUBIC), 0)
        if reference is not None:
            r = np.fromfile(OUT / f"{reference}.f16", "f2").reshape(H, W, 4).astype("f4")
            alpha = r[..., 3:4]
            full = spread(r[..., :3] / np.maximum(alpha, 1e-3), alpha).mean(-1, keepdims=True)
            soft = cv2.resize(full, (W // 2, H // 2), interpolation=cv2.INTER_AREA)
            soft = cv2.resize(soft, (W, H), interpolation=cv2.INTER_CUBIC)[..., None]
            if name != "strobe":
                up = up * np.clip((full + 1e-4) / (soft + 1e-4), 0.35, 1.8)
        a = np.concatenate([up * alpha, alpha], -1)
    a.astype("f2").tofile(OUT / f"{name}.part")
    os.replace(OUT / f"{name}.part", OUT / f"{name}.f16")


todo = [("sun_7", 0.35, BLACK, SUNS[7], 20), ("sky_3", 0.35, 3, None, 28)]  # these two at full size, first
todo += [("overcast", 0.9, OVERCAST, None, 24), ("fog", 0.9, FOG, None, 24)]
todo += [(f"sky_{k}", 0.35, k, None, 24) for k in (0, 1, 2, 4)]
todo += [(f"sun_{k}", 0.35, BLACK, SUNS[k], 20) for k in range(10) if k != 7]
todo += [("strobe", 0.6, BLACK, None, 16)]
SUNS.astype("f4").tofile(OUT / "suns.f32")
for i, (name, wet, dome, sun, samples) in enumerate(todo):
    if (OUT / f"{name}.f16").exists():
        continue
    scene = start(wet)
    surround_with(scene, around(dome) if isinstance(dome, int) else dome)
    if sun is not None:
        shine(scene, sun)
    if name == "strobe":
        light = bpy.data.lights.new("strobe", "POINT")
        light.energy, light.shadow_soft_size = 100, 0.02
        ob = bpy.data.objects.new("strobe", light)
        ob.location = STROBE
        scene.collection.objects.link(ob)
    small = 4 if DRAFT else 1 if i < 2 else 2
    camera(scene, W // small, H // small, 8 if DRAFT else samples, 0.012 if i < 2 else 0.015)
    save(name, render(scene, name), None if DRAFT or i < 2 else "sun_7" if name.startswith("sun") else "sky_3")

if not (OUT / "position.f32").exists():
    scene = start(0)
    w, h = W // 2, H // 2
    camera(scene, w, h, 1, bounces=0)
    scene.cycles.pixel_filter_type, scene.cycles.filter_width = "BOX", 0.01
    scene.render.image_settings.color_depth = "32"
    m = bpy.data.materials.new("position")
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    geometry, shift, glow, out = [
        nt.nodes.new("ShaderNode" + k) for k in ("NewGeometry", "VectorMath", "Emission", "OutputMaterial")
    ]
    shift.operation = "ADD"
    shift.inputs[1].default_value = (100, 100, 100)  # keep every value positive
    nt.links.new(geometry.outputs["Position"], shift.inputs[0])
    nt.links.new(shift.outputs[0], glow.inputs[0])
    nt.links.new(glow.outputs[0], out.inputs[0])
    bpy.context.view_layer.material_override = m
    a = render(scene, "position").astype("f4")
    hit = (a[..., 3] > 0.5).astype("u1")
    p = a[..., :3] - 100
    # beyond the outline, repeat the nearest point of the wing
    _, label = cv2.distanceTransformWithLabels(1 - hit, cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL)
    y, x = np.nonzero(hit)
    table = np.zeros((label.max() + 1, 3), "f4")
    table[label[y, x]] = p[y, x]
    p = np.where(hit[..., None] > 0, p, cv2.GaussianBlur(table[label], (0, 0), 6))
    p.astype("f4").tofile(OUT / "position.f32")

for name, dome, sun in (("overcast", OVERCAST, None), ("sky", 3, None), ("sun", BLACK, (0.07, 0.959, 0.275))):
    if (OUT / f"dome_{name}.f32").exists():
        continue
    scene = start(0.5, 0.45)
    surround_with(scene, around(dome) if isinstance(dome, int) else dome)
    if sun is not None:
        shine(scene, sun, 0.526)
    ob = camera(scene, 256, 256, 48, noise=0.01, bounces=3)
    c = scene.cycles
    c.adaptive_min_samples, c.diffuse_bounces, c.glossy_bounces = 0, 4, 4
    ob.data.type, ob.data.panorama_type, ob.data.fisheye_fov = "PANO", "FISHEYE_EQUIDISTANT", math.pi
    ob.data.clip_start = 0.02
    ob.location, ob.rotation_mode = (-0.07, 1.70, 0.51), "QUATERNION"
    ob.rotation_quaternion = mathutils.Matrix(((1, 0, 0), (0, 0, -1), (0, 1, 0))).to_quaternion()
    scene.render.image_settings.color_depth = "32"
    render(scene, f"dome_{name}").astype("f4").tofile(OUT / f"dome_{name}.f32")
