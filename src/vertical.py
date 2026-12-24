"""The 4:5 version for social feeds, 1080 x 1350, with a caption under the picture.

    python src/vertical.py <list of 4K segments> <output.mp4>

It opens with two shots side by side. A slider strips both down to materials, solids and triangles, and one last slide
brings in the whole film from the start. The pictures without light come from blender/viewport.py.
"""

import subprocess
import sys
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

import framing
import timeline as TL
from paths import WORK

CAPTION = ("This is a 3D rendering", "Not filmed, and not AI-generated video")
WIDTH, HEIGHT, BAND = 1080, 1200, 150  # the picture, and the caption under it
DARK = (14, 16, 19)

# The opening, in frames. Each slider crosses a panel in SWEEP frames.
SLIDERS = [("Materials", "material", 36), ("Solid", "solid", 62), ("Triangles", "triangles", 88)]
SWEEP = 42
FILM_STARTS, FILM_SWEEP = 142, 26
OPENING = FILM_STARTS + FILM_SWEEP
SHOTS = {"rain": (14, 120), "sunset": (2715, 100)}  # as in viewport.py: first film frame, margin of the crop
GAP = 6  # between the two panels


# ---------------------------------------------------------------------------------------------------------------
# reading the film
# ---------------------------------------------------------------------------------------------------------------
def film(segments, first):
    """The finished 4K frames, one after the other, starting at the given one."""
    size = framing.WIDE * framing.HIGH * 3
    for path in segments:
        count = subprocess.check_output(
            ["ffprobe", "-v", "error", "-count_packets", "-select_streams", "v", "-show_entries"]
            + ["stream=nb_read_packets", "-of", "csv=p=0", path],
            text=True,
        )
        count = int(count.strip().strip(","))
        if first >= count:
            first -= count
            continue
        decoder = subprocess.Popen(
            ["ffmpeg", "-v", "quiet", "-i", path, "-vf", f"trim=start_frame={first},scale=in_color_matrix=bt709"]
            + ["-pix_fmt", "bgr24", "-f", "rawvideo", "-"],
            stdout=subprocess.PIPE,
        )
        first = 0
        try:
            while len(raw := decoder.stdout.read(size)) == size:
                yield np.frombuffer(raw, "u1").reshape(framing.HIGH, framing.WIDE, 3)
        finally:
            decoder.kill()


def cut(picture, left, width, to):
    """A full-height crop with a sub-pixel left edge, scaled to the given width."""
    x = int(left)
    picture = picture[:, x : x + width + 2]
    if left - x > 0.02:
        picture = cv2.warpAffine(picture, np.float32([[1, 0, x - left], [0, 1, 0]]), (width, framing.HIGH))
    return cv2.resize(picture[:, :width], (to, HEIGHT), interpolation=cv2.INTER_AREA)


# ---------------------------------------------------------------------------------------------------------------
# drawing on it
# ---------------------------------------------------------------------------------------------------------------
def font(weight, size):
    for name in (f"Inter-{weight}.otf", "Arial.ttf", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)  # looks through the system's font folders
        except OSError:
            pass
    return ImageFont.load_default(size)


