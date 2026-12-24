"""Blue noise: random numbers with no clumps, used to hide the steps of the cloud ray-marcher. Writes work/noise.f32.

Starting from white noise, the low frequencies are removed and the values re-ranked until both stick.
"""

import numpy as np

from paths import WORK

N = 128
x = np.random.default_rng(7).random((N, N))
f = np.hypot(*np.meshgrid(np.fft.fftfreq(N), np.fft.fftfreq(N)))
keep = 1 - np.exp(-((f / 0.32) ** 2) * 2)
for _ in range(60):
    x = np.fft.ifft2(np.fft.fft2(x) * keep).real
    x = (x.ravel().argsort().argsort().reshape(N, N) + 0.5) / N**2  # back to an even spread from 0 to 1
x.astype("f4").tofile(WORK / "noise.f32")
