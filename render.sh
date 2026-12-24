#!/usr/bin/env bash
# Renders the film, from nothing to a finished video.
#
#   ./render.sh                 the film in 4K                    window-seat-4k.mp4
#   ./render.sh hd              1920 x 1080                       window-seat-hd.mp4
#   ./render.sh draft           960 x 540, with simpler light     window-seat-draft.mp4
#   ./render.sh vertical        1080 x 1350, for social feeds     window-seat-vertical.mp4
#   ./render.sh frame 2790      one 4K frame                      frame-2790.png
#
# Every step is skipped if its result is already in work/, so you can stop at any time and run the same command again.
# Delete a file or folder in work/ to have it made again.
set -euo pipefail
cd "$(dirname "$0")"

mode=${1:-4k}
name=$mode
case $mode in
  4k | frame) scale=1 ;;
  vertical) scale=1 name=4k ;; # made from the same 4K frames
  hd) scale=0.5 ;;
  draft) scale=0.25 ;;
  *) sed -n '2,12p' "$0"; exit 1 ;;
esac
quality=full
photons="120 40" # millions, from the sun and from the sky
view="416 10 1"  # the view behind the wing: width, samples, every how many frames
drops="192 10 2" # the same for the view in the raindrops
if [ "$mode" = draft ]; then
  quality=draft
  photons="25 10"
  view="208 4 3"
  drops="96 4 6"
  export WINDOW_SEAT_WORK=work/draft # keep the simpler light apart from the real thing
fi
work=${WINDOW_SEAT_WORK:-work}
mkdir -p "$work"
python=${PYTHON:-python3}

missing=
for tool in "$python" ffmpeg make; do command -v "$tool" >/dev/null || missing="$missing $tool"; done
[ -z "$missing" ] || { echo "Please install:$missing"; exit 1; }
"$python" -c "import bpy, cv2, numpy, OpenEXR, PIL, scipy" 2>/dev/null ||
  { echo "Python packages are missing. Run: pip install -r requirements.txt"; exit 1; }

step() { # step "what is happening" file-it-makes command...
  local what=$1 result=$2 start=$SECONDS
  shift 2
  [ -e "$work/$result" ] && return
  printf '%-46s' "$what"
  if ! "$@" >"$work/log.txt" 2>&1; then
    echo "failed"
    tail -20 "$work/log.txt"
    exit 1
  fi
  echo "$((SECONDS - start)) s"
}
done_after() { # run a command, then leave a marker
  local marker=$1
  shift
  "$@" && touch "$work/$marker"
}

make -s all
"$python" src/timeline.py >"$work/log.txt"
mkdir -p "$work/clouds" "$work/wing" "$work/segments"

step "Blue noise" noise.f32 "$python" src/noise.py
step "Evening sky" sky/dome_small.f32 "$python" src/blender/sky.py
step "Clouds: shape" clouds/density.bin build/cloud_shape
step "Clouds: light" clouds/skylight.bin build/cloud_light $photons
step "Clouds: what surrounds the wing" wing/around_4.f32 build/surroundings
step "Wing: paint, rivets, dirt" textures/flap_bump.png "$python" src/blender/wing_textures.py
step "Wing: 18 passes of light" wing/dome_sun.f32 "$python" src/blender/wing_passes.py $quality
step "Airfield: behind the wing" outside/view.done done_after outside/view.done \
  "$python" src/blender/airfield.py view 0 9999 "$work/outside" $view
step "Airfield: in the raindrops" outside/fisheye.done done_after outside/fisheye.done \
  "$python" src/blender/airfield.py fisheye 0 9999 "$work/outside" $drops
step "Exposure: light readings" readings.f32 build/film 0.0625 meter
step "Exposure: what the phone does" white.f32 "$python" src/exposure.py
step "Sound" sound.wav "$python" src/sound.py

if [ "$mode" = frame ]; then
  n=${2:-2790}
  build/film $scale still "$work/frame-%d.ppm" "$n"
  ffmpeg -v error -y -i "$work/frame-$n.ppm" "frame-$n.png"
  rm "$work/frame-$n.ppm"
  echo "frame-$n.png"
  exit
fi

# The film itself, in segments of two seconds. A segment only gets its final name once it is complete.
size=$("$python" -c "print('%dx%d' % (3840 * $scale, 2160 * $scale))")
frames=$("$python" -c "import sys; sys.path.insert(0, 'src'); import timeline; print(timeline.FRAMES)")
list="$work/segments/$name.txt"
: >"$list"
for ((a = 0; a < frames; a += 60)); do
  b=$((a + 60 < frames ? a + 60 : frames))
  file=$(printf '%s-%04d.mp4' "$name" "$a")
  echo "file '$file'" >>"$list"
  step "Film: seconds $((a / 30)) to $((b / 30))" "segments/$file" bash -o pipefail -c "
    build/film $scale seq $a $b |
      ffmpeg -v error -y -f rawvideo -pix_fmt rgb24 -s $size -r 30 -i - -c:v libx264 -preset veryfast -crf 12 \
        -pix_fmt yuv420p -vf scale=out_color_matrix=bt709:out_range=tv -colorspace bt709 -color_primaries bt709 \
        -color_trc bt709 -color_range tv '$work/segments/part-$file' &&
    mv '$work/segments/part-$file' '$work/segments/$file'"
done

out="window-seat-$mode.mp4"
if [ "$mode" = vertical ]; then
  mkdir -p "$work/viewport"
  step "Opening: raindrops of both shots" viewport/water_2886.bin \
    bash -c "build/film 1 water 14 186 && build/film 1 water 2715 2887"
  for shot in rain sunset; do
    step "Opening: $shot, materials" viewport/${shot}_material_103.png "$python" src/blender/viewport.py $shot material 36 104
    step "Opening: $shot, solids" viewport/${shot}_solid_129.png "$python" src/blender/viewport.py $shot solid 62 130
    step "Opening: $shot, triangles" viewport/${shot}_triangles_167.png "$python" src/blender/viewport.py $shot triangles 88 168
  done
  step "Sound, with a lead-in" sound-vertical.wav "$python" src/sound.py 4.733333
  "$python" src/vertical.py "$list" "$out"
  echo "$out"
  exit
fi
ffmpeg -v error -y -f concat -safe 0 -i "$list" -i "$work/sound.wav" -map 0:v -map 1:a -c:v libx264 -preset medium \
  -crf 22 -profile:v high -pix_fmt yuv420p -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv \
  -c:a aac -b:a 256k -movflags +faststart "$out"
echo "$out"
