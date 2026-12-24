# Window Seat

A 65 second take-off, filmed on a phone from a window seat in the rain. It is one continuous take in 4K with sound.

Every frame and every sound comes from the code in this repository. There are no photographs, scans, stock assets, recordings or AI generated video in it.

![Parked in the rain. Drops run down the window, with the terminal out of focus behind the wing.](docs/images/parked.jpg)

| | |
| --- | --- |
| ![Drops are blown backwards across the glass during the take-off roll](docs/images/roll.jpg) | ![The wing in thick cloud](docs/images/cloud.jpg) |
| ![Breaking out of the cloud into sunlight](docs/images/breakout.jpg) | ![Banking over a sea of cloud at sunset](docs/images/sunset.jpg) |

| Time | What happens |
| --- | --- |
| 0:00 to 0:06 | Parked on the runway. Drops grow, merge and run down the glass. An airliner taxis past. |
| 0:06 to 0:35 | The take-off roll. As speed builds, the drops turn and get blown backwards. |
| 0:35 to 0:45 | The climb over hangars, traffic and houses, until the rain clouds hide them. |
| 0:45 to 0:53 | Inside the cloud. Autofocus loses the glass and finds the wing. |
| 0:53 to 1:05 | Sunset above the clouds. The plane banks and the light sweeps along the wing. |

