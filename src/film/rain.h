#pragma once
// Rain on the outer pane: a small particle simulation, and a renderer that treats every drop as a lens.
//
// Units are millimetres on the pane (u forward, v up) and seconds. Drops sit still until they are heavy enough, or
// the wind strong enough, to move them. Then they become runners: they sweep up whatever is in their way, leave a wet
// trail, and shed small beads behind them. Parked, gravity wins and they run down. At speed the wind wins and they
// race backwards. Nothing in here knows about the shot; it only reads the airspeed, rain and attitude at each moment.
#include "camera.h"

static const float CAP = 1.05f;  // volume of a drop is CAP r^3

struct Drop {
  float u, v, r, age;
  float a2, p2, a3, p3;  // two harmonics that make the outline irregular
  float contact;         // contact angle, radians
  float dir, stretch;    // direction and amount of elongation
};

struct Runner {
  float u, v, volume, seed, since, next, speed;
  float contact, length;
  int n;  // points of its path so far, newest first
  float hu[64], hv[64];
};

static inline float n2(float x, float y, uint32_t seed) { return perlin(x, y, .5f, 4096, 4096, seed); }

struct Rain {
  static constexpr float START = -14;  // seconds of rain before the film begins
  const Timeline* T = nullptr;
  vector<Drop> drops;
  vector<Runner> runners;
  Rng r{4242};
  double t = START;

  // ---------------------------------------------------------------------------------------------------------------
  // simulation
  // ---------------------------------------------------------------------------------------------------------------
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

  void run(float u, float v, float volume, float next, float length) {
    Runner h;
    h.u = u;
    h.v = v;
    h.volume = volume;
    h.seed = r.f() * 100;
    h.since = 0;
    h.next = next;
    h.speed = 0;
    h.n = 0;
    h.contact = (46 + 16 * r.f()) * D2R;
    h.length = length;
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
    while (t < 0) step(1 / 60.f);
  }

  // grid over the pane, 4 mm cells, to find neighbours
  static const int CU = 70, CV = 92;
  vector<int> cell, chain;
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

  static float tail(const Runner& h) { return min(63.f, 4 + sat(h.speed / 190.f) * h.length / .24f * .95f); }

