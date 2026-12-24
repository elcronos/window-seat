"""One continuous take. Every movement in the film is decided here.

Running this file writes work/timeline.f32: one row per frame, one column per name in COLUMNS.
The C++ renderer, the Blender airfield and the sound all read the same numbers, so nothing can drift apart.

Two worlds are stitched together inside the cloud, where nothing can be seen:
  the airfield (metres along the runway), up to the cloud base, and
  the cloud deck (metres inside the cloud volume), from the cloud base on.
"""

import numpy as np

from paths import WORK

FPS = 30
DURATION = 100.1
FRAMES = round(FPS * DURATION)

# The beats of the film, in seconds.
T_SPOOL = 4.6  # engines spool up
T_GO = 6.4  # brakes released
T_ROTATE = 33.6  # the nose comes up
T_LIFTOFF = 34.9  # the wheels leave the runway
T_CLOUD = 62.9  # cloud base, about 1,400 ft up
T_FOCUS = 63.9  # with the view gone, autofocus gives up on the glass and finds the wing
CLOUD_ACT = 73.1  # start of the cloud act's own clock: breakout at 14.5 s on it, the turn from 18.2 s

LIFTOFF_SPEED = 72.0  # m/s
CLIMB = 16.8  # m/s, 3,300 ft per minute
CLOUD_SPEED = 125.0  # m/s

COLUMNS = (
    "runway_x speed height pitch roll cloud_z heading cloud_x cloud_y flex "
    "cam_x yaw aim cant cam_y cam_z focus in_cloud bumps on_runway strobe "
    "clock airspeed rainfall aoa haze murk"
).split()


def ease(a, b, t):
    """Smooth step from 0 at a to 1 at b."""
    x = np.clip((t - a) / (b - a), 0, 1)
    return x * x * (3 - 2 * x)


def ease5(a, b, t):
    """Smoother step, with zero acceleration at both ends."""
    x = np.clip((t - a) / (b - a), 0, 1)
    return x * x * x * (x * (x * 6 - 15) + 10)


def sway(t, f0, f1, seed, n=24):
    """Unit-variance random motion between two frequencies (Hz): hands, bumps, turbulence."""
    r = np.random.default_rng(seed)
    f = np.exp(r.uniform(np.log(f0), np.log(f1), n))
    p = r.uniform(0, 2 * np.pi, n)
    a = r.normal(0, 1, n) * (f0 / f) ** 0.5
    y = sum(ai * np.sin(2 * np.pi * fi * t + pi) for ai, fi, pi in zip(a, f, p))
    return y / np.sqrt((a**2).sum() / 2)


def airborne_speed(t):
    up = [0, 10, 27, CLOUD_ACT + 13.3 - T_LIFTOFF, DURATION + 1 - T_LIFTOFF]
    return np.interp(t - T_LIFTOFF, up, [LIFTOFF_SPEED, 80, 81, 89.3, 105])


def ground_run(fine, dt):
    """Speed and distance along the runway. Drag takes a growing bite out of the thrust as speed builds."""
    push = np.cumsum(ease5(T_GO, T_GO + 3.0, fine)) * dt  # seconds of full thrust so far
    k = 0.529 / 78.0
    at_liftoff = np.interp(T_LIFTOFF, fine, push)
    thrust = np.arctanh(LIFTOFF_SPEED * k) / (k * at_liftoff)  # m/s^2
    v = np.tanh(thrust * k * push) / k
    v = np.where(fine < T_LIFTOFF, v, airborne_speed(fine))
    x = np.cumsum(v) * dt
    return v, x - np.interp(0, fine, x)