[Render it](#render-it) · [The prompt](#the-prompt) · [How it works](#how-it-works) · [Change it](#change-it)

## Render it

You need Linux or macOS, Python 3.13, ffmpeg, a C++17 compiler, 8 GB of memory and about 12 GB of free disk. A graphics card is not needed. Blender is installed as a Python package, so you don't need the app.

On macOS, run `brew install python@3.13 ffmpeg libomp` first. On Ubuntu, `sudo apt install build-essential ffmpeg` covers everything except Python.

```sh
git clone https://github.com/elcronos/window-seat.git
cd window-seat
python3.13 -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt
```

Start with a draft to check that everything works, then render the real thing.

| Command | Result | Time on 2 CPU cores |
| --- | --- | --- |
| `./render.sh draft` | `window-seat-draft.mp4`, 960 x 540 with simpler light | DRAFT_TIME |
| `./render.sh hd` | `window-seat-hd.mp4`, 1920 x 1080 | HD_TIME |
| `./render.sh` | `window-seat-4k.mp4`, 3840 x 2160 | FULL_TIME |
| `./render.sh frame 1700` | `frame-1700.png`, one 4K frame of the 1,968 | a few seconds, once the scene is built |

Everything runs on the processor and uses every core, so a machine with 16 cores is several times faster.

You can stop at any point and run the same command again. Finished steps are kept in `work/` and skipped. Delete a file there to have it made again.

I rendered the film on Linux with an Intel processor. The code is written to build on ARM and macOS too, but I have not tested it there.

## The prompt

This is the whole film written as one prompt. Give it to a coding agent that has its own workspace, and it will build a film like this one. The result will be different every time.

| Setting | Used for this film |
| --- | --- |
| Model | Claude Opus 5.6 |
| Workspace | Claude app, Linux, 2 CPU cores, 8 GB of memory, no GPU |
| Tools | Python 3.13, Blender 5.3 as a Python package, C++17, ffmpeg |

```text
Make a hyper-realistic 4K video that nobody can tell apart from real phone
footage. Everything in it must come from code that you write.

THE SHOT
One continuous take of just over 60 seconds, 3840 x 2160 at 30 fps, with
sound. I am filming on my phone from a window seat while the plane takes off
in the rain.

  0-6 s    Parked on the runway. The phone is focused on the wet window, so
           the wing, the terminal and the lights behind it are soft. Drops
           grow, merge and run down the glass. An airliner taxis past.
  6-35 s   The engines spool up, the brakes come off, and we do the full
           take-off roll. As speed builds, the drops turn and get blown
           backwards across the glass. Runway lights flick past. The wing
           starts to lift.
  35-45 s  We climb over hangars, a road with traffic, houses and street
           lights, until they fade into the cloud base.
  45-53 s  Inside the cloud. There is nothing left to focus on, so autofocus
           hunts and finds the wing. It gets bumpy, and slowly brighter.
  53-65 s  We break out above a sea of cloud at sunset. The plane banks left
           and gold light sweeps along the wing. The last drops on the glass
           turn into soft discs of light.

RULES
- No photos, scans, stock assets, HDRIs, recorded sound or AI video.
- Build the wing, the sky and the airfield in Blender with Python and Cycles.
  Write your own C++ renderer for the clouds, the rain, the window and the
  camera.
- Use real dimensions, speeds and physics. The wing droops when parked and
  bends up as it takes the load.
- Rain is a simulation. Drops stick until gravity or wind can move them, sweep
  up what is in their way and leave small beads behind. Every drop is a lens
  that shows the real view outside, upside down.
- Clouds need real multiple scattering, so that they glow near the sun and
  stay soft in the shade.
- The phone is part of the scene. Give it hand shake, depth of field from its
  real aperture, focus breathing, autofocus that hunts, exposure and white
  balance that react late, bloom, flare, local tone mapping and grain.
- Sound follows the same timeline as the picture: rain on the roof, engines
  spooling up, runway joints that come faster and faster, landing gear, cabin
  chimes. It must be clear on a phone speaker from the first second to the
  last.

HOW TO WORK
1. Put all motion, focus and weather in one timeline that every program reads.
2. Build one part at a time. Look at full-size crops at 100 percent before you
   move on, and fix anything that looks computer generated.
3. Check motion as well as stills: flicker, sliding textures, and jumps where
   two render segments meet.
4. Send me a low-resolution draft with sound before the long render.
5. Render in segments that can be resumed. Then check the finished file for
   missing frames, banding, bad joins and sound that drops away.
6. Give me the video, the source code, and one command that renders the film
   from a clean copy. Test that command.

You have 2 CPU cores, 8 GB of memory and no GPU. Choose methods that fit.
Several hours of rendering is fine.
```

Change the last paragraph to match your own machine. To make a different film, rewrite **The shot** and the physics that goes with it, and keep the rest.

## How it works

[`src/timeline.py`](src/timeline.py) decides everything that moves: the aircraft, the wing, the phone, the focus and the weather. Everything else reads its numbers.

Blender does the parts it is best at, once:

| Part | File | What it makes |
| --- | --- | --- |
| Wing | [`wing_model.py`](src/blender/wing_model.py), [`wing_textures.py`](src/blender/wing_textures.py), [`wing_passes.py`](src/blender/wing_passes.py) | A modelled wing with panel lines, rivets and dirt, rendered as 18 separate passes of light |
| Airfield | [`airfield.py`](src/blender/airfield.py) | The view behind the wing, and the wider view that each raindrop bends |
| Sky | [`sky.py`](src/blender/sky.py) | The sunset at cruise height |

Then a C++ program, [`src/film`](src/film), makes each frame in the order that light travels:

1. **Outside.** The airfield, or the cloud deck. [Clouds](src/clouds) are a volume 8 km across. The light that bounces around inside it is worked out in advance by following 160 million photons.
2. **Wing.** The passes are mixed to match the light at that moment, then bent to follow the camera and the flex of the wing.
3. **Lens blur.** The phone's aperture is 3.85 mm wide. The size of every blurred light follows from that.
4. **[Rain](src/film/rain.h).** Thousands of drops are simulated on the outer pane. Each one is traced as a small lens.
5. **[Window](src/film/window.h).** The moulded surround is lit by what is outside it.
6. **Camera.** Bloom, flare, late exposure, white balance, local tone mapping and grain.

[`src/sound.py`](src/sound.py) builds the sound from noise and sine waves on the same timeline.

## Change it

| To change | Edit | Then delete |
| --- | --- | --- |
| When things happen | the beats at the top of `src/timeline.py` | `work/outside`, `work/readings.f32`, `work/white.f32`, `work/sound.wav`, `work/segments` |
| The rain | `src/film/rain.h` | `work/segments` |
| The airfield | `src/blender/airfield.py` | `work/outside`, `work/segments` |
| The sound | `src/sound.py` | `work/sound.wav` |

Use `./render.sh frame 900` to check one frame before you render the film again.

## License

[MIT](LICENSE). You can use the code and anything you render with it.
