# Window Seat

A take-off in the rain, as if you had filmed it on your phone from a window seat. It is one continuous take of 1 minute 40, in 4K with sound.

Every frame and every sound comes from the code in this repository. There are no photographs, scans, stock assets, recordings or AI generated video in it.

**[Watch Window Seat · Version 2](https://www.pestana.ai/#window-seat)** · 1 min 40 sec · 1080p web edition · [Open the MP4](https://www.pestana.ai/portfolio/window-seat-v2.mp4) · 47.4 MB

[![Watch the film. Drops run down the window, with the terminal out of focus behind the wing.](docs/images/parked.jpg)](https://www.pestana.ai/#window-seat)

| | |
| --- | --- |
| ![Drops are blown backwards across the glass during the take-off roll](docs/images/roll.jpg) | ![Climbing over houses and street lights, out of focus behind the wet glass](docs/images/climb.jpg) |
| ![Breaking out of the cloud into sunlight](docs/images/breakout.jpg) | ![Banking over a sea of cloud at sunset](docs/images/sunset.jpg) |

| Time | What happens |
| --- | --- |
| 0:00 to 0:06 | Parked on the runway. Drops grow, merge and run down the glass. An airliner taxis past. |
| 0:06 to 0:35 | The take-off roll. As speed builds, the wheels throw up spray, and the drops turn into streaks that are torn across the window. |
| 0:35 to 1:03 | The climb over hangars, traffic, houses and a river, until the rain hides them. |
| 1:03 to 1:28 | Inside the cloud. Autofocus loses the glass and finds the wing, and the wing tip fades in and out. |
| 1:28 to 1:40 | Sunset above the clouds. The plane banks and the light sweeps along the wing. |

The numbers are those of a real airliner. It lifts off at 140 knots after 28 seconds on the runway, and climbs at 3,300 ft per minute. The cloud starts at 1,400 ft and ends at 2,800 ft, so it takes 53 seconds to get from the ground to the sun.

[Render it](#render-it) · [The prompt](#the-prompt) · [How it works](#how-it-works) · [Change it](#change-it) · [Version 2](#version-2)

## Watch offline

The [1080p MP4](https://www.pestana.ai/portfolio/window-seat-v2.mp4) is the full second cut, compressed from the 4K film with stereo sound. The same file is stored in six parts in [docs/film](docs/film). To watch from a local clone, join them from the repository root on macOS or Linux.

```sh
cat docs/film/window-seat-v2.mp4.part-* > window-seat-v2.mp4
```

## Render it

You need Linux or macOS, Python 3.13, ffmpeg, a C++ compiler (GCC 12, Clang 15 or newer), 8 GB of memory and about 10 GB of free disk. A graphics card is not needed. Blender is installed as a Python package, so you don't need the app.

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
| `./render.sh draft` | `window-seat-draft.mp4`, 960 x 540 with simpler light | about 35 minutes |
| `./render.sh hd` | `window-seat-hd.mp4`, 1920 x 1080 | about 3 hours |
| `./render.sh` | `window-seat-4k.mp4`, 3840 x 2160 | about 5½ hours |
| `./render.sh vertical` | `window-seat-vertical.mp4`, 1080 x 1350 with a caption, opening with the 3D models | about 30 minutes, after the 4K film |
| `./render.sh frame 2790` | `frame-2790.png`, one 4K frame of the 3,003 | under a minute, once the scene is built |

Everything runs on the processor and uses every core, so a machine with 16 cores is several times faster. These times are measured, except for HD, which is added up from its steps.

You can stop at any point and run the same command again. Finished steps are kept in `work/` and skipped. Delete a file there to have it made again.

If you rendered an earlier version of this code, delete the `work/` folder first.

## The same film, every time

This code makes this very film, and not just one like it. All random numbers start from fixed seeds, and `requirements.txt` names the exact version of every package.

The rain needed more than that. Every drop depends on the ones before it, so a difference in the last digit of one number gives entirely different drops half a minute later. Processors and compilers do differ in that digit. So [`rain.cpp`](src/film/rain.cpp) spells out every rounding, and so does [`light.cpp`](src/clouds/light.cpp), which follows the photons through the clouds. This command tells you in about 10 seconds whether your computer gives the drops of the film:

```sh
./render.sh check
```

It does with GCC 12, 13 and 14 and with Clang 18, on Intel processors with and without their newest instructions, and on an emulated ARM processor. The rest of the picture can differ by a rounding error, which nobody can see, and by the noise in Blender's renders of the airfield, which is a little different every time: a small light in the distance may twinkle in another frame.

The complete film has been rendered twice in 4K, the second time from a fresh copy of this repository. Compared frame by frame, the two differ by half a brightness level out of 255 on average. Both were made on Linux with an Intel processor. Nobody has tried macOS yet.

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
One continuous take of 100 seconds, 3840 x 2160 at 30 fps, with sound. I am
filming on my phone from a window seat while the plane takes off in the rain.

  0-6 s     Parked on the runway. The phone is focused on the wet window, so
            the wing, the terminal and the lights behind it are soft. Drops
            grow, merge and run down the glass. An airliner taxis past.
  6-35 s    The engines spool up, the brakes come off, and we do the full
            take-off roll. As speed builds, the drops turn into thin streaks
            that are torn backwards across the glass, and white spray from the
            wheels drifts past under the wing. Runway lights flick past. The
            wing starts to lift.
  35-63 s   We climb at a realistic 3,300 ft per minute. Hangars, a road with
            traffic, houses, street lights and a river get smaller below us
            and slowly fade into the rain. The cloud base is at 1,400 ft.
  63-88 s   Inside the cloud. There is nothing left to focus on, so autofocus
            hunts and finds the wing. It is bumpy. The cloud gets thicker and
            thinner, so the wing tip fades in and out, and then brighter.
  88-100 s  At 2,800 ft we break out above a sea of cloud at sunset. The plane
            banks left and gold light sweeps along the wing. The last drops on
            the glass turn into soft discs of light.

RULES
- No photos, scans, stock assets, HDRIs, recorded sound or AI video.
- Build the wing, the sky and the airfield in Blender with Python and Cycles.
  Write your own C++ renderer for the clouds, the rain, the window and the
  camera.
- Use real dimensions, speeds and physics. Lift off at 140 knots after a 28
  second roll. Never rush the climb: work out how high we are at every moment
  and show only what you would see from there. The wing droops when parked and
  bends up as it takes the load.
- Rain is a simulation. Drops stick until gravity or wind can move them, and
  sweep up what is in their way. No two look the same. Parked, they crawl. At
  140 knots they cross the window in a fraction of a second. Each one leaves a
  wet track that belongs to the glass: it stays when the drop has gone, thins
  out and breaks into beads. Nothing vanishes from one frame to the next. Every
  drop is a lens that shows the real view outside, upside down.
- Wheels on a wet runway throw up spray, until they leave the ground.
- No building is a plain box, even out of focus. The terminal and the hangars
  have windows, frames and doors, and some rooms are lit.
- Clouds need real multiple scattering, so that they glow near the sun and
  stay soft in the shade.
- The phone is part of the scene. Give it hand shake, depth of field from its
  real aperture, focus breathing, autofocus that hunts, exposure and white
  balance that react late, bloom, flare, local tone mapping and grain.
- Sound follows the same timeline as the picture: rain on the roof, engines
  spooling up, runway joints that come faster and faster, landing gear, cabin
  chimes. The engines are big, so their roar is deep and rough, without a
  whistle on top. It must still be clear on a phone speaker from the first
  second to the last.

ALSO MAKE A VERTICAL VERSION
4:5, 1080 x 1350, with a caption under the picture that says it is a 3D
rendering. Open with two shots side by side, one in the rain and one at sunset.
A slider moves across both and strips them down to materials, then solids, then
triangles. Use the real models and the same camera, so that everything lines
up. One last slide brings in the film from the beginning.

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
| Sky | [`sky.py`](src/blender/sky.py) | The sunset above the clouds |

Then a C++ program, [`src/film`](src/film), makes each frame in the order that light travels:

1. **Outside.** The airfield, or the cloud deck. [Clouds](src/clouds) are a volume 8 km across. The light that bounces around inside it is worked out in advance by following 10 million photons.
2. **[Spray](src/film/spray.h).** The wheels and the jets throw water off the runway. It hangs in the air and is left behind.
3. **Wing.** The passes are mixed to match the light at that moment, then bent to follow the camera and the flex of the wing.
4. **Lens blur.** The phone's aperture is 3.85 mm wide. The size of every blurred light follows from that.
5. **Rain.** Thousands of drops are [simulated](src/film/rain.cpp) on the outer pane. Running drops leave tracks, which drain and break into beads in their own time. Every drop and every track is [traced as a small lens](src/film/water.h), at up to 96 moments of each exposure.
6. **[Window](src/film/window.h).** The moulded surround is lit by what is outside it.
7. **Camera.** Bloom, flare, late exposure, white balance, local tone mapping and grain.

[`src/sound.py`](src/sound.py) builds the sound from noise and sine waves on the same timeline.

These are the same models without the light, as a 3D artist would see them while working:

![Both shots as a finished picture, then with plain materials, as grey solids, and as triangles](docs/images/breakdown.jpg)

[`src/blender/viewport.py`](src/blender/viewport.py) makes these views, and [`src/vertical.py`](src/vertical.py) puts them in front of the vertical version.

## Change it

| To change | Edit | Then delete these from `work/` |
| --- | --- | --- |
| When things happen | the beats at the top of `src/timeline.py` | `outside`, `readings.f32`, `white.f32`, `sound*.wav`, `segments`, `viewport` |
| The rain | `src/film/rain.cpp`, `src/film/water.h` | `segments`, `viewport` |
| The spray | `src/film/spray.h` | `readings.f32`, `white.f32`, `segments` |
| The airfield | `src/blender/airfield.py` | `outside`, `readings.f32`, `white.f32`, `segments`, `viewport` |
| The sound | `src/sound.py` | `sound*.wav` |
| The caption of the vertical version | the top of `src/vertical.py` | nothing |

Use `./render.sh frame 900` to check one frame before you render the film again. Frame 900 is at 30 seconds.

## Version 2

People who watched the first version found six mistakes in it. All six were real, and version 2 fixes them.

| What was wrong | What changed |
| --- | --- |
| A drop took its whole trail with it when it left the window | A track now stays on the glass, drains and breaks into beads |
| All running drops had the same outline | Each one has its own size, width, taper, wobble and path |
| At speed, drops swam across the window instead of being torn across it | They are six to seven times faster, and leave thin streaks |
| The airport buildings had no windows | The terminal, tower, hangars and offices have windows, frames and doors. One hangar is open |
| No water came off the wet runway | The wheels and the jets throw up spray until the plane lifts off |
| The engines were too high-pitched for a plane of this size | The roar is almost an octave deeper, and a whistle at 2.7 kHz is gone |

The first version is still in the [history](https://github.com/elcronos/window-seat/tree/52fff1c).

## License

[MIT](LICENSE). You can use the code and anything you render with it.

Two parts come from others, with their own terms: the caption font, [Inter](src/fonts/LICENSE.txt), and the maths functions in [`same.h`](src/same.h), which follow Arm's Optimized Routines and fdlibm.
