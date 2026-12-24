"""The phone's automatic exposure and white balance, from the light readings of "film <scale> meter".

Exposure follows the light with a lag, quicker to darken than to brighten, as a phone does. White balance takes most of
the blue out of the cloud, then settles near daylight so that the sunset stays gold.
Writes work/exposure.f32 and work/white.f32.
"""

import numpy as np

import timeline as TL
from paths import WORK
from timeline import ease

readings = np.fromfile(WORK / "readings.f32", "f4").reshape(-1, 4)
n = len(readings)
clock = np.arange(n) / TL.FPS - TL.CLOUD_ACT

goal = -readings[:, 0] - (1.75 + 0.42 * (1 - ease(9, 13, clock)) + 0.42 * ease(15, 18, clock))  # stops
stops = np.zeros(n)
now = goal[:8].mean()
for i in range(n):
    gap = goal[max(0, i - 3)] - now
    now += gap * (1 - np.exp(-1 / TL.FPS / (0.34 if gap < 0 else 0.62)))
    stops[i] = now
np.exp2(stops).astype("f4").tofile(WORK / "exposure.f32")

luma = np.array([0.3, 0.6, 0.1])
colour = readings[:, 1:] / (readings[:, 1:] @ luma)[:, None]
colour = np.stack([np.convolve(np.pad(c, 12, "edge"), np.ones(25) / 25, "valid") for c in colour.T], 1)
strength = (
    0.42 + 0.33 * ease(TL.T_CLOUD - 0.4, TL.T_CLOUD + 1.2, clock + TL.CLOUD_ACT) - 0.70 * ease(13.6, 16.2, clock)
)
gain = colour ** -np.maximum(strength, 0.05)[:, None]
gain /= (gain @ luma)[:, None]
gain *= np.array([0.985, 1.0, 1.02]) ** (1 - ease(13.6, 16.2, clock))[:, None]
gain *= 1 + ease(14.2, 16.5, clock)[:, None] * (np.array([1.036, 0.965, 1.014]) - 1)  # a touch of warmth
gain.astype("f4").tofile(WORK / "white.f32")
