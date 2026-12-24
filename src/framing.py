"""Where a tall crop of the wide picture sits. It follows the tip of the wing, slowly enough not to be noticed."""

import numpy as np

import timeline as TL

WIDE, HIGH = 3840, 2160
FOCAL = 3080.0  # pixels, as in camera.h


def wing_tip():
    """Horizontal position of the winglet's tip in every frame, in pixels of the 4K picture."""
    s = {k: np.broadcast_to(v, (TL.FRAMES,)) for k, v in TL.state(np.arange(TL.FRAMES) / TL.FPS).items()}
    yaw, aim, cant = (np.radians(s[k]) for k in ("yaw", "aim", "cant"))
    ahead = np.stack([np.cos(yaw) * np.cos(aim), np.sin(yaw) * np.cos(aim), np.sin(aim)], 1)
    right = np.cross(ahead, [0, 0, 1])
    right /= np.linalg.norm(right, axis=1)[:, None]
    up = np.cross(right, ahead)
    right = right * np.cos(cant)[:, None] + up * np.sin(cant)[:, None]
    root = np.stack(
        [np.full(TL.FRAMES, -1.52), np.full(TL.FRAMES, 16.32), 0.24 + s["flex"]], 1
    )  # foot of the winglet
    d = root - np.stack([s["cam_x"], s["cam_y"], s["cam_z"]], 1)
    focal = FOCAL * (1 + 0.0065 * s["focus"])
    return WIDE / 2 + focal * (d * right).sum(1) / (d * ahead).sum(1) - 340


def crop(width, margin):
    """Left edge of a crop of the given width for every frame, with the wing tip this far inside it."""
    k = np.arange(-150, 151) / 33.0
    bell = np.exp(-0.5 * k**2)
    smooth = np.convolve(np.pad(wing_tip(), 150, "edge"), bell / bell.sum(), "valid")
    return np.clip(smooth - margin, 0, WIDE - width)
