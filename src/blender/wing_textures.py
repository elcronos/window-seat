"""Paints the wing: panel lines, rivets, dirt streaks, hydraulic stains, stencils, and the bumps they leave.

Span runs along the image and chord down it. The main wing gets 12288 x 3072 pixels, about 1.2 mm along the span.
Writes work/textures/*.png.
"""

import sys
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from paths import WORK
from wing_shape import *

OUT = WORK / "textures"
OUT.mkdir(parents=True, exist_ok=True)
W, H = 12288, 3072
rng = np.random.default_rng(5)
SP = (TIP - ROOT) * 1000.0
mmx = SP / W
ys = ROOT + (np.arange(W) + 0.5) / W * (TIP - ROOT)
ch = chord(ys) * 1000.0  # mm
mmv = ch / H  # mm per texel in chord direction (varies along span)


def yi(y):
    return (y - ROOT) / (TIP - ROOT) * W


def noise(w, h, sx, sy, seed, octv=4, gain=0.5):
    r = np.random.default_rng(seed)
    out = np.zeros((h, w), np.float32)
    amp = 1
    tot = 0
    for o in range(octv):
        gw, gh = max(2, int(w / sx) + 2), max(2, int(h / sy) + 2)
        g = r.standard_normal((gh, gw)).astype(np.float32)
        out += amp * cv2.resize(g, (w, h), interpolation=cv2.INTER_CUBIC)
        tot += amp * amp
        amp *= gain
        sx = max(2, sx / 2)
        sy = max(2, sy / 2)
    return out / np.sqrt(tot)


alb = np.ones((H, W), np.float32)
# ---- structure -----------------------------------------------------------
S_SLAT = 0.150
S_FS = 0.185
S_RS = 0.635
slat_y = [2.35, 4.75, 7.45, 10.15, 12.95, 15.95]
sp_y = [3.10, 4.72, 6.32, 8.02, 9.72, 11.40, 13.02]  # spoiler edges
AIL = (13.12, 15.98)
S_AIL = 0.745
ribs = np.arange(2.3, 16.2, 0.665) + rng.normal(0, 0.01, 21)[: len(np.arange(2.3, 16.2, 0.665))]
lines = []  # (pts Nx2 texel, width_mm, strength, depth_mm)


def span_line(sf, y0, y1, w, st, d):
    yy = np.linspace(y0, y1, 400)
    s = np.array([sf(v) if callable(sf) else sf for v in yy])
    lines.append((np.stack([yi(yy), s * H], -1), w, st, d))


def chord_line(y, s0, s1, w, st, d, skew=0.0):
    s = np.linspace(s0, s1, 60)
    c = float(chord(np.array(y)))
    yy = y + skew * (s - 0.4) * c
    lines.append((np.stack([yi(yy), s * H], -1), w, st, d))


# slats
span_line(S_SLAT, ROOT, 16.05, 7, 1.0, 4)
for y in slat_y:
    chord_line(y, 0, S_SLAT, 5, 0.95, 4, 0.1)
# spanwise skin joints
span_line(0.42, ROOT, TIP, 2.2, 0.34, 0.5)
span_line(S_RS - 0.02, ROOT, TIP, 2.6, 0.5, 0.6)
span_line(S_FS + 0.012, ROOT, TIP, 2.2, 0.4, 0.5)
# chordwise panel joints
for y in [3.62, 6.38, 9.05, 11.72, 14.35]:
    chord_line(y, S_SLAT, S_RS, 2.4, 0.42, 0.6, -0.18)
# spoilers
span_line(S_RS, sp_y[0], sp_y[-1], 6, 0.95, 3)
for y in sp_y:
    chord_line(y, S_RS, 1.0, 7, 0.97, 4, -0.12)
for a, b in zip(sp_y[:-1], sp_y[1:]):
    span_line(0.655, a + 0.03, b - 0.03, 1.8, 0.3, 0.3)
    span_line(0.818, a + 0.03, b - 0.03, 1.6, 0.28, 0.3)
