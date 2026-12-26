#pragma once
// Rain on the outer pane: a small particle simulation. water.h draws it.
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

struct Rain {
  static constexpr float START = -14;          // seconds of rain before the film begins
  static constexpr float SHUTTER = 1 / 110.f;  // exposure time of the camera
  const Timeline* T = nullptr;
  vector<Drop> drops;
  vector<Runner> runners;
  vector<std::shared_ptr<Track>> tracks;
  Rng r{4242};
  double t = START;

  // what the weather and the speed do to the glass at this moment
  float wind = 0;     // dynamic pressure: 1 at 65 m/s
  float parked = 1;   // 1 when standing still, 0 at speed
  float blown = 0;    // the other way round
  float fall = 0;     // rain
  float heading = 0;  // direction a drop is pushed in: 0 is aft, negative is down
  float letGo = 0;    // radius at which a drop starts to run
  float held = 0;     // 1 once the drops that are left stay where they are

  float lognormal(float median, float sigma) {
    float a = r.f() + 1e-7f, b = r.f();
    return median * expf(sigma * sqrtf(-2 * logf(a)) * cosf(6.2831853f * b));
  }

  Drop make(float u, float v, float radius) {
    Drop d;
    d.u = u;
    d.v = v;
    d.r = radius;
    d.age = 9;
    float k = sat((radius - .15f) / 1.2f);
    d.a2 = (.02f + .13f * k) * (r.f() * 2 - 1);
    d.p2 = r.f() * 6.283f;
    d.a3 = (.012f + .075f * k) * (r.f() * 2 - 1);
    d.p3 = r.f() * 6.283f;
    d.contact = (38 + 34 * r.f()) * D2R;
    d.dir = 0;
    d.stretch = 1 + .10f * k * r.f();
    return d;
  }

  // a drop, with one or two lobes on the bigger ones so they are not perfect circles
  void splat(float u, float v, float radius, float age, float stretch = 1, float dir = 0) {
    Drop d = make(u, v, radius);
    d.age = age;
    if (stretch > 1) {
      d.stretch = stretch;
      d.dir = dir;
    }
    drops.push_back(d);
    if (radius > .38f && r.f() < .55f) {
      int k = 1 + (r.f() < .4f);
      for (int i = 0; i < k; i++) {
        float a = r.f() * 6.283f, q = radius * (.55f + .35f * r.f());
        Drop e = make(u + cosf(a) * radius * (.55f + .45f * r.f()) * 1.25f,
                      v + sinf(a) * radius * (.55f + .35f * r.f()), q);
        e.age = age;
        e.contact = d.contact * (.85f + .25f * r.f());
        drops.push_back(e);
      }
    }
  }

  // Every runner gets a character of its own: how wide its track is, how it narrows, how much it weaves.
  void run(float u, float v, float volume, float speed = 0) {
    Runner h;
    h.u = u;
    h.v = v;
    h.volume = volume;
    h.speed = speed;
    h.seed = r.f() * 1000;
    h.contact = (34 + 32 * r.f()) * D2R;
    h.slim = clampf(lognormal(.38f, .45f), .14f, .90f);
    h.taper = 1.1f + 5.f * r.f() * r.f();
    h.weave = .35f + 1.3f * r.f();
    h.lives = clampf(lognormal(1, .5f), .35f, 3.f);
    h.since = 0;
    h.next = 1 + 2 * r.f();
    h.pinch = .6f;
    h.travelled = h.node = 0;
    h.track = std::make_shared<Track>();
    tracks.push_back(h.track);
    runners.push_back(h);
  }