  void step(float dt) {
    t += dt;
    const float air = T->at(t, AIRSPEED), fall = T->at(t, RAINFALL), aoa = T->at(t, AOA) * D2R;
    const float clock = T->at(t, CLOCK);
    float wind = (air / 65) * (air / 65);  // dynamic pressure: 1 at 65 m/s
    if (clock > 14) wind *= 1 - .55f * smooth(14.f, 18.f, clock);
    const float parked = expf(-9 * wind);

    // The pull on a drop: aft with the wind, down with gravity. The wind lifts it when the nose is up.
    const float gravity = .0733f;
    const float heading = atan2f(wind * sinf(aoa) - gravity, wind * cosf(aoa));
    const float pace = sqrtf(132 * wind * 132 * wind + 34 * 34);
    const float letGo =
        min(1.85f, 1.18f / powf(max(wind, .02f), wind < 1 ? .30f : .42f));  // radius at which a drop starts to run

    hash();
    vector<uint8_t> dead(drops.size(), 0);
    const size_t before = drops.size();

    // new raindrops, the bigger ones with a few satellites
    float expect = 520 * fall * dt;
    int landing = (int)expect + (r.f() < expect - (int)expect);
    const float blown = sat(wind * 1.6f);
    for (int i = 0; i < landing; i++) {
      float u = -135 + 270 * r.f(), v = -180 + 360 * r.f(), q = r.f();
      float radius = q < .70f ? lognormal(.13f, .42f) : q < .945f ? lognormal(.36f, .36f) : lognormal(.92f, .25f);
      radius = clampf(radius, .05f, 1.7f);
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

    // water arriving from outside the window: down from the roof when parked, from the front edge at speed
    float front = 9.5f * fall * powf(wind, wind < 1 ? .75f : 1.f) * dt;
    if (clock > 12) front += .25f * dt * (1 - smooth(17.f, 22.f, clock));
    if (r.f() < front) {
      // slower wind lets more water gather before it moves
      float v = -175 + 350 * r.f(),
            a = clampf(lognormal(mixf(1.55f, 1.02f, sat((wind - .15f) / .7f)), .34f), .6f, 2.4f);
      run(134, v, CAP * a * a * a, 2, 9 + 16 * r.f());
    }
    if (r.f() < 1.5f * fall * parked * dt) {
      float u = -128 + 256 * r.f(), a = clampf(lognormal(1.75f, .20f), 1.4f, 2.5f);
      run(u, 178, CAP * a * a * a, 2, 12 + 14 * r.f());
    }

    // heavy drops let go
    for (size_t i = 0; i < before; i++) {
      Drop& d = drops[i];
      if (dead[i] || d.r <= letGo * (.8f + .5f * d.p2 / 6.283f) || d.age <= .15f || r.f() >= dt * 2.6f) continue;
      run(d.u, d.v, CAP * d.r * d.r * d.r, 1.5f, 7 + 13 * r.f());
      dead[i] = 1;
    }

    for (auto& h : runners) {
      float size = cbrtf(h.volume / CAP);
      float grip = .5f + .9f * n2(h.u / 6.5f, h.v / 6.5f, 17) + .35f * n2(h.u / 2.1f, h.v / 2.1f, 18);
      float gust = 1 + .45f * n2((float)t * 2.6f, h.seed, 19) + .25f * n2((float)t * 9, h.seed, 20);
      float want = pace * powf(max(0.f, size - .42f), 1.15f) * clampf(.12f + 1.25f * grip, .06f, 1.7f) * gust;
      h.speed += (clampf(want, 0, 520) - h.speed) * (1 - expf(-dt / (.045f + .02f * size)));
      float wander = .42f * n2(h.u / 8.5f, h.v / 5.f, 23) + .24f * n2(h.u / 2.8f, h.v / 2.6f + h.seed, 24) +
                     .10f * n2(h.u / 1.3f + h.seed, h.v, 25);
      float a = heading + wander * (1 + .35f * parked);
      float du = -cosf(a) * h.speed * dt, dv = sinf(a) * h.speed * dt;
      h.u += du;
      h.v += dv;
      h.since += sqrtf(du * du + dv * dv);
      if (h.n == 0 || hypotf(h.u - h.hu[0], h.v - h.hv[0]) > .24f * size) {
        for (int i = 63; i > 0; i--) {
          h.hu[i] = h.hu[i - 1];
          h.hv[i] = h.hv[i - 1];
        }
        h.hu[0] = h.u;
        h.hv[0] = h.v;
        h.n = min(64, h.n + 1);
      }
      // sweep up everything in the way
      int R = (int)ceilf((size + 2) / 4), ca = (int)((h.u + 140) / 4), cb = (int)((h.v + 184) / 4);
      for (int b = max(0, cb - R); b <= min(CV - 1, cb + R); b++)
        for (int c = max(0, ca - R); c <= min(CU - 1, ca + R); c++)
          for (int i = cell[b * CU + c]; i >= 0; i = chain[i]) {
            if (dead[i]) continue;
            float x = drops[i].u - h.u, y = drops[i].v - h.v, rs = drops[i].r;
            if (drops[i].age < .10f && rs < .5f * size && x > 0) continue;
            float reach = size * .98f + rs * .55f;
            if (x * x + y * y < reach * reach) {
              h.volume += CAP * rs * rs * rs;
              dead[i] = 1;
            }
          }
      // leave beads behind
      if (h.since > h.next && h.n > 10) {
        h.since = 0;
        h.next = (.9f + 2.2f * r.f()) * (.5f + .5f * size);
        int id = min(h.n - 1, (int)(tail(h) * .9f));
        float bead = size * (r.f() < .25f ? .24f + .14f * r.f() : .10f + .13f * r.f());
        bead = max(bead, .06f);
        Drop d = make(h.hu[id], h.hv[id] + (r.f() - .5f) * size * .35f, bead);
        d.age = 0;
        d.stretch = 1.6f + 1.4f * r.f();
        d.dir = -a;
        h.volume -= CAP * bead * bead * bead + .0012f * h.volume;
        drops.push_back(d);
        if (r.f() < .5f) {
          Drop e = make(h.hu[id] + size * r.f(), h.hv[id] + (r.f() - .5f) * size * 1.2f, bead * .45f);
          e.age = 0;
          drops.push_back(e);
        }
      }
      h.volume *= 1 - dt * .10f;
    }

    // runners that touch become one
    for (size_t i = 0; i < runners.size(); i++)
      for (size_t j = i + 1; j < runners.size(); j++) {
        Runner &p = runners[i], &q = runners[j];
        if (p.volume <= 0 || q.volume <= 0) continue;
        float ri = cbrtf(p.volume / CAP), rj = cbrtf(q.volume / CAP);
        if (hypotf(p.u - q.u, p.v - q.v) < .85f * (ri + rj)) {
          Runner &big = ri > rj ? p : q, &small = ri > rj ? q : p;
          big.volume += small.volume;
          small.volume = 0;
        }
      }
    for (size_t i = 0; i < runners.size();) {
      Runner& h = runners[i];
      float size = h.volume > 0 ? cbrtf(h.volume / CAP) : 0;
      bool gone = h.volume <= 0 || h.u < -139 || fabsf(h.v) > 184;
      if (!gone && size < .50f) {  // too small to keep going: it is a drop again
        Drop d = make(h.u, h.v, size);
        d.stretch = 1.5f;
        d.dir = -heading;
        d.age = 0;
        drops.push_back(d);
        gone = true;
      }
      if (gone) {
        runners[i] = runners.back();
        runners.pop_back();
      } else {
        i++;
      }
    }

    // new drops merge with what they land on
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

    // compact the list; above the clouds the glass slowly dries
    float dry = clock > 15 ? 1 - dt * .030f : 1;
    dead.resize(drops.size(), 0);
    size_t n = 0;
    for (size_t i = 0; i < drops.size(); i++)
      if (!dead[i] && drops[i].u > -139) {
        drops[n] = drops[i];
        drops[n].age += dt;
        drops[n].r *= dry;
        if (drops[n].r > .05f) n++;
      }
    drops.resize(n);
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

  // ---------------------------------------------------------------------------------------------------------------
  // rendering: height and slope of the water are drawn into sub-sampled bands, then every covered sub-sample
  // refracts the view outside. env(direction) is that view.
  // ---------------------------------------------------------------------------------------------------------------
  struct Cap {
    float u, v, r, contact, c, s, stretch, inverse, across, a2, c2, s2, a3, c3, s3;
    float x0, x1, y0, y1;
  };
  struct Point {
    float u, v, w, x, y;
  };
  struct Trail {
    vector<Point> p;
    float contact;
  };
  struct Piece {
    int trail, i;
    float x0, x1, y0, y1;
  };
  static const int TILE = 48;
  struct Tiles {
    int nx = 0, ny = 0;
    vector<uint8_t> on;
    void mark(float x0, float x1, float y0, float y1) {
      int a = max(0, (int)floorf(x0 / TILE)), b = min(nx - 1, (int)floorf(x1 / TILE));
      int c = max(0, (int)floorf(y0 / TILE)), d = min(ny - 1, (int)floorf(y1 / TILE));
      for (int y = c; y <= d; y++)
        for (int x = a; x <= b; x++) on[y * nx + x] = 1;
    }
  };

  static V3 onPane(float u, float v) { return V3(u * .001f, PANE_Y, WINDOW_Z + v * .001f); }

  static void addCap(vector<Cap>& caps, const Camera& C, float u, float v, float r, float contact, float dir,
                     float stretch, float a2, float p2, float a3, float p3) {
    if (r < .02f) return;
    Cap q{u,        v,        r,  contact,  cosf(dir), sinf(dir), stretch, 1 / stretch, sqrtf(stretch), a2,
          cosf(p2), sinf(p2), a3, cosf(p3), sinf(p3),  1e9f,      -1e9f,   1e9f,        -1e9f};
    float R = r * stretch * (1 + fabsf(a2) + fabsf(a3));
    for (int k = 0; k < 4; k++) {
      float x, y;
      if (!C.project(onPane(u + (k & 1 ? R : -R), v + (k & 2 ? R : -R)), x, y)) return;
      q.x0 = min(q.x0, x);
      q.x1 = max(q.x1, x);
      q.y0 = min(q.y0, y);
      q.y1 = max(q.y1, y);
    }
    if (q.x1 >= 0 && q.y1 >= 0 && q.x0 <= C.W && q.y0 <= C.H) caps.push_back(q);
  }

  // the runners as they are tau seconds away from the frame's own time
  void layRunners(const Camera& C, float tau, vector<Cap>& caps, vector<Trail>& trails) const {
    for (Runner h : runners) {
      if (tau != 0 && h.n > 2) {
        float ex = h.u - h.hu[2], ey = h.v - h.hv[2], q = h.speed * tau / (hypotf(ex, ey) + 1e-6f);
        h.u += ex * q;
        h.v += ey * q;
        for (int i = 0; i < h.n; i++) {
          h.hu[i] += ex * q;
          h.hv[i] += ey * q;
        }
      }
      float size = cbrtf(h.volume / CAP), fast = sat(h.speed / 160.f);
      float dir = h.n > 5 ? atan2f(h.hv[5] - h.v, h.hu[5] - h.u) : 0;
      addCap(caps, C, h.u, h.v, size * (1 - .12f * fast), h.contact, dir, 1 + .25f * fast, 0, 0, 0, 0);
      int n = min(h.n, (int)tail(h));
      if (n <= 3) continue;
      Trail S;
      S.contact = h.contact * .80f;
      vector<float> uu(n), vv(n), ww(n);
      for (int i = 0; i < n; i++) {
        uu[i] = i ? h.hu[i] : h.u;
        vv[i] = i ? h.hv[i] : h.v;
        float k = (float)i / (n - 1), begin = min(1.f, (i + .3f) / 2.6f);
        float ripple = 1 + .15f * n2(h.hu[i] * .42f, h.seed, 31) + .09f * n2(h.hu[i] * 1.3f, h.seed, 32);
        ww[i] = size * (.84f - .42f * powf(k, .5f)) * sqrtf(max(0.f, 1 - k * k * k * k)) * ripple *
                sqrtf(1 - (1 - begin) * (1 - begin));
      }
      for (int pass = 0; pass < 7; pass++) {
        float pu = uu[0], pv = vv[0], pw = ww[0];
        for (int i = 1; i < n - 1; i++) {
          float a = uu[i], b = vv[i], c = ww[i];
          uu[i] = .25f * pu + .5f * a + .25f * uu[i + 1];
          vv[i] = .25f * pv + .5f * b + .25f * vv[i + 1];
          if (pass < 3) ww[i] = .25f * pw + .5f * c + .25f * ww[i + 1];
          pu = a;
          pv = b;
          pw = c;
        }
      }
      for (int i = 0; i < n; i++) {
        float x, y;
        if (!C.project(onPane(uu[i], vv[i]), x, y)) break;
        S.p.push_back({uu[i], vv[i], max(ww[i], .02f), x, y});
      }
      if (S.p.size() > 3) trails.push_back(S);
    }
  }

  // How a drop looks at this moment: it grows as it lands, and settles into its shape.
  static float landed(const Drop& d) { return min(1.f, .45f + .55f * d.age / .045f); }
  static float drawnOut(const Drop& d) { return 1 + (d.stretch - 1) * (.25f + .75f * expf(-d.age / .09f)); }

  // The water in view as numbers, for viewport.py: ten per drop, then every running drop's path with its half width.
  void save(const string& path, const Camera& C) const {
    vector<float> v;
    int count[2] = {0, 0};
    auto add = [&](float u, float v_, float r, float contact, float dir, float stretch, float a2, float p2, float a3,
                   float p3) {
      float x, y;
      if (r < .02f || !C.project(onPane(u, v_), x, y) || x < -60 || y < -60 || x > C.W + 60 || y > C.H + 60) return;
      v.insert(v.end(), {u, v_, r, contact, dir, stretch, a2, p2, a3, p3});
      count[0]++;
    };
    for (auto& d : drops) add(d.u, d.v, d.r * landed(d), d.contact, d.dir, drawnOut(d), d.a2, d.p2, d.a3, d.p3);
    vector<Cap> heads;
    vector<Trail> trails;
    layRunners(C, 0, heads, trails);
    for (auto& q : heads) add(q.u, q.v, q.r, q.contact, atan2f(q.s, q.c), q.stretch, 0, 0, 0, 0);
    count[1] = trails.size();
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) die(path);
    fwrite(count, 4, 2, f);
    fwrite(v.data(), 4, v.size(), f);
    for (auto& t : trails) {
      int n = t.p.size();
      fwrite(&n, 4, 1, f);
      fwrite(&t.contact, 4, 1, f);
      for (auto& p : t.p) fwrite(&p, 4, 3, f);
    }
    fclose(f);
  }

  static vector<Piece> pieces(const Camera& C, const vector<Trail>& trails) {
    vector<Piece> out;
    float scale = C.fl / (1000 * (PANE_Y - C.p.y)) * 1.6f;
    for (size_t s = 0; s < trails.size(); s++)
      for (size_t i = 0; i + 1 < trails[s].p.size(); i++) {
        const Point &a = trails[s].p[i], &b = trails[s].p[i + 1];
        float w = max(a.w, b.w) * scale + 2;
        Piece q{(int)s, (int)i, min(a.x, b.x) - w, max(a.x, b.x) + w, min(a.y, b.y) - w, max(a.y, b.y) + w};
        if (q.x1 >= 0 && q.y1 >= 0 && q.x0 <= C.W && q.y0 <= C.H) out.push_back(q);
      }
    return out;
  }

  // Premultiplied RGBA of all the water. With several samples, moving water is smeared over the exposure; tiles that
  // hold only still drops are drawn once.
  template <class ENV>
  void render(const Camera& C, const ENV& env, int SS, vector<float>& out, V3 inside, int samples) const {
    const float exposure = 1 / 110.f;
    out.assign((size_t)C.W * C.H * 4, 0.f);
    vector<Cap> still;
    still.reserve(drops.size());
    for (auto& d : drops) {
      addCap(still, C, d.u, d.v, d.r * landed(d), d.contact, d.dir, drawnOut(d), d.a2, d.p2, d.a3, d.p3);
    }
    Tiles moving;
    moving.nx = (C.W + TILE - 1) / TILE;
    moving.ny = (C.H + TILE - 1) / TILE;
    moving.on.assign(moving.nx * moving.ny, 0);
    if (samples > 1)
      for (float tau : {-.5f, 0.f, .5f}) {
        vector<Cap> caps;
        vector<Trail> trails;
        layRunners(C, tau * exposure, caps, trails);
        for (auto& q : caps) moving.mark(q.x0 - 8, q.x1 + 8, q.y0 - 8, q.y1 + 8);
        for (auto& q : pieces(C, trails)) moving.mark(q.x0 - 8, q.x1 + 8, q.y0 - 8, q.y1 + 8);
      }
    for (int k = 0; k < samples; k++) {
      float tau = samples > 1 ? (-.5f + (float)k / (samples - 1)) * exposure : 0;
      drawWater(C, env, SS, out, inside, still, tau, moving, k == 0, 1.f / samples);
    }
  }

  template <class ENV>
  void drawWater(const Camera& C, const ENV& env, int SS, vector<float>& out, V3 inside, const vector<Cap>& still,
                 float tau, const Tiles& moving, bool everything, float weight) const {
    const int W = C.W, H = C.H, bands = moving.ny;
    vector<Cap> caps;
    vector<Trail> trails;
    layRunners(C, tau, caps, trails);
    vector<vector<const Cap*>> capsIn(bands);
    auto file = [&](const vector<Cap>& list) {
      for (auto& q : list) {
        int a = max(0, (int)floorf(q.y0 - 1) / TILE), b = min(bands - 1, (int)(q.y1 + 1) / TILE);
        int c = max(0, (int)floorf(q.x0 - 1) / TILE), d = min(moving.nx - 1, (int)(q.x1 + 1) / TILE);
        for (int k = a; k <= b; k++) {
          bool needed = everything;
          for (int x = c; x <= d && !needed; x++) needed = moving.on[k * moving.nx + x];
          if (needed) capsIn[k].push_back(&q);
        }
      }
    };
    file(still);
    file(caps);
    vector<Piece> all = pieces(C, trails);
    vector<vector<const Piece*>> piecesIn(bands);
    for (auto& q : all)
      for (int k = max(0, (int)q.y0 / TILE); k <= min(bands - 1, (int)q.y1 / TILE); k++) piecesIn[k].push_back(&q);

    const float fl = C.fl, inv = 1.f / SS, toPane = PANE_Y - C.p.y;
    const int w2 = W * SS;
#pragma omp parallel
    {
      // sums over overlapping shapes: height^4, and slope weighted by height^3, which blends them smoothly
      vector<float> S0((size_t)w2 * TILE * SS), S1(S0.size()), S2(S0.size());
#pragma omp for schedule(dynamic, 1)
      for (int b = 0; b < bands; b++) {
        const int y0 = b * TILE, y1 = min(H, y0 + TILE), rows = (y1 - y0) * SS;
        if (capsIn[b].empty() && piecesIn[b].empty()) continue;
        memset(S0.data(), 0, sizeof(float) * w2 * rows);
        memset(S1.data(), 0, sizeof(float) * w2 * rows);
        memset(S2.data(), 0, sizeof(float) * w2 * rows);

        for (const Cap* cap : capsIn[b]) {
          const Cap& q = *cap;
          int sy0 = max(0, (int)floorf((q.y0 - y0) * SS) - 1), sy1 = min(rows - 1, (int)ceilf((q.y1 - y0) * SS) + 1);
          int sx0 = max(0, (int)floorf(q.x0 * SS) - 1), sx1 = min(w2 - 1, (int)ceilf(q.x1 * SS) + 1);
          float Rs = q.r / sinf(q.contact), Rc = Rs * cosf(q.contact), Rs2 = Rs * Rs;
          float rmax = q.r * (1 + fabsf(q.a2) + fabsf(q.a3));
          for (int sy = sy0; sy <= sy1; sy++) {
            float py = y0 + (sy + .5f) * inv;
            V3 rb = C.f + C.u * ((H * .5f - py) / fl);
            float *a0 = &S0[(size_t)sy * w2], *a1 = &S1[(size_t)sy * w2], *a2 = &S2[(size_t)sy * w2];
            for (int sx = sx0; sx <= sx1; sx++) {
              float A = ((sx + .5f) * inv - W * .5f) / fl;
              float dx = rb.x + C.r.x * A, dy = rb.y + C.r.y * A, dz = rb.z + C.r.z * A;
              float s = toPane / dy;
              float u = (C.p.x + dx * s) * 1000 - q.u, v = (C.p.z - WINDOW_Z + dz * s) * 1000 - q.v;
              float x = (u * q.c + v * q.s) * q.inverse, y = (-u * q.s + v * q.c) * q.across;
              float d2 = x * x + y * y;
              if (d2 >= rmax * rmax) continue;
              float d = sqrtf(d2) + 1e-9f, c = x / d, sn = y / d;
              float c2 = c * c - sn * sn, s2 = 2 * c * sn, c3 = c2 * c - s2 * sn, s3 = s2 * c + c2 * sn;
              float k = 1 + q.a2 * (c2 * q.c2 - s2 * q.s2) + q.a3 * (c3 * q.c3 - s3 * q.s3);
              float e = d / k;
              if (e >= q.r) continue;
              float z = sqrtf(Rs2 - e * e), h = z - Rc, g = -e / (z * k);
              float gx = g * c * q.inverse, gy = g * sn * q.across;
              float w = h * h * h;
              a0[sx] += w * h;
              a1[sx] += w * (gx * q.c - gy * q.s);
              a2[sx] += w * (gx * q.s + gy * q.c);
            }
          }
        }

        for (const Piece* piece : piecesIn[b]) {
          const Trail& S = trails[piece->trail];
          const Point* p = S.p.data();
          const int n = S.p.size(), i = piece->i;
          float st = sinf(S.contact), ct = cosf(S.contact);
          int sy0 = max(0, (int)floorf((piece->y0 - y0) * SS)),
              sy1 = min(rows - 1, (int)ceilf((piece->y1 - y0) * SS));
          int sx0 = max(0, (int)floorf(piece->x0 * SS)), sx1 = min(w2 - 1, (int)ceilf(piece->x1 * SS));
          float ax = p[i + 1].u - p[i].u, ay = p[i + 1].v - p[i].v, al2 = ax * ax + ay * ay + 1e-9f;
          bool before = i > 0, after = i + 2 < n;
          float px = 0, py_ = 0, pl2 = 1, nx = 0, ny = 0, nl2 = 1;
          if (before) {
            px = p[i].u - p[i - 1].u;
            py_ = p[i].v - p[i - 1].v;
            pl2 = px * px + py_ * py_ + 1e-9f;
          }
          if (after) {
            nx = p[i + 2].u - p[i + 1].u;
            ny = p[i + 2].v - p[i + 1].v;
            nl2 = nx * nx + ny * ny + 1e-9f;
          }
          for (int sy = sy0; sy <= sy1; sy++) {
            float py = y0 + (sy + .5f) * inv;
            V3 rb = C.f + C.u * ((H * .5f - py) / fl);
            float *a0 = &S0[(size_t)sy * w2], *a1 = &S1[(size_t)sy * w2], *a2 = &S2[(size_t)sy * w2];
            for (int sx = sx0; sx <= sx1; sx++) {
              float A = ((sx + .5f) * inv - W * .5f) / fl;
              float dx = rb.x + C.r.x * A, dy = rb.y + C.r.y * A, dz = rb.z + C.r.z * A;
              float s = toPane / dy;
              float u = (C.p.x + dx * s) * 1000, v = (C.p.z - WINDOW_Z + dz * s) * 1000;
              float k = ((u - p[i].u) * ax + (v - p[i].v) * ay) / al2;
              if (k < 0) continue;
              if (k > 1) {
                if (!after) continue;
                if ((u - p[i + 1].u) * nx + (v - p[i + 1].v) * ny > 0) continue;
                k = 1;
              }
              float ex = u - (p[i].u + ax * k), ey = v - (p[i].v + ay * k), d2 = ex * ex + ey * ey;
              float w = p[i].w + (p[i + 1].w - p[i].w) * k;
              if (d2 >= w * w) continue;
              // on a bend, only the nearest piece may draw a point
              if (before && k < 1) {
                float m = ((u - p[i - 1].u) * px + (v - p[i - 1].v) * py_) / pl2;
                if (m < 1) {
                  m = max(m, 0.f);
                  float qx = u - (p[i - 1].u + px * m), qy = v - (p[i - 1].v + py_ * m);
                  if (qx * qx + qy * qy < d2) continue;
                }
              }
              if (after && k < 1) {
                float m = ((u - p[i + 1].u) * nx + (v - p[i + 1].v) * ny) / nl2;
                if (m > 0) {
                  m = min(m, 1.f);
                  float qx = u - (p[i + 1].u + nx * m), qy = v - (p[i + 1].v + ny * m);
                  if (qx * qx + qy * qy <= d2) continue;
                }
              }
              float Rs = w / st, z = sqrtf(Rs * Rs - d2), h = z - Rs * ct, q3 = h * h * h;
              a0[sx] += q3 * h;
              a1[sx] += q3 * -ex / z;
              a2[sx] += q3 * -ey / z;
            }
          }
        }

        // shade
        const float pixel = 1000 * toPane / fl * inv;  // mm
        for (int tx = 0; tx < moving.nx; tx++) {
          bool mv = moving.on[b * moving.nx + tx];
          if (!everything && !mv) continue;
          const float share = (mv ? weight : 1.f) / (SS * SS);
          for (int y = y0; y < y1; y++)
            for (int x = tx * TILE; x < min(W, (tx + 1) * TILE); x++) {
              V3 sum(0, 0, 0);
              float alpha = 0;
              for (int j = 0; j < SS; j++) {
                size_t o = (size_t)((y - y0) * SS + j) * w2 + x * SS;
                for (int i = 0; i < SS; i++) {
                  float s0 = S0[o + i];
                  if (s0 <= 1e-12f) continue;
                  float h2 = sqrtf(s0), h = sqrtf(h2), i3 = 1 / (h2 * h);
                  float gu = S1[o + i] * i3, gv = S2[o + i] * i3, slope = sqrtf(gu * gu + gv * gv);
                  float cover = clampf(h / (slope * pixel + 1e-6f) + .15f, 0.f, 1.f);
                  // from the air into the glass and on into the water, then out through the curved surface
                  V3 d = C.ray(x + (i + .5f) * inv, y + (j + .5f) * inv);
                  V3 dw(d.x * .75019f, 0, d.z * .75019f);
                  dw.y = sqrtf(max(0.f, 1 - dw.x * dw.x - dw.z * dw.z));
                  float il = 1 / sqrtf(1 + slope * slope);
                  V3 N(-gu * il, il, -gv * il), col;
                  float ci = dot(dw, N), k = 1 - 1.77689f * (1 - ci * ci);
                  if (k <= 0) {  // total internal reflection
                    V3 q = dw - N * (2 * ci);
                    q.y = fabsf(q.y) * .35f + .05f;
                    col = env(norm(q)) * .30f + inside * .7f;
                  } else {
                    float co = sqrtf(k), m = 1 - co, fresnel = .02f + .98f * m * m * m * m * m;
                    V3 q = dw * 1.333f + N * (co - 1.333f * ci);
                    if (q.y < .02f) q.y = .02f;
                    col = env(norm(q)) * ((1 - fresnel) * .985f) + inside * fresnel;
                  }
                  sum += col * cover;
                  alpha += cover;
                }
              }
              if (alpha > 0) {
                float* o = &out[((size_t)y * W + x) * 4];
                o[0] += sum.x * share;
                o[1] += sum.y * share;
                o[2] += sum.z * share;
                o[3] += alpha * share;
              }
            }
        }
      }
    }
  }
};