# aileron
span_line(S_AIL, AIL[0], AIL[1], 7, 0.97, 4)
chord_line(AIL[0], S_AIL, 1, 7, 0.97, 4, -0.12)
chord_line(AIL[1], S_AIL, 1, 7, 0.97, 4, -0.12)
span_line(0.70, AIL[0], AIL[1], 2.0, 0.35, 0.4)
# small access panels
acc = []
for y, s, ly, lx in [
    (7.1, 0.70, 0.0, 0.0),
    (13.9, 0.62, 0.26, 0.13),
    (15.1, 0.61, 0.22, 0.11),
    (5.35, 0.60, 0.30, 0.14),
    (10.5, 0.60, 0.26, 0.12),
]:
    if ly > 0:
        c = float(chord(np.array(y)))
        a = [
            (y - ly / 2, s - lx / c / 2),
            (y + ly / 2, s - lx / c / 2),
            (y + ly / 2, s + lx / c / 2),
            (y - ly / 2, s + lx / c / 2),
            (y - ly / 2, s - lx / c / 2),
        ]
        acc.append(a)
        lines.append((np.array([[yi(p[0]), p[1] * H] for p in a]), 2.2, 0.5, 0.6))


# ---- draw lines at correct physical width (anisotropic texels): draw thin, then distance based ------
def draw(lines):
    A = np.zeros((H, W), np.uint8)
    D = np.zeros((H, W), np.uint8)
    for pts, w, st, d in lines:
        k = int(np.clip(pts[:, 0].mean(), 0, W - 1))
        t_h = (
            max(1, int(round(w / mmx)))
            if abs(pts[-1, 0] - pts[0, 0]) < abs(pts[-1, 1] - pts[0, 1])
            else max(1, int(round(w / mmv[k])))
        )
        cv2.polylines(A, [np.round(pts * 8).astype(np.int32)], False, int(255 * st), t_h, cv2.LINE_AA, 3)
        cv2.polylines(D, [np.round(pts * 8).astype(np.int32)], False, int(min(255, d * 50)), t_h, cv2.LINE_AA, 3)
    return A, D


A, D = draw(lines)
# ---- rivets ---------------------------------------------------------------
R = np.zeros((H, W), np.uint8)


def rivet_chord(y, s0, s1, sp=26, off=14, skew=0.0, st=190):
    c = float(chord(np.array(y))) * 1000
    n = int((s1 - s0) * c / sp)
    s = s0 + (np.arange(n) + 0.5) / n * (s1 - s0)
    for o in ([-off, off] if off else [0]):
        X = yi(y + o / 1000 + skew * (s - 0.4) * c / 1000)
        Y = s * H
        for a, b in zip(X, Y):
            cv2.ellipse(
                R,
                (int(a * 8), int(b * 8)),
                (int(8 * 2.6 / mmx), int(8 * 2.6 / (c / H))),
                0,
                0,
                360,
                int(st * rng.uniform(0.6, 1)),
                -1,
                cv2.LINE_AA,
                3,
            )


def rivet_span(s, y0, y1, sp=26, off=14, st=190):
    n = int((y1 - y0) * 1000 / sp)
    y = y0 + (np.arange(n) + 0.5) / n * (y1 - y0)
    c = chord(y) * 1000
    for o in ([-off, off] if off else [0]):
        for a, cc in zip(y, c):
            cv2.ellipse(
                R,
                (int(yi(a) * 8), int((s * H + o / cc * H) * 8)),
                (int(8 * 2.6 / mmx), int(8 * 2.6 / (cc / H))),
                0,
                0,
                360,
                int(st * rng.uniform(0.6, 1)),
                -1,
                cv2.LINE_AA,
                3,
            )


for r in ribs:
    rivet_chord(r, S_SLAT + 0.02, S_RS - 0.03, 30, 0, -0.18, 120)
for y in [3.62, 6.38, 9.05, 11.72, 14.35]:
    rivet_chord(y, S_SLAT + 0.01, S_RS - 0.01, 24, 15, -0.18, 190)