  void init(const Timeline& timeline) {
    T = &timeline;
    for (int i = 0; i < 90000; i++) {
      float u = -135 + 270 * r.f(), v = -180 + 360 * r.f();
      float density = .5f + .9f * n2(u / 38, v / 38, 91) + .4f * n2(u / 11, v / 11, 92);
      if (r.f() > density) continue;
      float q = r.f();
      float radius = q < .72f    ? lognormal(.085f, .35f)
                     : q < .935f ? lognormal(.19f, .40f)
                     : q < .986f ? lognormal(.46f, .36f)
                                 : lognormal(1.05f, .28f);
      splat(u, v, clampf(radius, .045f, 1.9f), 9);
    }
    for (auto& k : leaks) k.until = START;
    while (t < 0) step(1 / 60.f);
  }

  // grid over the pane, 4 mm cells, to find neighbours
  static const int CU = 70, CV = 92;
  vector<int> cell, chain;
  vector<uint8_t> dead;
  int cellAt(float u, float v) const {
    int a = (int)((u + 140) / 4), b = (int)((v + 184) / 4);
    return a < 0 || b < 0 || a >= CU || b >= CV ? -1 : b * CU + a;
  }
  void hash() {
    cell.assign(CU * CV, -1);
    chain.assign(drops.size(), -1);
    for (size_t i = 0; i < drops.size(); i++) {
      int c = cellAt(drops[i].u, drops[i].v);
      if (c >= 0) {
        chain[i] = cell[c];
        cell[c] = i;
      }
    }
  }

  // Water collects in the seal along the front edge of the window. At speed it escapes at a few weak spots, which
  // move.
  struct Leak {
    float v, rate;
    double until;
  } leaks[16];

  void step(float dt) {
    t += dt;
    const float air = T->at(t, AIRSPEED), aoa = T->at(t, AOA) * D2R, clock = T->at(t, CLOCK);
    fall = T->at(t, RAINFALL);
    wind = (air / 65) * (air / 65);
    if (clock > 14) wind *= 1 - .55f * smooth(14.f, 18.f, clock);
    parked = expf(-9 * wind);
    blown = sat(wind * 1.6f);
    // aft with the wind, down with gravity, and up a little when the nose is up
    heading = atan2f(wind * sinf(aoa) - .0733f, wind * cosf(aoa));
    letGo = min(1.85f, .64f / powf(max(wind, .02f), .6f));
    held = smooth(1.f, 9.f, clock);  // as the rain thins out in the cloud, what is left has found places that hold it
    letGo *= 1 + 2.6f * held;

    hash();
    dead.assign(drops.size(), 0);
    const size_t before = drops.size();
    land(dt);
    arrive(dt, clock);

    // heavy drops let go
    for (size_t i = 0; i < before; i++) {
      Drop& d = drops[i];
      if (dead[i] || d.r <= letGo * (.8f + .5f * d.p2 / 6.283f) || d.age <= mixf(.15f, .03f, blown)) continue;
      if (r.f() >= dt * (2.6f + 5 * blown)) continue;
      run(d.u, d.v, CAP * d.r * d.r * d.r);
      dead[i] = 1;
    }
    for (size_t i = 0; i < runners.size(); i++) move(runners[i], dt);
    meet();
    settle(before);
    dry(dt, clock);
  }

  // new raindrops, the bigger ones with a few satellites
  void land(float dt) {
    float expect = 520 * fall * (1 + 1.1f * blown + .9f * held) * dt;
    int landing = (int)expect + (r.f() < expect - (int)expect);
    for (int i = 0; i < landing; i++) {
      float u = -135 + 270 * r.f(), v = -180 + 360 * r.f(), q = r.f();
      float radius = q < .70f                   ? lognormal(.13f, .42f)
                     : q < .945f - .06f * blown ? lognormal(.36f, .36f)
                                                : lognormal(.92f, .25f);
      radius = clampf(radius, .05f, 1.7f) * (1 - .22f * blown);
      if (radius > letGo * (1 + r.f()) && r.f() < blown) {  // too heavy for this wind: it never comes to rest
        run(u, v, CAP * radius * radius * radius, 400 * wind);
        continue;
      }
      splat(u, v, radius, 0, 1 + (.25f + .9f * r.f()) * sat(wind * 1.6f + .12f), -heading);
      if (radius > .5f)
        for (int k = 0; k < 4; k++) {
          float s = radius * (1.5f + 2.2f * r.f()), b = r.f() * 6.283f;
          Drop e = make(u + mixf(cosf(b) * s, -fabsf(cosf(b)) * s * 1.6f, blown), v + sinf(b) * s,
                        radius * (.10f + .16f * r.f()));
          e.age = 0;
          drops.push_back(e);
        }
    }
  }