def state(t):
    """Everything about the shot at the given times (seconds)."""
    t = np.asarray(t, float)
    c = t - CLOUD_ACT  # clock of the cloud act
    fine = np.arange(-1, DURATION + 1, 0.001)
    fc = fine - CLOUD_ACT
    dt = 0.001
    s = {"clock": c}

    # Hands, bumps and gusts. Two stretches of random motion, cross-faded inside the cloud.
    late = ease(T_CLOUD + 2, T_CLOUD + 10, t)

    def shake(f0, f1, seed):
        a, b = sway(t - 38.6, f0, f1, seed), sway(c, f0, f1, seed)
        return (a * (1 - late) + b * late) / np.sqrt((1 - late) ** 2 + late**2)

    # --- the airfield: roll, rotate, climb ------------------------------------------------------------
    v, x = ground_run(fine, dt)
    s["speed"] = speed = np.interp(t, fine, v)
    s["runway_x"] = np.interp(t, fine, x)
    climb = CLIMB * (1 - np.exp(-((np.clip(fine - T_LIFTOFF, 0, None) / 2.5) ** 1.7)))
    s["height"] = height = np.interp(t, fine, np.cumsum(climb) * dt)
    # extinction per metre: spray near the ground, clearer above it, then the ragged underside of the cloud
    haze = 1 - 0.45 * ease(10, 120, height) - 0.13 * ease(100, 220, height) + (height / 360.0) ** 11
    s["haze"] = np.minimum(haze / 950.0, 0.06)

    s["on_runway"] = on_runway = 1 - ease(T_LIFTOFF - 0.4, T_LIFTOFF + 0.1, t)
    rough = on_runway * np.clip(speed / 70.0, 0, 1) ** 0.8
    bumps = ease(T_CLOUD - 0.4, T_CLOUD + 1.1, t) * (1 - 0.72 * ease(14.8, 16.6, c))
    s["bumps"] = bumps

    pitch = 8.5 * ease5(T_ROTATE, T_ROTATE + 3.4, t) - 1.0 * ease(11, 15, c) - 2.6 * ease(16.5, 21, c)
    pitch = pitch + 4.0 * ease5(T_ROTATE + 2.2, T_ROTATE + 7, t) * (1 - ease5(T_LIFTOFF + 25, T_LIFTOFF + 33, t))
    pitch = pitch + 0.10 * rough * shake(0.7, 2.2, 1) + 0.30 * bumps * shake(0.35, 1.3, 2)
    moving = ease(T_GO - 0.3, T_GO + 6, t)
    pitch = pitch + 0.10 * moving * shake(0.15, 0.5, 3)
    pitch = pitch + 0.16 * ease(T_GO, T_GO + 1.4, t) * on_runway  # the nose lifts as the brakes come off
    turn = 13.0 * ease5(18.2, 23.0, c)
    airborne = ease(T_LIFTOFF + 0.1, T_LIFTOFF + 2.1, t)
    roll = turn + 0.12 * rough * shake(0.6, 2, 4) + 0.85 * bumps * shake(0.3, 1.1, 5)
    roll = roll + 0.35 * airborne * shake(0.12, 0.45, 6)
    s["pitch"], s["roll"] = pitch, roll

    # --- the cloud deck: up through the layer, out of the top, then a gentle left turn ----------------
    z = np.interp(
        fc,
        [T_CLOUD - CLOUD_ACT, 3, 6.2, 9, 11, 13.0, 14.4, 15.6, 18, 21, 24, 28],
        [92, 104, 118, 150, 205, 265, 308, 338, 392, 455, 515, 592],
    )
    k = np.ones(1243) / 1243
    z = np.convolve(np.pad(z, 621, "edge"), k, "same")[621:-621]
    s["cloud_z"] = np.interp(t, fine, z) + 1.2 * bumps * shake(0.3, 1.0, 7)
    rate = 9.81 * np.tan(np.radians(13.0 * ease5(18.2, 23.0, fc))) / CLOUD_SPEED
    heading = np.cumsum(rate) * dt
    s["heading"] = np.degrees(np.interp(t, fine, heading))
    east = np.cumsum(CLOUD_SPEED * np.cos(heading)) * dt
    north = np.cumsum(CLOUD_SPEED * np.sin(heading)) * dt
    s["cloud_x"] = np.interp(t, fine, east - np.interp(15, fc, east))
    s["cloud_y"] = np.interp(t, fine, north - np.interp(15, fc, north))
    s["in_cloud"] = ease(T_CLOUD, T_CLOUD + 1.2, t)

    # --- wing flex, metres at the tip: droops when parked, loads up with speed, bounces in the bumps ---
    flex = 0.16 + 0.10 * np.clip(speed / LIFTOFF_SPEED, 0, 1) ** 2
    flex = flex + 0.36 * ease5(T_ROTATE + 0.5, T_LIFTOFF + 1.6, t)
    flex = flex + 0.045 * rough * shake(1.4, 3.4, 8) + 0.075 * bumps * shake(1.1, 2.6, 9)
    s["flex"] = flex + 0.016 * moving * shake(1.2, 2.5, 10) + 0.05 * roll / 13

    # --- the phone, in the cabin frame: where it is, where it points, how it shakes -------------------
    lean = ease(T_LIFTOFF - 5, T_LIFTOFF + 10.5, t)
    down = ease5(T_LIFTOFF + 7, T_LIFTOFF + 11, t) * (
        1 - ease5(T_LIFTOFF + 19, T_LIFTOFF + 24, t)
    )  # a look at the ground
    closer = ease5(9.8, 16.2, c)
    jolt = ease(T_GO + 0.1, T_GO + 2.2, t) * on_runway
    s["cam_x"] = (
        -0.060 - 0.008 * lean - 0.0065 * closer - 0.0030 * jolt
        + 0.0035 * shake(0.2, 1.0, 31) + 0.0004 * rough * shake(8, 14, 32)
    )  # fmt: skip
    distance = 0.262 + 0.020 * (1 - ease5(0, 9, t)) - 0.014 * lean - 0.100 * closer + 0.005 * shake(0.12, 0.5, 20)
    s["cam_y"] = 1.930 - distance
    s["cam_z"] = 0.500 + 0.018 * closer + 0.0035 * shake(0.2, 1.0, 33)
    yaw = 76.0 + 1.6 * (1 - ease5(0.5, 9, t)) - 4.5 * ease(T_LIFTOFF - 2.4, T_LIFTOFF + 3.6, t)
    yaw = yaw + 0.6 * ease(13, 16.5, c) - 1.5 * ease(19, 25, c) + 2.6 * down
    aim = -4.6 + 0.6 * ease(T_LIFTOFF - 1.4, T_LIFTOFF + 2.1, t) + 0.9 * ease(12.5, 16, c)
    aim = aim + 7.4 * ease5(18.8, 23.6, c) - 2.4 * down
    s["yaw"] = (
        yaw + 0.42 * shake(0.18, 0.9, 21) + 0.075 * shake(1.5, 4.5, 22)
        + 0.035 * rough * shake(7, 13, 23) + 0.05 * bumps * shake(3, 8, 24)
    )  # fmt: skip
    s["aim"] = (
        aim + 0.38 * shake(0.18, 0.9, 25) + 0.070 * shake(1.5, 4.5, 26)
        + 0.055 * rough * shake(7, 13, 27) + 0.07 * bumps * shake(3, 8, 28)
    )  # fmt: skip
    s["cant"] = (
        0.5 * shake(0.12, 0.6, 29) + 0.06 * shake(1.5, 4, 30)
        - 2.2 * ease(T_LIFTOFF + 0.1, T_LIFTOFF + 4.1, t) + 1.2 * ease(17, 21, c)
    )  # fmt: skip

    # autofocus, in dioptres: locked on the wet glass, then it hunts out to the wing with two small overshoots
    near, far = 1 / (distance + 0.004), 1 / 14.0
    a = ease5(T_FOCUS, T_FOCUS + 0.55, t)
    focus = near * (1 - a) + far * a
    focus = focus + 0.55 * np.exp(-(((t - (T_FOCUS + 0.80)) / 0.16) ** 2))
    focus = focus - 0.10 * np.exp(-(((t - (T_FOCUS + 1.12)) / 0.12) ** 2))
    s["focus"] = np.maximum(focus, 0.0)

    # --- weather on the glass --------------------------------------------------------------------------
    s["airspeed"] = speed
    rainfall = 0.42 + 0.58 * ease(6, 46, speed)  # a moving window sweeps up more rain than a parked one
    rainfall = rainfall * (1 - 0.35 * ease(T_LIFTOFF - 0.4, T_LIFTOFF + 4.1, t))
    s["rainfall"] = rainfall * (1 - ease(CLOUD_ACT + 1, CLOUD_ACT + 13.5, t))
    # thick and thin patches inside the cloud, as a multiple of its normal density: the wing tip comes and goes
    patches = [
        (0, 1.0),
        (2, 1.8),
        (6, 3.3),
        (8.6, 0.7),
        (11, 0.42),
        (13.2, 1.5),
        (16.5, 2.7),
        (19.5, 1.25),
        (21.6, 1.0),
    ]
    at, thick = np.array(patches).T
    m = np.interp(fine - T_CLOUD, at, thick)
    s["murk"] = np.interp(t, fine, np.convolve(np.pad(m, 650, "edge"), np.ones(1301) / 1301, "valid"))
    s["aoa"] = 7.0 * ease(T_ROTATE + 0.2, T_ROTATE + 2.8, t) - 3.0 * ease(8, 14, c)

    # wing-tip strobe: a double flash every 1.15 s
    phase = (c - 0.35 + 1e-6) % 1.15
    s["strobe"] = ((phase < 0.034) | ((phase > 0.12) & (phase < 0.154))).astype(float)
    return s


if __name__ == "__main__":
    t = np.arange(FRAMES) / FPS
    s = state(t)
    table = np.stack([np.broadcast_to(s[k], t.shape) for k in COLUMNS], 1).astype("f4")
    table.tofile(WORK / "timeline.f32")
    print(f"{FRAMES} frames, {DURATION} s")
    print("   time  speed  runway  height  pitch  roll  cloud z  focus  flex")
    for i in range(0, FRAMES, 60):
        r = {k: table[i, j] for j, k in enumerate(COLUMNS)}
        print(
            f"{t[i]:7.1f}{r['speed']:7.1f}{r['runway_x']:8.0f}{r['height']:8.1f}{r['pitch']:7.1f}"
            f"{r['roll']:6.1f}{r['cloud_z']:9.1f}{r['focus']:7.2f}{r['flex']:6.2f}"
        )
