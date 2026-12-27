"""The evening sky at cruise height, baked with Blender's physical sky model.

Writes work/sky/dome.f32 (4096 x 2048, straight up in the first row, the sun in the middle column) and a small copy.
"""

import math
import sys
from pathlib import Path

import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from exr import read_exr
from paths import WORK

OUT = WORK / "sky"
OUT.mkdir(parents=True, exist_ok=True)
W, H = 4096, 2048

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
world = bpy.data.worlds.new("sky")
scene.world = world
world.use_nodes = True
nt = world.node_tree
nt.nodes.clear()
sky, background, output = [nt.nodes.new("ShaderNode" + k) for k in ("TexSky", "Background", "OutputWorld")]
sky.sky_type = "MULTIPLE_SCATTERING"
sky.sun_disc = False  # the renderer draws the sun itself
sky.sun_elevation = math.radians(4)
sky.altitude = 2500
sky.air_density = sky.ozone_density = 1
sky.aerosol_density = 1.3  # a little haze
nt.links.new(sky.outputs[0], background.inputs[0])
nt.links.new(background.outputs[0], output.inputs[0])

lens = bpy.data.cameras.new("camera")
lens.type, lens.panorama_type = "PANO", "EQUIRECTANGULAR"
camera = bpy.data.objects.new("camera", lens)
camera.rotation_euler = (math.pi / 2, 0, 0)
scene.collection.objects.link(camera)
scene.camera = camera

scene.render.engine = "CYCLES"
scene.cycles.samples = 4
scene.cycles.use_denoising = False
scene.cycles.pixel_filter_type = "BOX"
scene.render.resolution_x, scene.render.resolution_y = W, H
scene.view_settings.view_transform = "Raw"
image = scene.render.image_settings
image.file_format, image.color_depth, image.color_mode = "OPEN_EXR", "32", "RGB"
scene.render.filepath = str(OUT / "dome.exr")
bpy.ops.render.render(write_still=True)

dome = read_exr(OUT / "dome.exr")[..., :3].astype("f4")
dome.tofile(OUT / "dome.f32")
dome.reshape(H // 4, 4, W // 4, 4, 3).mean(3).mean(1).tofile(OUT / "dome_small.f32")
(OUT / "dome.exr").unlink()