  // water from outside the window: down from the roof when parked, out of the seal at the front edge at speed
  void arrive(float dt, float clock) {
    for (auto& k : leaks) {
      if (t >= k.until) {
        k.v = -175 + 350 * r.f();
        k.rate = lognormal(3.2f, .9f);
        k.until = t + .8f + 5 * r.f();
      }
      float often = min(k.rate, 12.f) * fall * powf(wind, .8f);
      if (clock > 12) often += .02f * (1 - smooth(17.f, 22.f, clock));
      if (r.f() >= often * dt) continue;
      float a = clampf(lognormal(mixf(1.45f, .74f, sat((wind - .15f) / .7f)), .30f), .35f, 2.2f);
      run(134, k.v + 1.2f * (r.f() - .5f), CAP * a * a * a, 200 * wind);
    }
    if (r.f() < 2.8f * fall * parked * dt) {
      float u = -128 + 256 * r.f(), a = clampf(lognormal(1.75f, .20f), 1.4f, 2.5f);
      run(u, 178, CAP * a * a * a);
    }
  }

  void move(Runner& h, float dt) {
    float size = cbrtf(h.volume / CAP);
    // The glass holds some places more than others, and the air near it is never steady.
    const float grip = n2(h.u / 6.5f, h.v / 6.5f, 17) + .4f * n2(h.u / 2.1f, h.v / 2.1f, 18);
    const float gust = 1 + .55f * n2((float)t * 5.f, h.seed, 19) + .35f * n2((float)t * 17, h.seed, 20);
    float want = 34 * powf(max(0.f, size - .42f), 1.15f) * clampf(.12f + 1.25f * (.5f + .9f * grip), .06f, 1.7f);
    want *= parked;
    want += 2000 * powf(size, 1.25f) * max(0.f, wind - .10f / size) * clampf(.75f + 1.1f * grip, .10f, 1.9f);
    want = min(want * gust, 3000.f);
    h.speed += (want - h.speed) * (1 - expf(-dt / mixf(.045f + .02f * size, .012f + .012f * size, blown)));

    const int steps = 1 + (int)(h.speed * dt / (.35f * size + .05f));
    const float ds = h.speed * dt / steps, calm = mixf(1.35f, .26f, blown) * h.weave;
    for (int k = 1; k <= steps && h.volume > 0; k++) {
      const double when = t - dt + dt * (k / (double)steps);
      float a =
          heading + calm * (.42f * n2(h.u / 8.5f, h.v / 5.f, 23) + .24f * n2(h.u / 2.8f, h.v / 2.6f + h.seed, 24) +
                            .12f * n2(h.u / 1.3f + h.seed, h.v / 1.3f, 25));
      const float cu = -cosf(a), cv = sinf(a);
      h.u += cu * ds;
      h.v += cv * ds;
      h.since += ds;
      h.travelled += ds;
      sweep(h, size, cu, cv);
      size = cbrtf(h.volume / CAP);
      if (h.travelled - h.node > .30f * size + .12f || h.track->p.empty()) layNode(h, size, when);
      if (h.since > h.next) leaveBead(h, size, a);
      h.past.push_back({when, h.u, h.v, size, h.speed});
    }
    h.volume *= 1 - dt * .10f;
    size_t old = 0;
    while (old + 2 < h.past.size() && h.past[old + 1].t < t - 1.2f * SHUTTER) old++;
    h.past.erase(h.past.begin(), h.past.begin() + old);
  }

