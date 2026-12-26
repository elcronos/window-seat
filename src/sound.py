"""Cabin sound for the whole take, synthesised from noise and sine waves. No recordings.

    python src/sound.py              writes work/sound.wav and prints a level check
    python src/sound.py <seconds>    writes work/sound-vertical.wav, with this much of the parked cabin in front

Everything follows the timeline: the engines spool up before the brakes come off, the slab joints of the runway
come faster as speed builds, the rumble stops when the wheels leave the ground, the rain stops above the clouds.
Phone speakers play almost nothing below 400 Hz, so the check at the end looks at what is left above that.
"""

import sys
import wave

import numpy as np
from scipy.signal import butter, fftconvolve, sosfilt

import timeline as TL
from paths import WORK
from timeline import CLOUD_ACT, T_GO, T_LIFTOFF, T_SPOOL, ease

RATE = 48000
LEAD = float(sys.argv[1]) if len(sys.argv) > 1 else 0.0
N = int(RATE * (LEAD + TL.DURATION + 0.1))
t = np.arange(N) / RATE - LEAD
clock = t - CLOUD_ACT
rng = np.random.default_rng(11)
mix = np.zeros((2, N))

frames = np.arange(0, TL.DURATION + 0.2, 1 / TL.FPS)
S = TL.state(frames)
follow = lambda name: np.interp(t, frames, S[name])
speed, airspeed, rainfall = follow("speed"), follow("airspeed"), follow("rainfall")
rolling = 1 - ease(T_LIFTOFF - 0.12, T_LIFTOFF + 0.18, t)
in_bumps = follow("bumps") * (1 - ease(14.8, 16.0, clock))


# ---------------------------------------------------------------------------------------------------------------
def band(x, lo, hi, order=2):
    if hi >= RATE / 2:
        sos = butter(order, lo / (RATE / 2), "high", output="sos")
    elif lo <= 0:
        sos = butter(order, hi / (RATE / 2), "low", output="sos")
    else:
        sos = butter(order, [lo / (RATE / 2), hi / (RATE / 2)], "band", output="sos")
    return sosfilt(sos, x)


def hiss(lo, hi, alike):
    """Band of noise in stereo, unit power. alike: how similar the two ears are, 0 to 1."""
    both = rng.standard_normal(N)
    ears = [np.sqrt(alike) * both + np.sqrt(1 - alike) * rng.standard_normal(N) for _ in range(2)]
    ears = np.stack([band(e, lo, hi) for e in ears])
    return ears / np.sqrt((ears**2).mean())


def slow(f0, f1, seed):
    """Slow random drift, unit variance."""
    k = np.linspace(-LEAD, TL.DURATION + 0.1, 5000)
    return np.interp(t, k, TL.sway(k, f0, f1, seed))


def curve(*points):
    return np.interp(t, *zip(*points))


def drop_in(sound, at, left=0.5, right=0.5):
    i = int((at + LEAD) * RATE)
    if 0 <= i < N:
        n = min(len(sound), N - i)
        mix[0, i : i + n] += sound[:n] * left
        mix[1, i : i + n] += sound[:n] * right


# --- how hard the engines and the air are working ----------------------------------------------------------------
T_CLIMB = T_LIFTOFF + 26  # take-off thrust comes back to climb thrust, at about 1,300 ft
thrust = curve(
    (0, 0.15), (T_SPOOL, 0.15), (T_SPOOL + 1.9, 0.46), (T_SPOOL + 2.8, 0.50), (T_SPOOL + 5.4, 1.0),
    (T_CLIMB, 1.0), (T_CLIMB + 3, 0.86), (CLOUD_ACT + 14.5, 0.86), (CLOUD_ACT + 18.5, 0.68), (TL.DURATION, 0.64),
)  # fmt: skip
air = (airspeed / 75) ** 1.3 * curve((0, 1), (CLOUD_ACT + 14, 1), (CLOUD_ACT + 19, 0.66), (TL.DURATION, 0.64))
# the air conditioning never stops, and carries the quiet parts
vents = curve((0, 0.68), (T_SPOOL, 0.68), (T_SPOOL + 7, 0.90))

# A jet does not hum, it tears the air. The roar rises and falls many times a second, and that carries the weight of the
# deep end up to where a small speaker can still play it.
tearing = band(rng.standard_normal(N), 5, 26, 1)
tearing = np.clip(1 + 0.42 * tearing / tearing.std(), 0.15, 2.4)

