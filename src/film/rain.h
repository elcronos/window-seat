#pragma once
// Rain on the outer pane: a small particle simulation. rain.cpp runs it, water.h draws it.
//
// Units are millimetres on the pane (u forward, v up) and seconds. Drops sit still until they are heavy enough, or
// the wind strong enough, to move them. Then they become runners: they sweep up whatever is in their way and lay a
// track of water behind them. Parked, gravity wins and they crawl down. At speed the wind wins, and they are torn
// across the window in a fraction of a second.
//
// A track belongs to the glass, not to the drop that made it. It drains, pinches off and breaks into beads in its own
// time, whether its runner is still going, has stopped, or left the window long ago.
//
// Nothing in here knows about the shot. It only reads the airspeed, rain and attitude at each moment.
#include <memory>

#include "camera.h"
#include "../same.h"

using same::muladd;

static const float CAP = 1.05f;  // volume of a drop is CAP r^3

struct Drop {
  float u, v, r, age;
  float a2, p2, a3, p3;  // two harmonics that make the outline irregular
  float contact;         // contact angle, radians
  float dir, stretch;    // direction and amount of elongation
};

struct Track {
  struct Node {
    float u, v;
    float width;  // half width when it was laid
    float steep;  // how tall it was: tangent of half the contact angle
    float lasts;  // seconds until the water here has drained away
    double laid;
  };
  vector<Node> p;  // oldest first
};

struct Runner {
  float u, v, volume, speed;
  float seed, contact;
  float slim;             // width of the track, as a share of the drop
  float taper;            // how far the drop narrows into its track, in drop sizes
  float weave;            // how much it wanders
  float lives;            // how long its track lasts, 1 is normal
  float since, next;      // distance since the last bead, and from there to the next one
  float pinch;            // how much sooner the water between those two lets go
  float travelled, node;  // distance so far, and up to the last node of the track
  std::shared_ptr<Track> track;
  struct Moment {
    double t;
    float u, v, size, speed;
  };
  vector<Moment> past;  // the last hundredths of a second, for motion blur
};

static inline float n2(float x, float y, uint32_t seed) { return perlin(x, y, .5f, 4096, 4096, seed); }

// half width of the water behind a running drop; d: 0 at the drop, 1 far away
static inline float narrowing(float d, float size, float width) {
  return muladd(sqrtf(smooth(0.f, 1.f, d)), width - .80f * size, .80f * size);
}

struct Rain {
  static constexpr float START = -14;          // seconds of rain before the film begins
  static constexpr float SHUTTER = 1 / 110.f;  // exposure time of the camera
  vector<Drop> drops;
  vector<Runner> runners;
  vector<std::shared_ptr<Track>> tracks;
  double t = START;

  // what the weather and the speed do to the glass at this moment
  float wind = 0;     // dynamic pressure: 1 at 65 m/s
  float parked = 1;   // 1 when standing still, 0 at speed
  float blown = 0;    // the other way round
  float fall = 0;     // rain
  float heading = 0;  // direction a drop is pushed in: 0 is aft, negative is down
  float letGo = 0;    // radius at which a drop starts to run
  float held = 0;     // 1 once the drops that are left stay where they are

  void init(const Timeline& timeline);
  // Always advances frame by frame. The steps are then the same wherever a render starts, so segments join up
  // exactly.
  void advanceTo(int frame);

  // Changes if any drop is in another place or has another size. The constant is what all frames of the film give.
  uint64_t fingerprint() const;
  static const uint64_t OF_THE_FILM = 0xf14afeea7c9f9581;

 private:
  const Timeline* T = nullptr;
  Rng r{4242};
  int frame = -1;
  // grid over the pane, 4 mm cells, to find neighbours
  static const int CU = 70, CV = 92;
  vector<int> cell, chain;
  vector<uint8_t> dead;
  // Water collects in the seal along the front edge of the window. At speed it escapes at a few weak spots, which
  // move.
  struct Leak {
    float v, rate;
    double until;
  } leaks[16];

  float now(Column c) const;
  float lognormal(float median, float sigma);
  Drop make(float u, float v, float radius);
  void splat(float u, float v, float radius, float age, float stretch = 1, float dir = 0);
  void run(float u, float v, float volume, float speed = 0);
  static int cellAt(float u, float v);
  void hash();
  void step(float dt);
  void land(float dt);
  void arrive(float dt, float clock);
  void move(Runner& h, float dt);
  void sweep(Runner& h, float size, float c, float s);
  void layNode(Runner& h, float size, double when);
  void leaveBead(Runner& h, float size, float a);
  void meet();
  void release(Runner& h);
  void settle(size_t before);
  void dry(float dt, float clock);
};