  // Take in everything in the way. Two drops that join meet in the middle, so a runner jerks towards what it hits.
  void sweep(Runner& h, float size, float cu, float cv) {
    int R = (int)ceilf((size + 2) / 4), ca = (int)((h.u + 140) / 4), cb = (int)((h.v + 184) / 4);
    for (int b = max(0, cb - R); b <= min(CV - 1, cb + R); b++)
      for (int c = max(0, ca - R); c <= min(CU - 1, ca + R); c++)
        for (int i = cell[b * CU + c]; i >= 0; i = chain[i]) {
          if (dead[i]) continue;
          float x = drops[i].u - h.u, y = drops[i].v - h.v, rs = drops[i].r;
          if (drops[i].age < .3f && x * cu + y * cv < 0) continue;  // a bead it has just left behind
          float reach = size * .98f + rs * .55f;
          if (x * x + y * y >= reach * reach) continue;
          float add = CAP * rs * rs * rs, w = .8f * add / (h.volume + add);
          h.u += x * w;
          h.v += y * w;
          h.volume += add;
          dead[i] = 1;
        }
  }

  void layNode(Runner& h, float size, double when) {
    const float s = h.travelled,
                width = size * h.slim * mixf(1.15f, .80f, blown) *
                        max(.25f, 1 + .55f * n2(s / 7.f, h.seed, 31) + .35f * n2(s / 1.9f, h.seed, 32));
    // halfway between two beads the water pinches off first
    const float half = sinf((float)M_PI * sat(h.since / h.next));
    const float lasts =
        mixf(1.5f, .46f, blown) * h.lives * (1 - h.pinch * half * half) * max(.3f, 1 + .5f * n2(s / 4.f, h.seed, 33));
    const float steep = tanf(.5f * (15 + 14 * h.contact) * D2R);
    h.track->p.push_back({h.u, h.v, width, steep, lasts, when});
    h.volume -= .35f * width * width * steep * (s - h.node);
    h.node = s;
  }

  void leaveBead(Runner& h, float size, float a) {
    h.since = 0;
    h.next = clampf(lognormal(mixf(2.2f, 3.4f, blown), .8f), .8f, 20.f) * (.5f + .5f * size);
    h.pinch = .30f + .60f * r.f();
    const auto& p = h.track->p;
    const size_t back = min(p.size(), (size_t)4);
    if (back < 4) return;
    const auto& at = p[p.size() - back];
    float bead = size * (r.f() < .25f ? .22f + .14f * r.f() : .09f + .13f * r.f()) * mixf(1.f, .8f, blown);
    bead = clampf(bead, .055f, .36f);
    Drop d = make(at.u, at.v + (r.f() - .5f) * at.width * .8f, bead);
    d.age = 0;
    d.stretch = 1.3f + 1.4f * r.f();
    d.dir = -a;
    h.volume -= CAP * bead * bead * bead;
    drops.push_back(d);
    if (r.f() < .4f) {
      Drop e = make(at.u + size * (r.f() - .5f), at.v + (r.f() - .5f) * size * 1.3f, max(.05f, bead * .45f));
      e.age = 0;
      drops.push_back(e);
    }
  }