for lo, hi, gain, alike, amount in [
    (28, 60, 0.62, 0.97, thrust),
    (60, 120, 0.95, 0.92, 0.90 * thrust + 0.10 * air),
    (120, 260, 0.95, 0.80, 0.68 * thrust + 0.32 * air),
    (260, 560, 0.66, 0.60, 0.52 * thrust + 0.34 * air + 0.18 * vents),
    (560, 1150, 0.34, 0.40, 0.34 * thrust + 0.36 * air + 0.28 * vents),
    (1150, 2400, 0.130, 0.25, 0.44 * air + 0.50 * vents),
    (2400, 5000, 0.050, 0.15, 0.40 * air + 0.58 * vents),
    (5000, 12000, 0.018, 0.05, 0.40 * air + 0.58 * vents),
]:
    rough = 1 + (tearing - 1) * thrust * (hi < 1200)
    mix += 0.52 * gain * amount * rough * (1 + 0.08 * slow(0.15, 1.2, int(lo))) * hiss(lo, hi, alike)

# --- two big, slow fans, a hair apart in speed so that they beat against each other ----------------------------------
fan = curve(
    (0, 13), (T_SPOOL, 13), (T_SPOOL + 1.9, 30), (T_SPOOL + 2.8, 32), (T_SPOOL + 5.4, 52),
    (T_CLIMB, 52.5), (T_CLIMB + 3, 49), (CLOUD_ACT + 14.5, 49.5), (CLOUD_ACT + 18.5, 47), (TL.DURATION, 46.5),
)  # fmt: skip
for engine, (offset, pan) in enumerate([(0, 0.62), (0.31, 0.38)]):
    turn = 2 * np.pi * np.cumsum(fan + offset + 0.10 * slow(0.1, 0.6, 40 + engine)) / RATE
    y = np.zeros(N)
    for k in range(1, 20):
        saw = thrust**1.6 if k > 4 else thrust  # the buzz only comes with power
        a = 0.62 / k**0.62 * (1.25 if k % 2 == 0 else 0.85)
        y += a * saw * (1 + 0.25 * slow(0.3, 2, 60 + k + engine * 30)) * np.sin(k * turn + rng.uniform(0, 6.28))
    blades = 0.020 * np.sin(turn * 20) + 0.010 * np.sin(turn * 22 + 1)
    y = 0.44 * y + blades * (0.30 + 0.70 * np.sqrt(thrust))
    mix[0] += y * pan
    mix[1] += y * (1 - pan)

# --- wheels: rumble, tyre roar, slab joints ---------------------------------------------------------------------------
v = np.clip(speed / 75, 0, 1.1)
shake = 1 + 0.40 * slow(2, 7, 91)
mix += (0.85 * hiss(16, 48, 1) + 0.50 * hiss(48, 110, 1)) * shake * rolling * v * 0.95
mix += 0.20 * hiss(180, 950, 0.5) * rolling * v**1.4 * shake
splash = np.clip(slow(1.2, 5, 97) - 0.2, 0, 2.5)  # water from the wheels hits the belly in gusts
mix += 0.13 * hiss(350, 2600, 0.6) * rolling * ease(12, 45, speed) * splash
travelled = np.cumsum(speed) / RATE
for metre in np.arange(1.5, travelled[-1], 15.0):
    i = int(np.searchsorted(travelled, metre))
    if i >= N or t[i] > T_LIFTOFF - 0.1:
        break
    hard = 0.35 + 0.65 * min(1, speed[i] / 40)
    k = np.arange(int(0.12 * RATE)) / RATE
    for late, g in ((0, 1.0), (0.42 / max(speed[i], 3), 0.7)):  # nose wheels, then the second pair just behind
        knock = np.sin(2 * np.pi * rng.uniform(40, 54) * k) * np.exp(-k / 0.030)
        knock += 0.22 * np.sin(2 * np.pi * rng.uniform(150, 210) * k) * np.exp(-k / 0.014)
        knock += 0.10 * band(rng.standard_normal(len(k)), 350, 1800) * np.exp(-k / 0.010)
        drop_in(knock * g * hard * rng.uniform(1.2, 2.0), t[i] + min(late, 0.14), 1, 1)

# --- trim, bins and tray tables rattling --------------------------------------------------------------------------------
rate = 26 * rolling * v + 7 * in_bumps + 0.6
at = -LEAD
while at < TL.DURATION - 0.1:
    at += rng.exponential(1 / max(np.interp(at, t[::480], rate[::480]), 0.3))
    k = np.arange(int(0.05 * RATE)) / RATE
    f = rng.choice([410, 620, 880, 1250, 1900, 2600]) * rng.uniform(0.9, 1.1)
    p = rng.uniform(0.2, 0.8)
    drop_in(
        np.sin(2 * np.pi * f * k) * np.exp(-k * f / rng.uniform(5, 14)) * rng.uniform(0.15, 1) ** 2 * 0.55,
        at,
        p,
        1 - p,
    )

