#pragma once
// Water thrown up from the wet runway. The nose wheels push it out sideways in two sheets that pass under the wings,
// the main wheels do the same further back, and the jets blow what is left into a mist.
//
// Everything is in metres, relative to the point on the runway under the cabin: x forward, y out of the left window,
// z up. Spray hangs in the air while the aircraft leaves it behind, so its pattern is tied to the ground.
#include "camera.h"

struct Spray {
  static constexpr float EYE = 3.7f;         // height of the cabin origin above the runway, as in airfield.py
  static constexpr float LEFT_BEHIND = .8f;  // it still moves along a little: this much of our speed is lost at once
  struct Source {
    float x, y;            // where the water leaves the ground
    float out, up, thick;  // how fast it spreads sideways and upwards, and how thick the sheet gets, per metre aft
    float amount;
    Column lifts;       // what tells that it has left the ground: the pitch for the nose wheels, else the height
    float from, until;  // the spray stops while that goes from here to there
  };
  const Timeline* T = nullptr;
  float v = 0, travelled = 0, seconds = 0;
  vector<Source> sources;

  void set(const Timeline& timeline, float time) {
    T = &timeline;
    seconds = time;
    v = T->at(time, SPEED);
    travelled = T->at(time, RUNWAY_X);
    sources.clear();
    const float rolling = smooth(9.f, 48.f, v), flat = 1 - .25f * smooth(40.f, 70.f, v);
    if (rolling <= 0 || T->at(max(0.f, time - 1), HEIGHT) > 8) return;
    sources.push_back({13.5f, .3f, .50f * flat, .30f, .10f, 1.35f * rolling, PITCH, .5f, 2.0f});
    sources.push_back({.6f, 3.2f, .62f * flat, .55f, .20f, 1.6f * rolling, HEIGHT, 0, .15f});
    sources.push_back({-2.f, 4.8f, .16f, .34f, .22f, 1.2f * smooth(4.f, 20.f, v), HEIGHT, 1, 8});
  }
  bool any() const { return !sources.empty(); }

  // Filaments, drawn out along the way we go: length and height of the largest in metres, then finer and finer.
  float shreds(float x, float y, float z) const {
    float sum = 0, size = 1, share = .85f;
    for (int k = 0; k < 4; k++) {
      sum += share * perlin(x / (3.2f * powf(size, .8f)), z / (1.0f * size), y / 1.3f + seconds * 1.5f + 7 * k, 4096,
                            4096, 73 + k);
      size *= .45f;
      share *= .78f;
    }
    return sum;
  }

  // light: thick shreds catch more of the sky than the gaps between them
  float density(V3 p, float& light) const {
    const float x = p.x + LEFT_BEHIND * travelled;
    float sum = 0, torn = 0;
    for (const Source& k : sources) {
      const float aft = k.x - p.x;
      if (aft < .3f) continue;
      const float tall = .25f + k.up * aft / (1 + aft / 40), wide = .3f + k.thick * aft;
      const float side = (fabsf(p.y) - k.y - k.out * aft) / wide, h = max(0.f, p.z) / tall;
      if (fabsf(side) > 2.2f || h > 1.9f) continue;
      // what is here now left the ground a moment ago
      const float gone = smooth(k.from, k.until, T->at(max(0.f, seconds - aft / (LEFT_BEHIND * v)), k.lifts));
      if (gone >= 1) continue;
      if (sum == 0) {
        // the runway is not equally wet everywhere, and what comes off it is torn apart by the wind
        const float puddle = perlin(x / 26, .5f, .5f, 4096, 4096, 71) + .5f * perlin(x / 9, .5f, .5f, 4096, 4096, 72);
        torn = shreds(x, p.y, p.z) + .6f * puddle;
      }
      sum += (1 - gone) * k.amount / wide * expf(-side * side) * smooth(-.10f, .95f, torn + 1.10f - 1.5f * h);
    }
    light = .60f + .24f * sat(p.z / 2.6f) + .20f * sat(.5f + .6f * torn);  // and it is darker underneath
    return sum;
  }

  // Looking from p in direction d: how much of what is behind the spray still gets through, and how bright it is.
  void look(V3 p, V3 d, float jitter, float& through, float& shade) const {
    through = 1;
    shade = 0;
    const float top = 5.5f;
    if (d.z > .10f || (p.z > top && d.z >= 0)) return;
    float from = p.z > top ? (p.z - top) / -d.z : 1.2f;
    const float to = min(from + 30, d.z < -1e-3f ? p.z / -d.z : 1e9f);
    float lit = 0;
    for (int i = 0; i < 30 && from < to; i++) {
      const float step = .22f + .075f * from;
      float light = 0;
      const float t = expf(-step * density(p + d * (from + step * jitter), light));
      lit += through * (1 - t) * light;
      through *= t;
      from += step;
    }
    if (through < 1) shade = lit / (1 - through);
  }
};
