"""Builds the left wing in Blender: slats, spoilers, flaps with their track fairings, winglet, static wicks."""

import math
import sys
from pathlib import Path

import bpy
import mathutils
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from paths import WORK
from wing_shape import *


def mesh_grid(name, P, UV, mat, smooth=True, flip=False):
    n, m, _ = P.shape
    me = bpy.data.meshes.new(name)
    idx = np.arange(n * m).reshape(n, m)
    a, b, c, d = idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]
    F = np.stack([a, b, c, d] if not flip else [a, d, c, b], -1).reshape(-1, 4)
    me.vertices.add(n * m)
    me.vertices.foreach_set("co", P.reshape(-1).astype(np.float32))
    k = len(F)
    me.loops.add(k * 4)
    me.loops.foreach_set("vertex_index", F.reshape(-1).astype(np.int32))
    me.polygons.add(k)
    me.polygons.foreach_set("loop_start", np.arange(0, k * 4, 4, dtype=np.int32))
    uv = me.uv_layers.new(name="UVMap")
    uv.data.foreach_set("uv", UV.reshape(-1, 2)[F.reshape(-1)].reshape(-1).astype(np.float32))
    me.update(calc_edges=True)
    me.validate()
    if smooth:
        me.polygons.foreach_set("use_smooth", np.ones(k, dtype=bool))
    o = bpy.data.objects.new(name, me)
    me.materials.append(mat)
    bpy.context.scene.collection.objects.link(o)
    return o


def img(fn, cs):
    i = bpy.data.images.load(str(WORK / "textures" / fn))
    i.colorspace_settings.name = cs
    return i


