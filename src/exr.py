"""Read an OpenEXR image as a float array, whatever way its channels are stored."""

import numpy as np
import OpenEXR


def read_exr(path):
    channels = OpenEXR.File(str(path)).channels()
    names = list(channels)
    if names[0] in ("RGBA", "RGB"):
        return np.asarray(channels[names[0]].pixels)
    return np.stack([np.asarray(channels[c].pixels) for c in ("RGBA" if "A" in channels else "RGB")], -1)