  // runners that touch become one, and those that are too small or have left the pane end here. Their tracks stay.
  void meet() {
    for (size_t i = 0; i < runners.size(); i++)
      for (size_t j = i + 1; j < runners.size(); j++) {
        Runner &p = runners[i], &q = runners[j];
        if (p.volume <= 0 || q.volume <= 0) continue;
        float ri = cbrtf(p.volume / CAP), rj = cbrtf(q.volume / CAP);
        if (hypotf(p.u - q.u, p.v - q.v) >= .85f * (ri + rj)) continue;
        Runner &big = ri > rj ? p : q, &small = ri > rj ? q : p;
        big.volume += small.volume;
        small.volume = 0;
      }
    const float least = max(.19f, .50f * parked);
    for (size_t i = 0; i < runners.size();) {
      Runner& h = runners[i];
      const float size = h.volume > 0 ? cbrtf(h.volume / CAP) : 0;
      const bool stops = h.volume > 0 && (size < least || (h.speed < 2 && h.travelled > 1));
      if (h.volume > 0 && h.u > -139 && fabsf(h.v) < 184 && !stops) {
        i++;
        continue;
      }
      release(h);
      if (stops) {  // it is a drop again
        Drop d = make(h.u, h.v, size);
        d.stretch = 1.35f;
        d.dir = -heading;
        d.contact = h.contact;
        drops.push_back(d);
        drops.back().age = .06f;
      }
      if (i + 1 < runners.size()) runners[i] = std::move(runners.back());
      runners.pop_back();
    }
  }

  // The drop was drawn narrowing into its track. Without it, that shape becomes part of the track.
  void release(Runner& h) {
    const float size = h.past.empty() ? 0 : h.past.back().size;
    float d = 0, u = h.u, v = h.v;
    auto& p = h.track->p;
    for (size_t i = p.size(); i-- > 0;) {
      d += hypotf(p[i].u - u, p[i].v - v);
      u = p[i].u;
      v = p[i].v;
      if (d > h.taper * size) break;
      p[i].width = max(p[i].width, narrowing(d / (h.taper * size), size, p[i].width));
    }
  }
  static float narrowing(float d, float size,
                         float width) {  // half width behind a drop; d: 0 at the drop, 1 far away
    return mixf(.80f * size, width, sqrtf(smooth(0.f, 1.f, d)));
  }

  // new drops merge with what they land on
  void settle(size_t before) {
    for (size_t i = before; i < drops.size(); i++) {
      int c = cellAt(drops[i].u, drops[i].v);
      if (c < 0) continue;
      for (int j = cell[c]; j >= 0; j = chain[j]) {
        if (dead[j]) continue;
        Drop &a = drops[i], &b = drops[j];
        float x = b.u - a.u, y = b.v - a.v, s = (b.r + a.r) * .8f;
        if (x * x + y * y >= s * s) continue;
        float va = CAP * a.r * a.r * a.r, vb = CAP * b.r * b.r * b.r, w = vb / (va + vb);
        a.u += x * w;
        a.v += y * w;
        a.r = cbrtf((va + vb) / CAP);
        a.stretch = 1 + (a.stretch - 1) * (1 - w);
        dead[j] = 1;
      }
    }
  }

  // drop what is gone from the lists; above the clouds the glass slowly dries
  void dry(float dt, float clock) {
    const float shrink = clock > 15 ? 1 - dt * .030f : 1;
    dead.resize(drops.size(), 0);
    size_t n = 0;
    for (size_t i = 0; i < drops.size(); i++)
      if (!dead[i] && drops[i].u > -139) {
        drops[n] = drops[i];
        drops[n].age += dt;
        drops[n].r *= shrink;
        if (drops[n].r > .05f) n++;
      }
    drops.resize(n);
    for (auto& k : tracks) {
      size_t old = 0;
      while (old < k->p.size() && k->p[old].laid + k->p[old].lasts < t - SHUTTER) old++;
      if (old > 200 || old == k->p.size()) k->p.erase(k->p.begin(), k->p.begin() + old);
    }
    n = 0;
    for (auto& k : tracks)
      if (k.use_count() > 1 || !k->p.empty()) tracks[n++] = k;
    tracks.resize(n);
  }

  // Always advance frame by frame. The steps are then the same wherever a render starts, so segments join up exactly.
  int frame = -1;
  void advanceTo(int f) {
    for (int k = frame + 1; k <= f; k++) {
      double until = k / (double)FPS;
      while (t < until - 1e-6) step((float)min(1 / 120., until - t));
      t = until;
    }
    frame = max(frame, f);
  }
};