def principled(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    return m, nt, [n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"][0]


def wing_material(wet=0.0, pre="wing"):
    m, nt, b = principled(pre)
    L = nt.links.new
    tc_ = nt.nodes.new("ShaderNodeUVMap")

    def tex(fn, cs, interp="Cubic"):
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = img(fn, cs)
        t.interpolation = interp
        t.extension = "EXTEND"
        L(tc_.outputs[0], t.inputs[0])
        return t

    c = tex(pre + "_col.png", "sRGB")
    r = tex(pre + "_rough.png", "Non-Color")
    me = tex("wing_metal.png", "Non-Color") if pre == "wing" else None
    h = tex(pre + "_bump.png", "Non-Color")
    if wet > 0:
        g = nt.nodes.new("ShaderNodeMix")
        g.data_type = "RGBA"
        g.blend_type = "MULTIPLY"
        g.inputs[0].default_value = 1.0
        L(c.outputs[0], g.inputs[6])
        g.inputs[7].default_value = (1 - 0.32 * wet, 1 - 0.31 * wet, 1 - 0.29 * wet, 1)
        L(g.outputs[2], b.inputs["Base Color"])
    else:
        L(c.outputs[0], b.inputs["Base Color"])
    L(r.outputs[0], b.inputs["Roughness"])
    if me:
        L(me.outputs[0], b.inputs["Metallic"])
    bp = nt.nodes.new("ShaderNodeBump")
    bp.inputs["Strength"].default_value = 1.0
    bp.inputs["Distance"].default_value = 0.010
    L(h.outputs[0], bp.inputs["Height"])
    if wet > 0:
        geo = nt.nodes.new("ShaderNodeTexCoord")
        mp = nt.nodes.new("ShaderNodeMapping")
        mp.inputs["Scale"].default_value = (1.0, 9.0, 1.0)
        L(geo.outputs["Object"], mp.inputs[0])
        n = nt.nodes.new("ShaderNodeTexNoise")
        n.inputs["Scale"].default_value = 9
        n.inputs["Detail"].default_value = 6
        n.inputs["Roughness"].default_value = 0.65
        L(mp.outputs[0], n.inputs["Vector"])
        b2 = nt.nodes.new("ShaderNodeBump")
        b2.inputs["Strength"].default_value = 0.5 * wet
        b2.inputs["Distance"].default_value = 0.004
        L(n.outputs[0], b2.inputs["Height"])
        L(bp.outputs[0], b2.inputs["Normal"])
        b.inputs["Coat Weight"].default_value = wet
        b.inputs["Coat Roughness"].default_value = 0.06
        b.inputs["Coat IOR"].default_value = 1.33
        L(b2.outputs[0], b.inputs["Coat Normal"])
        L(bp.outputs[0], b.inputs["Normal"])
    else:
        L(bp.outputs[0], b.inputs["Normal"])
        b.inputs["Coat Weight"].default_value = 0.25
        b.inputs["Coat Roughness"].default_value = 0.12
    return m


def paint_material(name, rgb, rough=0.25, coat=0.6):
    m, nt, b = principled(name)
    b.inputs["Base Color"].default_value = (*rgb, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.08
    return m


def build(wet=0.0, flex=REFERENCE_FLEX, flap_deg=11.0):
    """wet: 0 is dry paint, 1 is covered in a film of rain."""
    WM = wing_material(wet)
    FM = wing_material(wet, "flap")
    U = lambda y: (y - ROOT) / (TIP - ROOT)

    # fixed wing: inboard it stops at the spoilers, ahead of the flaps; outboard it runs the full chord
    def body(y0, y1, ny, send, slow_end, name):
        ys = np.linspace(y0, y1, ny)
        su = send * (0.5 - 0.5 * np.cos(np.linspace(0, np.pi, 150)))[::-1]
        sl = slow_end * (0.5 - 0.5 * np.cos(np.linspace(0, np.pi, 60)))[1:]
        P = []
        V = []
        for y in ys:
            t = thickness(y)
            a = point(np.full_like(su, y), su, upper(su) * t, flex)
            b = point(np.full_like(sl, y), sl, lower(sl) * t, flex)
            end = point(np.array([y]), np.array([send]), np.array([upper(send) * t - 0.004 / chord(y)]), flex)
            P.append(np.concatenate([a, b, end]))
            V.append(
                np.concatenate(
                    [
                        np.stack([np.full_like(su, U(y)), 1 - su], -1),
                        np.stack([np.full_like(sl, U(y)), 1 - sl * 0.9 - 0.05], -1),
                        [[U(y), 1 - send + 0.003]],
                    ]
                )
            )
        return mesh_grid(name, np.array(P), np.array(V), WM, flip=True)

    body(ROOT, 13.06, 420, SPOILER_END, 0.70, "wing_in")
    body(13.06, TIP, 140, 1.0, 1.0, "wing_out")
    # flaps
    for a, b in [(2.15, 6.34), (6.42, 13.0)]:
        ys = np.linspace(a, b, 160)
        th = np.radians(flap_deg)
        P = []
        V = []
        s0 = 0.735
        q = 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, 70))
        for y in ys:
            c = float(chord(y))
            t = float(thickness(y))
            su = s0 + (1 - s0) * q
            zu = upper(su) * t
            nose = np.clip((su - s0) / 0.045, 0, 1)
            zmid = 0.5 * (upper(s0) + lower(s0)) * t
            zu = zmid + (zu - zmid) * np.sqrt(1 - (1 - nose) ** 2)
            zl = lower(su) * t
            zl = zmid + (zl - zmid) * np.sqrt(1 - (1 - nose) ** 2)
            zl = np.minimum(zl, zu - 0.0016 / c * 1.0)
            S = np.concatenate([su[::-1], su[1:]])
            Z = np.concatenate([zu[::-1], zl[1:]])
            hx = s0 + 0.05
            hz = zmid - 0.02
            dx = (S - hx) * c
            dz = (Z - hz) * c
            rx = dx * np.cos(th) + dz * np.sin(th)
            rz = -dx * np.sin(th) + dz * np.cos(th)
            S2 = hx + (rx + 0.17) / c
            Z2 = hz + (rz - 0.052) / c
            P.append(point(np.full_like(S2, y), S2, Z2, flex))
            vv = np.concatenate([q[::-1], q[1:] * 0.97 + 0.01])
            V.append(np.stack([np.full_like(S2, (y - 2.15) / (13.0 - 2.15)), 1 - vv], -1))
        P = np.array(P)
        V = np.array(V)
        mesh_grid("flap", P, V, FM, flip=True)
        for e in (0, -1):  # end caps
            ring = P[e]
            cen = ring.mean(0)
            Q = np.stack([ring, np.repeat(cen[None], len(ring), 0)])
            mesh_grid("cap", Q, np.full((2, len(ring), 2), 0.3), WM, smooth=False, flip=(e == 0))
    # winglet
    LM = paint_material("livery", (0.012, 0.045, 0.11), 0.22)
    WH = paint_material("white", (0.62, 0.63, 0.64), 0.28)
    n = 150
    w = np.linspace(0, 1, n)
    Ltot = 2.75
    R = 0.85
    s_arc = w * Ltot
    slope0 = math.atan(np.tan(np.radians(5.1)) + 2 * flex * 1.0 / (TIP - ROOT))
    cant = np.radians(77)
    arc = R * (cant - slope0)
    phi = np.where(s_arc < arc, slope0 + s_arc / R, cant)
    yy = TIP + np.concatenate([[0], np.cumsum((np.cos(phi)[1:] + np.cos(phi)[:-1]) / 2 * np.diff(s_arc))])
    zz = float(height(TIP, flex)) + np.concatenate(
        [[0], np.cumsum((np.sin(phi)[1:] + np.sin(phi)[:-1]) / 2 * np.diff(s_arc))]
    )
    xl0 = float(leading_edge(TIP))
    c0 = float(chord(np.array(TIP)))
    swp = np.interp(w, [0, 0.12, 0.3, 1], [SWEEP, SWEEP * 1.15, 1.05, 1.25])
    xl = xl0 - np.concatenate([[0], np.cumsum((swp[1:] + swp[:-1]) / 2 * np.diff(s_arc))])
    cc = np.interp(w, [0, 0.25, 0.9, 1.0], [c0, 1.18, 0.58, 0.33])
    tk = np.interp(w, [0, 0.3, 1], [float(thickness(TIP)), 0.95, 0.85])
    s = 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, 90))
    su = s[::-1]
    P = []
    V = []
    tw = np.interp(w, [0, 0.4, 1], [float(twist(TIP)), 0, 0])
    for i in range(n):
        S = np.concatenate([su, s[1:]])
        Z = np.concatenate([upper(su) * tk[i], lower(s[1:]) * tk[i]])
        dx = -(S - 0.25) * cc[i]
        dz = Z * cc[i]
        X = xl[i] - 0.25 * cc[i] + dx * np.cos(tw[i]) + dz * np.sin(tw[i])
        D = dx * np.sin(tw[i]) + dz * np.cos(tw[i])
        P.append(np.stack([X, yy[i] - D * np.sin(phi[i]), zz[i] + D * np.cos(phi[i])], -1))
        V.append(np.stack([np.full_like(S, w[i]), 1 - S], -1))
    P = np.array(P)
    o = mesh_grid("winglet", P, np.array(V), WH, flip=True)
    o.data.materials.append(LM)
    # livery: diagonal colour split on the winglet, evaluated in the shader so the edge is clean
    nt = WH.node_tree
    bs = [n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"][0]
    uvn = nt.nodes.new("ShaderNodeUVMap")
    sx = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(uvn.outputs[0], sx.inputs[0])

    def M(op, a, b_):
        m = nt.nodes.new("ShaderNodeMath")
        m.operation = op
        for k, v in enumerate((a, b_)):
            if hasattr(v, "type") and not isinstance(v, (int, float)):
                nt.links.new(v, m.inputs[k])
            else:
                m.inputs[k].default_value = v
        return m.outputs[0]

    dg = M("SUBTRACT", M("ADD", sx.outputs[0], M("MULTIPLY", sx.outputs[1], 0.17)), 0.455)
    m1 = M("GREATER_THAN", dg, 0.0)
    m2 = M("GREATER_THAN", dg, -0.030)
    m3 = M("GREATER_THAN", dg, -0.016)

    def mixc(f, a, b_):
        g = nt.nodes.new("ShaderNodeMix")
        g.data_type = "RGBA"
        nt.links.new(f, g.inputs[0])
        (
            nt.links.new(a, g.inputs[6])
            if hasattr(a, "type") and not isinstance(a, tuple)
            else setattr(g.inputs[6], "default_value", a)
        )
        g.inputs[7].default_value = b_
        return g.outputs[2]

    c1 = mixc(m2, (0.60, 0.61, 0.62, 1), (0.03, 0.24, 0.27, 1))
    c2 = mixc(m3, c1, (0.60, 0.61, 0.62, 1))
    c3 = mixc(m1, c2, (0.012, 0.045, 0.11, 1))
    nt.links.new(c3, bs.inputs["Base Color"])
    ring = P[-1]
    mesh_grid(
        "stip",
        np.stack([ring, np.repeat(ring.mean(0)[None], len(ring), 0)]),
        np.zeros((2, len(ring), 2)),
        LM,
        smooth=False,
    )

    # flap track fairings
    def fairing(y, L0, L1, wd, ht):
        n = 60
        k = 28
        t = np.linspace(0, 1, n)
        prof = np.clip(np.sin(np.pi * np.clip(t, 0, 1) ** 0.72), 0, 1) ** 0.62
        a = np.linspace(0, 2 * np.pi, k)
        te = float(trailing_edge(np.array(y)))
        z0 = float(height(y, flex)) - 0.02 * float(chord(np.array(y)))
        X = te + L0 - (L0 + L1) * t
        P = np.zeros((n, k, 3))
        for i in range(n):
            dz = -0.10 - 0.30 * (t[i])
            P[i, :, 0] = X[i]
            P[i, :, 1] = y + wd * prof[i] * np.cos(a)
            P[i, :, 2] = z0 + dz * 0.55 + ht * prof[i] * np.sin(a) - 0.10
        UVv = np.zeros((n, k, 2))
        UVv[:, :, 0] = U(y) + 0.01 * np.cos(a)[None]
        UVv[:, :, 1] = 1 - (0.45 + 0.12 * t[:, None])
        return mesh_grid("fair", P, UVv, WM)

    for y, L0, L1, wd, ht in [
        (4.35, 2.0, 0.92, 0.17, 0.21),
        (8.55, 1.75, 0.86, 0.15, 0.19),
        (12.0, 1.5, 0.72, 0.13, 0.165),
    ]:
        fairing(y, L0, L1, wd, ht)
    # static wicks
    WK = paint_material("wick", (0.02, 0.02, 0.02), 0.6, 0)

    def wick(p, d, L=0.13):
        me = bpy.data.meshes.new("wk")
        q = mathutils.Vector(d).normalized().to_track_quat("Z", "Y").to_matrix()
        vs = []
        fs = []
        for i, (z, r) in enumerate([(0, 0.0035), (0.35 * L, 0.003), (L, 0.0016)]):
            for a in range(6):
                v = q @ mathutils.Vector((r * math.cos(a * math.pi / 3), r * math.sin(a * math.pi / 3), z))
                vs.append((p[0] + v.x, p[1] + v.y, p[2] + v.z))
        for i in range(2):
            for a in range(6):
                fs.append((i * 6 + a, i * 6 + (a + 1) % 6, (i + 1) * 6 + (a + 1) % 6, (i + 1) * 6 + a))
        me.from_pydata(vs, [], fs)
        ob = bpy.data.objects.new("wk", me)
        me.materials.append(WK)
        bpy.context.scene.collection.objects.link(ob)

    for y in [13.55, 14.3, 15.05, 15.7]:
        wick(point(np.array([y]), np.array([1.0]), upper(np.array([1.0])) * thickness(y), flex)[0], (-1, 0.05, -0.06))
    for i in (45, 80, 112, 138):
        sn = 1.0
        dx = -(sn - 0.25) * cc[i]
        D = upper(1.0) * tk[i] * cc[i]
        wick(
            (xl[i] - 0.25 * cc[i] + dx, yy[i] - D * np.sin(phi[i]), zz[i] + D * np.cos(phi[i])),
            (-1, 0.05, 0.25),
            0.12,
        )