# --- rain on the roof and the glass: a wash, and thousands of separate drops ----------------------------------------------
beat = rainfall * (0.75 + 0.25 * np.clip(airspeed / 60, 0, 1))
mix += 0.085 * hiss(2400, 9500, 0.1) * beat * (1 + 0.25 * slow(0.5, 3, 71))
at = -LEAD
end = CLOUD_ACT + 13.4
while at < end:
    at += rng.exponential(1 / 260.0)
    here = np.interp(at, frames, S["rainfall"])
    parked = np.exp(-np.interp(at, frames, S["airspeed"]) / 12)
    k = np.arange(int(0.012 * RATE)) / RATE
    p = rng.random()
    if rng.random() < 0.22:  # fat drops drum on the skin overhead
        f, decay, g = rng.uniform(420, 1500), rng.uniform(0.0018, 0.0042), 0.62 + 0.55 * parked
    else:
        f, decay, g = rng.uniform(1700, 6200), rng.uniform(0.0006, 0.0018), 0.62
    g *= rng.random() ** 3 * here * (1 + 0.9 * parked)
    drop_in(np.sin(2 * np.pi * f * k) * np.exp(-k / decay) * g, at, p, 1 - p)


# --- single events -----------------------------------------------------------------------------------------------------------
def thud(at, g, f=46, decay=0.10):
    k = np.arange(int(0.6 * RATE)) / RATE
    y = np.sin(2 * np.pi * (f * k + 9 * np.exp(-k / 0.03) * k)) * np.exp(-k / decay)
    y += 0.35 * np.sin(2 * np.pi * f * 2.7 * k) * np.exp(-k / (decay * 0.4))
    y += 0.8 * band(rng.standard_normal(len(k)), 60, 1400) * np.exp(-k / 0.03)
    drop_in(y * g, at, 0.52, 0.48)


def chime(at, f, g):
    k = np.arange(int(2.6 * RATE)) / RATE
    y = np.sin(2 * np.pi * f * k) + 0.32 * np.sin(4 * np.pi * f * k) * np.exp(-k / 0.25)
    y += 0.12 * np.sin(2 * np.pi * 3.01 * f * k) * np.exp(-k / 0.12)
    y *= np.exp(-k / 0.62) * (1 - np.exp(-k / 0.004))
    r = np.arange(int(0.30 * RATE)) / RATE
    room = np.exp(-r / 0.07) * rng.standard_normal(len(r))
    y += 0.35 * fftconvolve(y, room / np.sqrt((room**2).sum()))[: len(y)]
    drop_in(y * g, at, 1.0, 0.92)


chime(1.7, 659.26, 0.24)  # cabin crew, seats for take-off
chime(2.25, 523.25, 0.24)
thud(T_GO + 0.05, 0.55, 40, 0.09)  # brakes off
thud(T_LIFTOFF + 0.08, 0.9, 38, 0.10)  # legs at full stretch as the weight comes off

up, locked = T_LIFTOFF + 2.7, T_LIFTOFF + 7.7  # landing gear: hydraulics, doors, two solid clunks
w = ease(up, up + 0.35, t) * (1 - ease(locked - 0.3, locked, t))
turn = 2 * np.pi * np.cumsum(318 + 14 * ease(up, up + 1.2, t) + 5 * slow(0.4, 2, 81)) / RATE
mix += w * (0.27 * np.sin(turn) + 0.17 * np.sin(2 * turn) + 0.09 * np.sin(3 * turn) + 0.08 * hiss(180, 700, 1)[0])
thud(up + 0.12, 0.9, 58, 0.06)
thud(locked - 0.18, 1.8, 47, 0.11)
thud(locked, 1.3, 54, 0.09)

for c, g in [
    (-9.2, 0.6),
    (-8.1, 0.5),
    (-5.95, 1.0),
    (-5.33, 0.8),
    (-3.9, 0.5),
    (-2.09, 0.7),
    (-1.14, 0.7),
    (1.6, 0.5),
    (3.93, 1.0),
    (5.0, 0.8),
    (6.2, 0.5),
    (6.89, 0.9),
    (7.3, 0.7),
    (8.2, 0.5),
    (9.5, 0.8),
    (10.75, 0.9),
    (11.5, 0.75),
    (13.05, 1.0),
    (13.6, 0.7),
    (14.35, 0.85),
]:
    thud(CLOUD_ACT + c, g, 32, 0.16)  # bumps inside the cloud