def sprite(image, scale):
    """An antialiased BGRA picture, drawn larger and scaled down."""
    small = image.resize((image.width // scale, image.height // scale), Image.LANCZOS)
    return np.asarray(small).astype("f4")[..., [2, 1, 0, 3]]


def caption():
    s = 3
    image = Image.new("RGB", (WIDTH * s, BAND * s), DARK)
    draw = ImageDraw.Draw(image)
    for text, weight, size, y, colour in (
        (CAPTION[0], "SemiBold", 46, 29, (255, 255, 255)),
        (CAPTION[1], "Regular", 34, 89, (178, 184, 192)),
    ):
        f = font(weight, size * s)
        left, top, right, _ = draw.textbbox((0, 0), text, font=f)
        draw.text(((WIDTH * s - right + left) / 2 - left, y * s - top), text, font=f, fill=colour)
    return np.asarray(image.resize((WIDTH, BAND), Image.LANCZOS))[..., ::-1]


def label(text):
    s = 4
    f = font("SemiBold", 28 * s)
    left, _, right, _ = f.getbbox(text)
    _, top, _, bottom = f.getbbox("H")
    image = Image.new("RGBA", (right - left + 30 * s, 48 * s))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((0, 0, image.width - 1, image.height - 1), 12 * s, fill=(10, 11, 13, 190))
    draw.text((15 * s - left, (image.height - bottom + top) / 2 - top), text, font=f, fill="white")
    return sprite(image, s)


def handle():
    s, r = 4, 21
    c = (r + 4) * s
    image = Image.new("RGBA", (2 * c, 2 * c))
    draw = ImageDraw.Draw(image)
    draw.ellipse((c - (r + 2) * s, c - (r + 1) * s, c + (r + 2) * s, c + (r + 3) * s), fill=(0, 0, 0, 70))
    draw.ellipse((c - r * s, c - r * s, c + r * s, c + r * s), fill="white")
    for k in (-1, 1):
        arrow = [(c + k * 6 * s, c - 7 * s), (c + k * 12.5 * s, c), (c + k * 6 * s, c + 7 * s)]
        draw.line(arrow, fill=(30, 32, 36, 255), width=13, joint="curve")
    return sprite(image, s)


LABELS = {name: label(name) for name in ("Final render", *(s[0] for s in SLIDERS))}
HANDLE = handle()


def paste(picture, what, x, y, first, last):
    """Lay a sprite over the picture, cut off at the given columns."""
    high, wide = what.shape[:2]
    x, y = round(x), round(y)
    a, b = max(x, int(np.ceil(first)), 0), min(x + wide, int(np.floor(last)), picture.shape[1])
    if b > a:
        part = what[:, a - x : b - x]
        k = part[..., 3:] / 255
        picture[y : y + high, a:b] = picture[y : y + high, a:b] * (1 - k) + part[..., :3] * k


def slider(picture, x):
    if -3 < x < picture.shape[1] + 3:
        away = np.abs(np.arange(picture.shape[1]) + 0.5 - x)
        picture *= 1 - (np.clip(1 - away / 9, 0, 1) ** 2 * 0.35)[None, :, None]
        picture += (255 - picture) * np.clip(2.1 - away, 0, 1)[None, :, None]
        paste(picture, HANDLE, x - HANDLE.shape[1] / 2, (HEIGHT - HANDLE.shape[0]) / 2, 0, picture.shape[1])


def reveal(old, new, x):
    """The new picture, right of x."""
    k = np.clip(np.arange(old.shape[1]) + 1 - x, 0, 1).astype("f4")[None, :, None]
    return old * (1 - k) + new * k


def where(frame, start, length, width):
    """A slider goes from just outside the right edge to just outside the left one."""
    u = np.clip((frame - start) / length, 0, 1)
    return width + 3 - (width + 6) * (0.28 * u + 0.72 * u * u * (3 - 2 * u))


# ---------------------------------------------------------------------------------------------------------------
# the opening
# ---------------------------------------------------------------------------------------------------------------
FULLY_COVERED = SLIDERS[0][2] + SWEEP  # from here on nothing of the finished picture is left in a panel


def panel(shot, frame, finished):
    wide = WIDTH // 2
    picture = np.zeros((HEIGHT, wide, 3), "f4") if finished is None else finished.astype("f4")
    at = [where(frame, start, SWEEP, wide) for _, _, start in SLIDERS] + [wide]
    paste(picture, LABELS["Final render"], 18, 22, 0, at[0])
    for i, (name, look, start) in enumerate(SLIDERS):
        gone = i + 1 < len(SLIDERS) and frame >= SLIDERS[i + 1][2] + SWEEP
        if frame < start or gone:
            continue
        path = WORK / f"viewport/{shot}_{look}_{frame:03d}.png"
        new = cv2.imread(str(path))
        if new is None:
            sys.exit(f"missing {path}")
        new = new.astype("f4")
        paste(new, LABELS[name], max(at[i], 0) + 18, 22, at[i], at[i + 1])
        picture = reveal(picture, new, at[i])
    for (_, _, start), x in zip(SLIDERS, at):
        if frame >= start:
            slider(picture, x)
    return picture


def opening(segments):
    crops = {shot: framing.crop(972, margin) for shot, (_, margin) in SHOTS.items()}
    source = {shot: film(segments, first) for shot, (first, _) in SHOTS.items()}
    whole, crop = film(segments, 0), framing.crop(1944, 95)
    for frame in range(OPENING):
        sides = []
        for shot, (first, _) in SHOTS.items():
            finished = None
            if frame <= FULLY_COVERED:
                finished = cut(next(source[shot]), crops[shot][first + frame], 972, WIDTH // 2)
            sides.append(panel(shot, frame, finished))
        picture = np.concatenate(sides, 1)
        picture[:, (WIDTH - GAP) // 2 : (WIDTH + GAP) // 2] = DARK[::-1]
        if frame >= FILM_STARTS:
            i = frame - FILM_STARTS
            x = where(frame, FILM_STARTS, FILM_SWEEP, WIDTH)
            picture = reveal(picture, cut(next(whole), crop[i], 1944, WIDTH).astype("f4"), x)
            slider(picture, x)
        yield np.clip(np.rint(picture), 0, 255).astype("u1")


def main(listing, output):
    segments = [str(listing.parent / line.split("'")[1]) for line in listing.read_text().splitlines()]
    encoder = subprocess.Popen(
        ["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr24", "-s", f"{WIDTH}x{HEIGHT + BAND}"]
        + ["-r", str(TL.FPS), "-i", "-", "-i", str(WORK / "sound-vertical.wav"), "-map", "0:v", "-map", "1:a"]
        + ["-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "libx264", "-preset", "veryfast", "-crf", "16"]
        + ["-profile:v", "high", "-pix_fmt", "yuv420p", "-colorspace", "bt709", "-color_primaries", "bt709"]
        + [
            "-color_trc",
            "bt709",
            "-color_range",
            "tv",
            "-c:a",
            "aac",
            "-b:a",
            "256k",
            "-movflags",
            "+faststart",
            output,
        ],
        stdin=subprocess.PIPE,
    )
    under = caption()
    for picture in opening(segments):
        encoder.stdin.write(np.concatenate([picture, under]).tobytes())
    crop = framing.crop(1944, 95)
    for i, picture in enumerate(film(segments, FILM_SWEEP), FILM_SWEEP):
        encoder.stdin.write(np.concatenate([cut(picture, crop[i], 1944, WIDTH), under]).tobytes())
    encoder.stdin.close()
    if encoder.wait():
        sys.exit("ffmpeg could not write the video")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