rivet_span(0.42, ROOT, TIP, 24, 15, 170)
rivet_span(S_RS - 0.02, ROOT, TIP, 24, 13, 200)
rivet_span(S_FS, ROOT, TIP, 24, 12, 190)
rivet_span(S_SLAT + 0.012, ROOT, 16.0, 28, 0, 170)
for a, b in zip(sp_y[:-1], sp_y[1:]):
    rivet_span(0.645, a + 0.03, b - 0.03, 28, 0, 170)
    rivet_span(0.825, a + 0.03, b - 0.03, 28, 0, 150)
    for q in (a + 0.035, b - 0.035):
        rivet_chord(q, S_RS + 0.01, 0.83, 28, 0, -0.12, 150)
    for q in np.linspace(a, b, 4)[1:-1]:
        rivet_chord(q, S_RS + 0.01, 0.83, 34, 0, -0.12, 110)
for y in slat_y:
    for q in (y - 0.03, y + 0.03):
        rivet_chord(q, 0.02, S_SLAT - 0.01, 24, 0, 0.1, 150)
rivet_span(S_SLAT - 0.012, ROOT, 16.0, 24, 0, 170)
rivet_span(S_AIL + 0.012, AIL[0] + 0.03, AIL[1] - 0.03, 28, 0, 170)
rivet_span(0.97, AIL[0] + 0.03, AIL[1] - 0.03, 30, 0, 140)
for a in acc:
    p = np.array(a)[:4]
    c0 = p.mean(0)
    for i in range(4):
        q0, q1 = p[i], p[(i + 1) % 4]
        for t in np.linspace(0, 1, 7)[:-1]:
            q = q0 + (q1 - q0) * t
            q = c0 + (q - c0) * 0.88
            cc = float(chord(np.array(q[0]))) * 1000
            cv2.ellipse(
                R,
                (int(yi(q[0]) * 8), int(q[1] * H * 8)),
                (int(8 * 2.8 / mmx), int(8 * 2.8 / (cc / H))),
                0,
                0,
                360,
                200,
                -1,
                cv2.LINE_AA,
                3,
            )
# ---- panel tone -----------------------------------------------------------
tone = np.zeros((H, W), np.float32)


def pan(y0, y1, s0, s1, v):
    tone[int(s0 * H) : int(s1 * H), int(max(0, yi(y0))) : int(min(W, yi(y1)))] += v


e = [ROOT, 3.62, 6.38, 9.05, 11.72, 14.35, TIP]
for a, b in zip(e[:-1], e[1:]):
    for s0, s1 in [(S_SLAT, 0.42), (0.42, S_RS)]:
        pan(a, b, s0, s1, rng.normal(0, 0.018))
for a, b in zip(sp_y[:-1], sp_y[1:]):
    pan(a, b, S_RS, 1, rng.normal(-0.02, 0.03))
pan(AIL[0], AIL[1], S_AIL, 1, 0.03)
pan(sp_y[-1], AIL[0], S_RS, 1, 0.01)
for a, b in zip([ROOT] + slat_y, slat_y + [TIP]):
    pan(a, b, 0, S_SLAT, rng.normal(0, 0.03))
