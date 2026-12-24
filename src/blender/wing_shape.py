"""The shape of the wing, in the cabin frame: x forward, y out of the left window, z up, metres.

Every surface point is a span position y, a chord fraction s (0 at the leading edge) and a height above the chord.
"""

import numpy as np
from scipy.interpolate import PchipInterpolator

# A 10 percent supercritical section, upper and lower surface: chord fraction, height as a fraction of chord.

UPPER = np.array([
    [0, 0], [0.002, 0.0076], [0.005, 0.0116], [0.01, 0.0155], [0.02, 0.0206], [0.03, 0.0240],
    [0.04, 0.0266], [0.05, 0.0287], [0.07, 0.0320], [0.1, 0.0355], [0.12, 0.0373], [0.15, 0.0394],
    [0.17, 0.0405], [0.2, 0.0417], [0.23, 0.0427], [0.27, 0.0437], [0.3, 0.0441], [0.35, 0.0445],
    [0.4, 0.0445], [0.45, 0.0441], [0.5, 0.0432], [0.55, 0.0418], [0.6, 0.0398], [0.65, 0.0370],
    [0.7, 0.0335], [0.75, 0.0290], [0.8, 0.0237], [0.85, 0.0174], [0.9, 0.0101], [0.95, 0.0017],
    [1.0, -0.0079],
])  # fmt: skip
LOWER = np.array([
    [0, 0], [0.002, -0.0076], [0.005, -0.0116], [0.01, -0.0155], [0.02, -0.0206], [0.05, -0.0288],
    [0.1, -0.0356], [0.15, -0.0396], [0.2, -0.0420], [0.25, -0.0433], [0.3, -0.0440], [0.35, -0.0440],
    [0.4, -0.0431], [0.45, -0.0412], [0.5, -0.0380], [0.55, -0.0335], [0.6, -0.0276], [0.65, -0.0209],
    [0.7, -0.0141], [0.75, -0.0079], [0.8, -0.0031], [0.85, -0.0002], [0.9, 0.0], [0.95, -0.0033],
    [1.0, -0.0109],
])  # fmt: skip
_u = PchipInterpolator(np.sqrt(UPPER[:, 0]), UPPER[:, 1])
_l = PchipInterpolator(np.sqrt(LOWER[:, 0]), LOWER[:, 1])


def upper(s):
    return _u(np.sqrt(np.clip(s, 0, 1)))


def lower(s):
    return _l(np.sqrt(np.clip(s, 0, 1)))


ROOT, KINK, TIP = 1.98, 6.40, 16.30  # span stations: fuselage side, trailing-edge kink, start of the winglet
SWEEP = np.tan(np.radians(27.5))
SPOILER_END = 0.835  # chord fraction where the fixed wing stops ahead of the flaps
REFERENCE_FLEX = 0.62  # upward bend at the tip in the reference pose


def leading_edge(y):
    return 7.55 - (y - ROOT) * SWEEP


def trailing_edge(y):
    return np.where(y < KINK, 1.45, 1.45 - (y - KINK) * 2.905 / (TIP - KINK))


def chord(y):
    return leading_edge(y) - trailing_edge(y)


def thickness(y):
    return np.interp(y, [ROOT, KINK, TIP], [1.42, 1.18, 1.08])  # times the 10 percent section


def twist(y):
    return np.radians(np.interp(y, [ROOT, KINK, TIP], [4.2, 2.2, -0.4]))


def height(y, flex=REFERENCE_FLEX):
    return -1.18 + (y - ROOT) * np.tan(np.radians(5.1)) + flex * ((y - ROOT) / (TIP - ROOT)) ** 2


def point(y, s, h, flex=REFERENCE_FLEX):
    c = chord(y)
    tw = twist(y)
    xq = leading_edge(y) - 0.25 * c
    dx = -(s - 0.25) * c
    dz = h * c
    X = xq + dx * np.cos(tw) + dz * np.sin(tw)
    Z = height(y, flex) + dx * np.sin(tw) + dz * np.cos(tw)  # nose-up twist: aft goes down
    return np.stack([X, np.broadcast_to(y, X.shape), Z], -1)