for c in (-8.9, -5.7, -2.0, 1.8, 4.2, 7.5, 9.8, 11.0, 13.2, 14.5, 20.4):  # seats creak
    k = np.arange(int(rng.uniform(0.10, 0.22) * RATE)) / RATE
    y = np.sin(2 * np.pi * (rng.uniform(520, 900) * k + rng.uniform(300, 900) * k * k))
    y *= (np.sin(2 * np.pi * rng.uniform(45, 80) * k) > 0) * np.hanning(len(k)) * 0.07
    drop_in(band(y, 400, 3000), CLOUD_ACT + c, 1, 1)
hands = ease(11.0, 12.2, clock) * (1 - ease(15.0, 16.2, clock)) * np.clip(slow(1.5, 6, 95), 0, 2) ** 2
mix += 0.08 * hiss(90, 700, 1) * hands  # the phone moves closer to the window
chime(CLOUD_ACT - 0.9, 659.26, 0.17)  # someone further back calls the crew
chime(CLOUD_ACT + 21.1, 587.33, 0.30)  # seat-belt sign

# ---------------------------------------------------------------------------------------------------------------
# the phone's microphone: little below 40 Hz, some presence, and automatic gain that evens things out
# ---------------------------------------------------------------------------------------------------------------
mix = np.stack([band(x, 38, RATE, 2) for x in mix])
mix += 0.10 * np.stack([band(x, 1400, 4500, 1) for x in mix])
# overtones of the deep end, for ears and speakers that cannot reach it
deep = np.stack([band(x, 38, 130) for x in mix])
mix += 0.55 * np.stack([band(np.tanh(2.2 * x) - np.tanh(2.2 * x).mean() + 0.5 * np.abs(x), 110, 620) for x in deep])
level = np.sqrt(
    np.maximum(sosfilt(butter(1, 1.1 / (RATE / 2), output="sos"), (band(mix.mean(0), 300, 6000)) ** 2), 1e-9)
)
level[: RATE // 2] = level[RATE // 2]
target = np.exp(np.log(level).mean())
mix *= (target / level) ** 0.35


def loudness(x):
    """Integrated loudness, ITU-R BS.1770 (48 kHz)."""
    shelf = [[1.53512485958697, -2.69169618940638, 1.19839281085285, 1, -1.69065929318241, 0.73248077421585]]
    rlb = [[1.0, -2.0, 1.0, 1, -1.99004745483398, 0.99007225036621]]
    y = np.stack([sosfilt(np.array(rlb), sosfilt(np.array(shelf), c)) for c in x])
    size, hop = int(0.4 * RATE), int(0.1 * RATE)
    p = np.array([(y[:, i : i + size] ** 2).mean(1).sum() for i in range(0, y.shape[1] - size, hop)])
    db = -0.691 + 10 * np.log10(p + 1e-12)
    p = p[db > -70]
    gate = -0.691 + 10 * np.log10(p.mean()) - 10
    return -0.691 + 10 * np.log10(p[-0.691 + 10 * np.log10(p) > gate].mean())


for _ in range(3):  # to -14 LUFS, with soft peaks
    mix *= 10 ** ((-14 - loudness(mix)) / 20)
    mix = np.where(np.abs(mix) < 0.5, mix, np.sign(mix) * (0.5 + 0.32 * np.tanh((np.abs(mix) - 0.5) / 0.32)))
fade = np.minimum(1, (t + LEAD) / 0.03) * np.clip((TL.DURATION - t) / 0.35, 0, 1) ** 0.5
mix = (mix * fade)[:, : int((LEAD + TL.DURATION) * RATE)]

with wave.open(str(WORK / ("sound-vertical.wav" if LEAD else "sound.wav")), "wb") as f:
    f.setnchannels(2)
    f.setsampwidth(2)
    f.setframerate(RATE)
    noise = (rng.random(mix.shape) - rng.random(mix.shape)) / 32768  # dither
    f.writeframes((np.clip(mix + noise, -1, 1).T * 32767).astype("<i2").tobytes())

small = np.stack([band(band(x, 450, RATE, 2), 0, 12000, 2) for x in mix])  # what a phone speaker can play
print(f"loudness {loudness(mix):.1f} LUFS, peak {20 * np.log10(np.abs(mix).max()):.1f} dBFS")
rows = [
    10 * np.log10((small[:, i * RATE : (i + 1) * RATE] ** 2).mean() + 1e-12) for i in range(int(LEAD + TL.DURATION))
]
print("on a phone speaker, dB for each second:", " ".join(f"{r:.0f}" for r in rows))
print(f"quietest second {min(rows):.1f} dB, loudest {max(rows):.1f} dB")