# ---- dirt: streaks run chordwise -----------------------------------------
st = noise(W, H, 26, 1500, 11, 4, 0.62)
st2 = noise(W, H, 7, 700, 12, 3, 0.6)
big = noise(W, H, 1500, 900, 13, 4, 0.55)
fine = noise(W, H, 5, 5, 14, 2, 0.7)
AB = cv2.blur(A, (int(26 / mmx), 31)).astype(np.float32) / 255
# grime trails behind lines: smear downstream
sm = cv2.resize(A, (W, H // 8), interpolation=cv2.INTER_AREA).astype(np.float32) / 255
tr = np.zeros_like(sm)
acc_ = np.zeros(W, np.float32)
for r in range(sm.shape[0]):
    acc_ = acc_ * 0.985 + sm[r] * 0.03
    tr[r] = acc_
tr = cv2.resize(tr, (W, H))
rv = cv2.resize(R, (W, H // 8), interpolation=cv2.INTER_AREA).astype(np.float32) / 255
trr = np.zeros_like(rv)
acc_ = np.zeros(W, np.float32)
for r in range(rv.shape[0]):
    acc_ = acc_ * 0.95 + rv[r] * 0.16
    trr[r] = acc_
trr = cv2.resize(cv2.GaussianBlur(trr, (3, 1), 0), (W, H))
dirt = np.clip(0.30 + 0.16 * st + 0.10 * st2 + 0.20 * big, 0, 1)
g = np.clip(0.55 * AB + dirt * (0.25 + 1.6 * tr) + 0.35 * trr * np.clip(0.5 + 0.5 * st2, 0, 1.5), 0, 1)
alb = 1.0 + tone - 0.30 * g + 0.012 * fine - 0.045 * big
# hydraulic stains aft of spoiler hinges
stain = np.zeros((H // 4, W // 4), np.float32)
for _ in range(16):
    y = rng.uniform(3.2, 13)
    s = rng.uniform(0.63, 0.72)
    L = rng.uniform(0.05, 0.16)
    w = rng.uniform(4, 16)
    x0 = yi(y) / 4
    r0 = int(s * H / 4)
    r1 = int(min(1, s + L) * H / 4)
    for r in range(r0, r1):
        k = (r - r0) / (r1 - r0)
        xx = x0 + 3 * np.sin(r * 0.05 + y)
        a = int(max(0, xx - w / mmx / 4 * 2))
        b = int(xx + w / mmx / 4 * 2) + 1
        stain[r, a:b] = np.maximum(stain[r, a:b], (1 - k) * rng.uniform(0.7, 1))
stain = cv2.resize(cv2.GaussianBlur(stain, (5, 5), 0), (W, H)) * np.clip(0.6 + 0.4 * st, 0, 1.4)
Af = A.astype(np.float32) / 255
Rf = R.astype(np.float32) / 255
alb *= (1 - 0.90 * Af) * (1 - 0.20 * Rf)
alb = np.clip(alb, 0.03, 1.12)
# ---- stencils ---------------------------------------------------------------


def bold_font(size):
    for name in ("LiberationSans-Bold.ttf", "Arial Bold.ttf", "arialbd.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default(size)


font = bold_font(120)
ink = np.zeros((H, W), np.float32)


def text(t, y, s, hmm, flip=True, st=0.8):
    c = float(chord(np.array(y))) * 1000
    f = font
    b = f.getbbox(t)
    im = Image.new("L", (b[2] + 20, b[3] + 20), 0)
    ImageDraw.Draw(im).text((10, 5), t, fill=255, font=f)
    a = np.array(im)
    k = hmm / 90.0
    ww = int(a.shape[1] * k / mmx)
    hh = int(a.shape[0] * k / (c / H))
    a = cv2.resize(a, (ww, hh), interpolation=cv2.INTER_AREA)
    a = a[:, ::-1] if flip else a  # reads correctly from behind / above with span to the left
    x = int(yi(y) - ww / 2)
    r = int(s * H - hh / 2)
    ink[r : r + hh, x : x + ww] = np.maximum(ink[r : r + hh, x : x + ww], a / 255.0 * st)


for a, b in zip(sp_y[:-1], sp_y[1:]):
    text("NO STEP", (a + b) / 2, 0.795, 34)
for y in (13.9, 15.2):
    text("NO STEP", y, 0.93, 28)
wear = np.clip(1.1 - 0.5 * np.clip(noise(W, H, 40, 60, 21, 3, 0.6) - 0.3, 0, 2), 0, 1)
ink *= wear
# walkway line near the root (dashed, black)
wl = np.zeros((H, W), np.uint8)
for y0 in np.arange(2.05, 3.35, 0.16):
    p = np.array([[yi(y0), 0.30 * H], [yi(y0 + 0.10), 0.30 * H]])
    cv2.line(
        wl, tuple((p[0] * 8).astype(int)), tuple((p[1] * 8).astype(int)), 200, int(30 / mmv[100]), cv2.LINE_AA, 3
    )
for s0 in np.arange(0.30, 0.60, 0.027):
    p = np.array([[yi(3.38), s0 * H], [yi(3.38), (s0 + 0.017) * H]])
    cv2.line(wl, tuple((p[0] * 8).astype(int)), tuple((p[1] * 8).astype(int)), 200, int(30 / mmx), cv2.LINE_AA, 3)
ink = np.maximum(ink, wl.astype(np.float32) / 255 * wear)
alb *= 1 - 0.86 * ink
# ---- colour maps -------------------------------------------------------------
base = np.array([0.485, 0.505, 0.525], np.float32)  # linear RGB light aircraft grey
isM = np.zeros((H, W), np.float32)
isM[: int(S_SLAT * H)] = 1
isM[:, int(yi(16.05)) :] = 0
mcol = np.array([0.70, 0.705, 0.71], np.float32)
col = np.empty((H, W, 3), np.uint8)


def tosrgb(x):
    return np.where(x <= 0.0031308, 12.92 * x, 1.055 * np.power(np.maximum(x, 1e-6), 1 / 2.4) - 0.055)


for c in range(3):
    v = (base[c] * (1 - isM) + mcol[c] * isM) * alb
    v *= 1 - stain * [0.18, 0.30, 0.45][c]
    v *= 1 - g * [0.0, 0.02, 0.06][c]
    col[:, :, 2 - c] = np.clip(tosrgb(v) * 255 + 0.5, 0, 255).astype(np.uint8)
cv2.imwrite(str(OUT / "wing_col.png"), col, [cv2.IMWRITE_PNG_COMPRESSION, 1])
del col
ro = 0.33 + 0.10 * np.clip(g * 1.6, 0, 1) + 0.035 * st + 0.03 * fine * 0.5 + 0.05 * big
ro = np.where(isM > 0, 0.27 + 0.05 * st + 0.10 * g, ro)
ro = ro + 0.4 * Af
cv2.imwrite(str(OUT / "wing_rough.png"), np.clip(ro * 255, 0, 255).astype(np.uint8), [cv2.IMWRITE_PNG_COMPRESSION, 1])
cv2.imwrite(str(OUT / "wing_metal.png"), (isM * (1 - Af) * 255).astype(np.uint8), [cv2.IMWRITE_PNG_COMPRESSION, 1])
# bump (mm): grooves, rivets, gentle skin waviness between ribs/stringers
rb = np.zeros(W, np.float32)
for a, b in zip(ribs[:-1], ribs[1:]):
    i0, i1 = int(yi(a)), int(yi(b))
    rb[i0:i1] = np.sin(np.linspace(0, np.pi, i1 - i0)) ** 2
sv = (np.arange(H) / H)[:, None]
strg = np.abs(np.sin(sv * np.pi * 17)) ** 1.0
wav = (
    0.22 * rb[None, :] * strg * np.clip(1 + 0.6 * big, 0, 2)
    + 0.35 * noise(W, H, 900, 420, 31, 3, 0.5)
    + 0.05 * noise(W, H, 160, 120, 32, 2, 0.5)
)
# spoilers / slats never sit perfectly flush: tiny individual tilts
tilt = np.zeros((H, W), np.float32)
vv = np.linspace(-1, 1, H)[:, None]


def tl(y0, y1, s0, s1, a, b):
    i0, i1, r0, r1 = int(max(0, yi(y0))), int(min(W, yi(y1))), int(s0 * H), int(s1 * H)
    tilt[r0:r1, i0:i1] += a * np.linspace(-1, 1, i1 - i0)[None, :] + b * np.linspace(-1, 1, r1 - r0)[:, None]


r2 = np.random.default_rng(77)
for a, b in zip(sp_y[:-1], sp_y[1:]):
    tl(a, b, S_RS, 1, r2.normal(0, 0.9), r2.normal(0, 0.9))
for a, b in zip([ROOT] + slat_y, slat_y + [TIP]):
    tl(a, b, 0, S_SLAT, r2.normal(0, 0.5), r2.normal(0, 0.3))
tl(AIL[0], AIL[1], S_AIL, 1, 0.5, -0.6)
wav = wav + tilt
h = wav - 1.0 * np.minimum(D.astype(np.float32) / 50, 2.5) + 0.10 * Rf * np.sign(rng.standard_normal(1)[0])
lo, hi = -6.0, 4.0
cv2.imwrite(
    str(OUT / "wing_bump.png"),
    np.clip((h - lo) / (hi - lo) * 65535, 0, 65535).astype(np.uint16),
    [cv2.IMWRITE_PNG_COMPRESSION, 1],
)
print("bump range", h.min(), h.max(), "alb", alb.min(), alb.max())

# ---- flaps: own texture (u span, v chord) --------------------------------------
FW, FH = 9216, 1024
A2 = np.zeros((FH, FW), np.uint8)
R2 = np.zeros((FH, FW), np.uint8)
FY0, FY1 = 2.15, 13.0
fx = lambda y: (y - FY0) / (FY1 - FY0) * FW
mm = (FY1 - FY0) * 1000 / FW


def cl(y, w, st):
    cv2.line(
        A2, (int(fx(y) * 8), 0), (int((fx(y) + 20) * 8), FH * 8), int(255 * st), max(1, int(w / mm)), cv2.LINE_AA, 3
    )


for v0, st, w in [(0.30, 0.5, 2), (0.78, 0.55, 2), (0.955, 0.35, 3)]:
    cv2.line(A2, (0, int(v0 * FH)), (FW, int(v0 * FH)), int(255 * st), 2, cv2.LINE_AA)
for y in np.arange(2.6, 13, 0.62):
    for v in np.arange(0.05, 0.95, 0.024):
        cv2.circle(
            R2,
            (int(fx(y + 0.0) * 8), int(v * FH * 8)),
            int(8 * 2.4 / mm),
            int(120 * rng.uniform(0.6, 1)),
            -1,
            cv2.LINE_AA,
            3,
        )
for v0 in (0.285, 0.765, 0.795, 0.94):
    for x in np.arange(0, FW, 28 / mm):
        cv2.circle(
            R2, (int(x * 8), int(v0 * FH * 8)), int(8 * 2.4 / mm), int(150 * rng.uniform(0.6, 1)), -1, cv2.LINE_AA, 3
        )
st = noise(FW, FH, 22, 900, 111, 4, 0.62)
big = noise(FW, FH, 900, 500, 113, 3, 0.5)
g = np.clip(0.30 + 0.2 * st + 0.18 * big, 0, 1)
al = 1.0 - 0.34 * g - 0.03 * big
al *= (1 - 0.85 * A2 / 255.0) * (1 - 0.2 * R2 / 255.0)
f = font


def ft(t, y, v, hmm, st_=0.8):
    b = f.getbbox(t)
    im = Image.new("L", (b[2] + 20, b[3] + 20), 0)
    ImageDraw.Draw(im).text((10, 5), t, fill=255, font=f)
    a = np.array(im)
    k = hmm / 90.0
    cm = np.interp(y, [2.15, 6.4, 13], [1.55, 1.0, 0.62]) * 1000 / FH
    a = (
        cv2.resize(a, (int(a.shape[1] * k / mm), int(a.shape[0] * k / cm)), interpolation=cv2.INTER_AREA)[:, ::-1]
        / 255.0
    )
    x = int(fx(y))
    r = int(v * FH)
    al[r : r + a.shape[0], x : x + a.shape[1]] *= 1 - st_ * a


for y in (3.2, 5.1, 7.4, 9.3, 11.4):
    ft("NO STEP", y, 0.60, 34)
al = np.clip(al, 0.04, 1.1)
col = np.empty((FH, FW, 3), np.uint8)
for c in range(3):
    col[:, :, 2 - c] = np.clip(tosrgb(base[c] * al * (1 - g * [0, 0.02, 0.05][c])) * 255 + 0.5, 0, 255).astype(
        np.uint8
    )
cv2.imwrite(str(OUT / "flap_col.png"), col, [cv2.IMWRITE_PNG_COMPRESSION, 1])
cv2.imwrite(str(OUT / "flap_rough.png"), np.clip((0.33 + 0.1 * g + 0.04 * st) * 255, 0, 255).astype(np.uint8))
hb = 0.3 * noise(FW, FH, 500, 300, 131, 3, 0.5) - 1.5 * (A2 / 255.0)
cv2.imwrite(
    str(OUT / "flap_bump.png"),
    np.clip((hb + 6) / 10 * 65535, 0, 65535).astype(np.uint16),
    [cv2.IMWRITE_PNG_COMPRESSION, 1],
)
