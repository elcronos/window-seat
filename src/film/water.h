#pragma once
// Draws the water of rain.h. Height and slope of the water are drawn into sub-sampled tiles, then every covered
// sub-sample refracts the view outside. env(direction, kind of water) is that view.
#include "rain.h"

struct Water {
  enum Kind : uint8_t { DROP, TRACK, FAST };
  struct Cap {  // a drop
    Kind kind;
    float u, v, r, contact, c, s, stretch, inverse, across, a2, c2, s2, a3, c3, s3;
    float x0, x1, y0, y1;
  };
  struct Point {
    float u, v, w, steep, x, y;
    float tu, tv;  // direction of the track here
  };
  struct Trail {  // an unbroken stretch of a track, as it is at one moment
    vector<Point> p;
    int fresh = 0;  // points that are still being shaped by the drop in front
  };
  struct Piece {
    const Trail* trail;
    int i;
    float x0, x1, y0, y1;
  };
  struct Shapes {
    vector<Cap> caps;
    vector<Trail> trails;
    vector<Piece> pieces;
  };

  const Rain& rain;
  const Camera& C;
  Water(const Rain& rain, const Camera& camera) : rain(rain), C(camera) {}

  static V3 onPane(float u, float v) { return V3(u * .001f, PANE_Y, WINDOW_Z + v * .001f); }

  void addCap(vector<Cap>& caps, Kind kind, float u, float v, float r, float contact, float dir, float stretch,
              float a2, float p2, float a3, float p3) const {
    if (r < .02f) return;
    Cap q{kind, u,        v,        r,  contact,  cosf(dir), sinf(dir), stretch, 1 / stretch, sqrtf(stretch),
          a2,   cosf(p2), sinf(p2), a3, cosf(p3), sinf(p3),  1e9f,      -1e9f,   1e9f,        -1e9f};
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

  // How a drop looks at this moment: it grows as it lands, settles into its shape, and shivers in the wind.
  void addDrop(vector<Cap>& caps, const Drop& d) const {
    const float grown = min(1.f, .45f + .55f * d.age / .045f);
    const float settled = 1 + (d.stretch - 1) * (.25f + .75f * expf(-d.age / .09f));
    float x = 0, y = 0;
    if (d.r > .2f && rain.blown > .05f) {
      x = n2((float)rain.t * 41, d.p2 * 50, 61);
      y = n2((float)rain.t * 41, d.p3 * 50, 62);
    }
    const float shake = .09f * d.r * rain.blown;
    addCap(caps, DROP, d.u + shake * x, d.v + .6f * shake * y, d.r * grown, d.contact, d.dir,
           settled * (1 + .10f * rain.blown * x), d.a2, d.p2, d.a3, d.p3);
  }

  // A track at the given time, newest water first. Where it has drained away it comes apart into several trails.
  void addTrack(vector<Trail>& out, const Track& k, double when, const Runner* runner, float hu, float hv,
                float size) const {
    int last = (int)k.p.size() - 1;
    while (last >= 0 && k.p[last].laid > when) last--;
    if (last < 1) return;
    const int n = last + 1 + (runner != nullptr);
    vector<float> u(n), v(n), w(n), g(n);
    int at = 0, fresh = 0;
    if (runner) {
      u[0] = hu;
      v[0] = hv;
      w[0] = .80f * size;
      g[0] = .8f * tanf(runner->contact * .5f);
      at = 1;
    }
    float away = 0;
    for (int i = last; i >= 0; i--, at++) {
      const Track::Node& q = k.p[i];
      const float x = clampf((float)(when - q.laid) / q.lasts, 0.f, 1.f);
      u[at] = q.u;
      v[at] = q.v;
      w[at] = q.width * (1 + .3f * x) * sqrtf(max(0.f, 1 - x * x * x));  // it gets flatter first, then narrower
      g[at] = q.steep * (1 - .5f * x);
      if (!runner) continue;
      away += hypotf(u[at] - u[at - 1], v[at] - v[at - 1]);
      const float d = away / (runner->taper * size);
      if (d >= 1) continue;
      w[at] = Rain::narrowing(d, size, w[at]);
      g[at] = mixf(g[0], g[at], d);
      fresh = at + 1;
    }
    for (int pass = 0; pass < 4; pass++) {  // water has no corners
      float pu = u[0], pv = v[0];
      for (int i = 1; i < n - 1; i++) {
        const float a = u[i], b = v[i];
        u[i] = .25f * pu + .5f * a + .25f * u[i + 1];
        v[i] = .25f * pv + .5f * b + .25f * v[i + 1];
        pu = a;
        pv = b;
      }
    }
    for (int a = 0, b; a < n; a = b + 1) {
      while (a < n && w[a] < .02f) a++;
      for (b = a; b < n && w[b] >= .02f; b++) {
      }
      if (b - a < 2) continue;
      Trail s;
      if (!runner || a > 0) roundOff(s, u[a], v[a], w[a], g[a], u[a + 1], v[a + 1], false);
      for (int i = a; i < b; i++) add(s, u[i], v[i], w[i], g[i]);
      if (a < fresh) s.fresh = min(b, fresh) - a + 1;
      roundOff(s, u[b - 1], v[b - 1], w[b - 1], g[b - 1], u[b - 2], v[b - 2], true);
      direct(s);
      out.push_back(s);
    }
  }
  // Light glances off the sides of a track, so its direction has to change smoothly from one point to the next.
  static void direct(Trail& s) {
    const int n = s.p.size();
    vector<float> a(n), b(n);
    for (int i = 0; i < n; i++) {
      const Point &p = s.p[max(0, i - 1)], &q = s.p[min(n - 1, i + 1)];
      const float du = q.u - p.u, dv = q.v - p.v, l = hypotf(du, dv) + 1e-9f;
      a[i] = du / l;
      b[i] = dv / l;
    }
    for (int pass = 0; pass < 6; pass++) {
      float pa = a[0], pb = b[0];
      for (int i = 1; i < n - 1; i++) {
        const float qa = a[i], qb = b[i];
        a[i] = .25f * pa + .5f * qa + .25f * a[i + 1];
        b[i] = .25f * pb + .5f * qb + .25f * b[i + 1];
        pa = qa;
        pb = qb;
      }
    }
    for (int i = 0; i < n; i++) {
      s.p[i].tu = a[i];
      s.p[i].tv = b[i];
    }
  }
  void add(Trail& s, float u, float v, float w, float steep) const {
    float x, y;
    if (C.project(onPane(u, v), x, y)) s.p.push_back({u, v, w, steep, x, y, 0, 0});
  }
  // a broken end pulls itself into a semicircle; (bu, bv) is the next point inwards
  void roundOff(Trail& s, float u, float v, float w, float steep, float bu, float bv, bool outwards) const {
    float du = u - bu, dv = v - bv, l = hypotf(du, dv) + 1e-6f;
    for (int k = 0; k < 4; k++) {
      const float d = outwards ? .30f + .22f * k : .96f - .22f * k;
      add(s, u + du / l * w * d, v + dv / l * w * d, w * sqrtf(1 - d * d), steep);
    }
  }

  // the runners and their tracks at a time within the exposure
  void addRunners(Shapes& to, double when) const {
    for (const Runner& h : rain.runners) {
      if (h.past.empty()) continue;
      size_t i = h.past.size() - 1;
      while (i > 0 && h.past[i - 1].t > when) i--;
      const Runner::Moment &b = h.past[i], &a = h.past[i ? i - 1 : 0];
      const float k = b.t > a.t ? sat((float)((when - a.t) / (b.t - a.t))) : 1;
      const float u = mixf(a.u, b.u, k), v = mixf(a.v, b.v, k), size = mixf(a.size, b.size, k);
      const float fast = sat(b.speed / 700.f), wobble = (float)when * (4 + 14 * fast);
      // it leans back into its track
      float du = 1, dv = 0;
      for (size_t j = h.track->p.size(); j-- > 0;) {
        du = h.track->p[j].u - u;
        dv = h.track->p[j].v - v;
        if (h.track->p[j].laid <= when && du * du + dv * dv > size * size) break;
      }
      const float stretch = 1.04f + .12f * n2(wobble, h.seed, 41) + (.25f + .55f * fract(h.seed)) * fast;
      addCap(to.caps, b.speed > 25 ? FAST : DROP, u, v, size * (1 - .10f * fast), h.contact, atan2f(dv, du), stretch,
             .13f * n2(wobble, h.seed, 42), h.seed, .10f * n2(wobble, h.seed, 43), h.seed * 1.7f);
      addTrack(to.trails, *h.track, when, &h, u, v, size);
    }
  }
  static float fract(float x) { return x - floorf(x); }

  void addStill(Shapes& to) const {  // drops, and tracks whose runner is gone
    to.caps.reserve(rain.drops.size());
    for (const Drop& d : rain.drops) addDrop(to.caps, d);
    for (const auto& k : rain.tracks)
      if (k.use_count() == 1) addTrack(to.trails, *k, rain.t, nullptr, 0, 0, 0);
  }

  void cutUp(Shapes& s) const {
    const float scale = C.fl / (1000 * (PANE_Y - C.p.y)) * 1.35f;
    for (const Trail& t : s.trails)
      for (int i = 0; i + 1 < (int)t.p.size(); i++) {
        const Point &a = t.p[i], &b = t.p[i + 1];
        const float w = max(a.w, b.w) * scale + 1.5f;
        Piece q{&t, i, min(a.x, b.x) - w, max(a.x, b.x) + w, min(a.y, b.y) - w, max(a.y, b.y) + w};
        if (q.x1 >= 0 && q.y1 >= 0 && q.x0 <= C.W && q.y0 <= C.H) s.pieces.push_back(q);
      }
  }

  // The water in view as numbers, for viewport.py: ten per drop, then every trail as points of four.
  void save(const string& path) const {
    Shapes s;
    addStill(s);
    addRunners(s, rain.t);
    vector<float> v;
    int count[2] = {0, (int)s.trails.size()};
    for (const Cap& q : s.caps) {
      if (q.x1 < -60 || q.y1 < -60 || q.x0 > C.W + 60 || q.y0 > C.H + 60) continue;
      v.insert(v.end(), {q.u, q.v, q.r, q.contact, atan2f(q.s, q.c), q.stretch, q.a2, atan2f(q.s2, q.c2), q.a3,
                         atan2f(q.s3, q.c3)});
      count[0]++;
    }
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) die(path);
    fwrite(count, 4, 2, f);
    fwrite(v.data(), 4, v.size(), f);
    for (const Trail& t : s.trails) {
      int n = t.p.size();
      fwrite(&n, 4, 1, f);
      for (const Point& p : t.p) fwrite(&p, 4, 4, f);
    }
    fclose(f);
  }

  // ---------------------------------------------------------------------------------------------------------------
  // drawing
  // ---------------------------------------------------------------------------------------------------------------
  static const int TILE = 48;
  struct Bins {  // which shapes touch which tile
    int nx = 0, ny = 0;
    vector<vector<const Cap*>> caps;
    vector<vector<const Piece*>> pieces;
    vector<uint8_t> on;
    void init(int W, int H) {
      nx = (W + TILE - 1) / TILE;
      ny = (H + TILE - 1) / TILE;
      caps.resize(nx * ny);
      pieces.resize(nx * ny);
      on.assign(nx * ny, 0);
    }
    template <class F>
    void each(float x0, float x1, float y0, float y1, F f) {
      int a = max(0, (int)floorf(x0 / TILE)), b = min(nx - 1, (int)floorf(x1 / TILE));
      int c = max(0, (int)floorf(y0 / TILE)), d = min(ny - 1, (int)floorf(y1 / TILE));
      for (int y = c; y <= d; y++)
        for (int x = a; x <= b; x++) f(y * nx + x);
    }
    void clear() {
      for (auto& v : caps) v.clear();
      for (auto& v : pieces) v.clear();
    }
    bool empty(int tile) const { return caps[tile].empty() && pieces[tile].empty(); }
    void add(const Shapes& s) {
      for (auto& q : s.caps) each(q.x0 - 1, q.x1 + 1, q.y0 - 1, q.y1 + 1, [&](int k) { caps[k].push_back(&q); });
      for (auto& q : s.pieces) each(q.x0, q.x1, q.y0, q.y1, [&](int k) { pieces[k].push_back(&q); });
    }
  };

  // How many moments of the exposure it takes to turn the fastest drop into a streak without gaps. When the pane is
  // far out of focus and the sun is out, every glint in a drop becomes a bright disc, and those have to sit much
  // closer.
  int moments(bool sharp, bool sunny) const {
    const float pixel = 1000 * (PANE_Y - C.p.y) / C.fl * C.W / 3840;  // mm, in a picture 3840 wide
    int n = 2;
    for (const Runner& h : rain.runners)
      if (!h.past.empty())
        n = max(n, (int)ceilf(h.speed * Rain::SHUTTER / (sharp || !sunny ? 1.1f * h.past.back().size : 6 * pixel)));
    return min(n, sharp ? 24 : sunny ? 96 : 8);
  }

  // Premultiplied RGBA of all the water. Tiles without movement are drawn once, with SS x SS samples in every pixel.
  // Where something moves, each of the samples of a pixel is taken at its own moment of the exposure.
  template <class ENV>
  void draw(const ENV& env, int SS, vector<float>& out, V3 inside, int moments) const {
    out.assign((size_t)C.W * C.H * 4, 0.f);
    Shapes still;
    addStill(still);
    cutUp(still);
    Bins fixed, running;  // shapes that stay where they are, and those that do not
    fixed.init(C.W, C.H);
    running.init(C.W, C.H);
    fixed.add(still);
    vector<uint8_t> moving(fixed.nx * fixed.ny, 0);
    vector<Shapes> at(moments);
    for (int k = 0; k < moments; k++) {
      addRunners(at[k], rain.t - Rain::SHUTTER * (moments > 1 ? (k + .5f) / moments : 0));
      cutUp(at[k]);
      if (moments == 1) continue;
      auto mark = [&](int tile) { moving[tile] = 1; };
      for (auto& q : at[k].caps) fixed.each(q.x0 - 3, q.x1 + 3, q.y0 - 3, q.y1 + 3, mark);
      for (auto& q : at[k].pieces)
        if (q.i < q.trail->fresh) fixed.each(q.x0 - 3, q.x1 + 3, q.y0 - 3, q.y1 + 3, mark);
    }
    running.add(at[0]);
    drawTiles(env, fixed, running, moving, 0, SS, .5f, .5f, 1.f / (SS * SS), out, inside);
    if (moments == 1) return;
    for (int k = 0; k < moments; k++) {
      running.clear();
      running.add(at[k]);
      // positions that cover the pixel evenly
      const float jx = fract((k + .5f) * .7548777f), jy = fract((k + .5f) * .5698403f);
      drawTiles(env, fixed, running, moving, 1, 1, jx, jy, 1.f / moments, out, inside);
    }
  }

  template <class ENV>
  void drawTiles(const ENV& env, const Bins& fixed, const Bins& running, const vector<uint8_t>& moving, int wanted,
                 int SS, float jx, float jy, float share, vector<float>& out, V3 inside) const {
    const float fl = C.fl, inv = 1.f / SS, toPane = PANE_Y - C.p.y;
#pragma omp parallel
    {
      // sums over overlapping shapes: height^4, and slope weighted by height^3, which blends them smoothly
      const int side = TILE * SS;
      vector<float> S0(side * side), S1(S0.size()), S2(S0.size()), highest(S0.size());
      vector<Kind> kind(S0.size());
      vector<V3> column(side);
#pragma omp for schedule(dynamic, 4)
      for (int tile = 0; tile < fixed.nx * fixed.ny; tile++) {
        if (moving[tile] != wanted || (fixed.empty(tile) && running.empty(tile))) continue;
        const int X0 = (tile % fixed.nx) * TILE, Y0 = (tile / fixed.nx) * TILE;
        const int wide = (min(C.W, X0 + TILE) - X0) * SS, high = (min(C.H, Y0 + TILE) - Y0) * SS;
        std::fill(S0.begin(), S0.end(), 0.f);
        std::fill(S1.begin(), S1.end(), 0.f);
        std::fill(S2.begin(), S2.end(), 0.f);
        std::fill(highest.begin(), highest.end(), 0.f);
        for (int x = 0; x < wide; x++) column[x] = C.r * ((X0 + (x + jx) * inv - C.W * .5f) / fl);
        // the part of the tile that a box covers
        auto clip = [&](float x0, float x1, float y0, float y1, int* b) {
          b[0] = max(0, (int)floorf((x0 - X0) * SS) - 1);
          b[1] = min(wide - 1, (int)ceilf((x1 - X0) * SS) + 1);
          b[2] = max(0, (int)floorf((y0 - Y0) * SS) - 1);
          b[3] = min(high - 1, (int)ceilf((y1 - Y0) * SS) + 1);
        };
        auto drawCap = [&](const Cap& q) {
          int b[4];
          clip(q.x0, q.x1, q.y0, q.y1, b);
          const float Rs = q.r / sinf(q.contact), Rc = Rs * cosf(q.contact), Rs2 = Rs * Rs;
          const float rmax = q.r * (1 + fabsf(q.a2) + fabsf(q.a3));
          for (int sy = b[2]; sy <= b[3]; sy++) {
            const V3 row = C.f + C.u * ((C.H * .5f - Y0 - (sy + jy) * inv) / fl);
            const size_t o = (size_t)sy * side;
            for (int sx = b[0]; sx <= b[1]; sx++) {
              const V3 e_ = row + column[sx];
              const float s = toPane / e_.y;
              const float u = (C.p.x + e_.x * s) * 1000 - q.u, v = (C.p.z - WINDOW_Z + e_.z * s) * 1000 - q.v;
              const float x = (u * q.c + v * q.s) * q.inverse, y = (-u * q.s + v * q.c) * q.across;
              const float d2 = x * x + y * y;
              if (d2 >= rmax * rmax) continue;
              const float d = sqrtf(d2) + 1e-9f, c = x / d, sn = y / d;
              const float c2 = c * c - sn * sn, s2 = 2 * c * sn, c3 = c2 * c - s2 * sn, s3 = s2 * c + c2 * sn;
              const float k = 1 + q.a2 * (c2 * q.c2 - s2 * q.s2) + q.a3 * (c3 * q.c3 - s3 * q.s3);
              const float e = d / k;
              if (e >= q.r) continue;
              const float z = sqrtf(Rs2 - e * e), h = z - Rc, g = -e / (z * k);
              const float gx = g * c * q.inverse, gy = g * sn * q.across, w = h * h * h;
              if (h > highest[o + sx]) {
                highest[o + sx] = h;
                kind[o + sx] = q.kind;
              }
              S0[o + sx] += w * h;
              S1[o + sx] += w * (gx * q.c - gy * q.s);
              S2[o + sx] += w * (gx * q.s + gy * q.c);
            }
          }
        };
        for (const Bins* some : {&fixed, &running}) {
          for (const Cap* q : some->caps[tile]) drawCap(*q);
          for (const Piece* q : some->pieces[tile])
            drawPiece(*q, clip, column, toPane, Y0, jy, inv, side, S0, S1, S2, highest, kind);
        }

        // shade
        const float pixel = 1000 * toPane / fl * inv;  // mm
        for (int y = 0; y < high; y++)
          for (int x = 0; x < wide; x++) {
            const size_t o = (size_t)y * side + x;
            const float s0 = S0[o];
            if (s0 <= 1e-14f) continue;
            const float h2 = sqrtf(s0), h = sqrtf(h2), i3 = 1 / (h2 * h);
            const float gu = S1[o] * i3, gv = S2[o] * i3, slope = sqrtf(gu * gu + gv * gv);
            const float cover = clampf(h / (slope * pixel + 1e-6f) + .15f, 0.f, 1.f) * share;
            // from the air into the glass and on into the water, then out through the curved surface
            const float px = X0 + (x + jx) * inv, py = Y0 + (y + jy) * inv;
            V3 d = C.ray(px, py);
            V3 dw(d.x * .75019f, 0, d.z * .75019f);
            dw.y = sqrtf(max(0.f, 1 - dw.x * dw.x - dw.z * dw.z));
            const float il = 1 / sqrtf(1 + slope * slope);
            V3 N(-gu * il, il, -gv * il), col;
            const float ci = dot(dw, N), k = 1 - 1.77689f * (1 - ci * ci);
            if (k <= 0) {  // total internal reflection
              V3 q = dw - N * (2 * ci);
              q.y = fabsf(q.y) * .35f + .05f;
              col = env(norm(q), kind[o]) * .30f + inside * .7f;
            } else {
              const float co = sqrtf(k), m = 1 - co, fresnel = .02f + .98f * m * m * m * m * m;
              V3 q = dw * 1.333f + N * (co - 1.333f * ci);
              if (q.y < .02f) q.y = .02f;
              col = env(norm(q), kind[o]) * ((1 - fresnel) * .985f) + inside * fresnel;
            }
            float* p = &out[((size_t)(int)py * C.W + (int)px) * 4];
            p[0] += col.x * cover;
            p[1] += col.y * cover;
            p[2] += col.z * cover;
            p[3] += cover;
          }
      }
    }
  }

  // One piece of a track: its cross-section is an arc of a circle.
  template <class CLIP>
  void drawPiece(const Piece& piece, const CLIP& clip, const vector<V3>& column, float toPane, int Y0, float jy,
                 float inv, int side, vector<float>& S0, vector<float>& S1, vector<float>& S2, vector<float>& highest,
                 vector<Kind>& kind) const {
    int b[4];
    clip(piece.x0, piece.x1, piece.y0, piece.y1, b);
    const Point* p = &piece.trail->p[piece.i];
    const float ax = p[1].u - p[0].u, ay = p[1].v - p[0].v, al2 = ax * ax + ay * ay + 1e-9f;
    const bool before = piece.i > 0, after = piece.i + 2 < (int)piece.trail->p.size();
    float px = 0, py = 0, pl2 = 1, nx = 0, ny = 0, nl2 = 1;
    if (before) {
      px = p[0].u - p[-1].u;
      py = p[0].v - p[-1].v;
      pl2 = px * px + py * py + 1e-9f;
    }
    if (after) {
      nx = p[2].u - p[1].u;
      ny = p[2].v - p[1].v;
      nl2 = nx * nx + ny * ny + 1e-9f;
    }
    for (int sy = b[2]; sy <= b[3]; sy++) {
      const V3 row = C.f + C.u * ((C.H * .5f - Y0 - (sy + jy) * inv) / C.fl);
      const size_t o = (size_t)sy * side;
      for (int sx = b[0]; sx <= b[1]; sx++) {
        const V3 e = row + column[sx];
        const float s = toPane / e.y, u = (C.p.x + e.x * s) * 1000, v = (C.p.z - WINDOW_Z + e.z * s) * 1000;
        float k = ((u - p[0].u) * ax + (v - p[0].v) * ay) / al2;
        if (k < 0) continue;
        if (k > 1) {
          if (!after || (u - p[1].u) * nx + (v - p[1].v) * ny > 0) continue;
          k = 1;
        }
        const float ex = u - (p[0].u + ax * k), ey = v - (p[0].v + ay * k), d2 = ex * ex + ey * ey;
        const float w = p[0].w + (p[1].w - p[0].w) * k;
        if (d2 >= w * w) continue;
        if (k < 1) {  // on a bend, only the nearest piece may draw a point
          if (before) {
            float m = ((u - p[-1].u) * px + (v - p[-1].v) * py) / pl2;
            if (m < 1) {
              m = max(m, 0.f);
              const float qx = u - (p[-1].u + px * m), qy = v - (p[-1].v + py * m);
              if (qx * qx + qy * qy < d2) continue;
            }
          }
          if (after) {
            float m = ((u - p[1].u) * nx + (v - p[1].v) * ny) / nl2;
            if (m > 0) {
              m = min(m, 1.f);
              const float qx = u - (p[1].u + nx * m), qy = v - (p[1].v + ny * m);
              if (qx * qx + qy * qy <= d2) continue;
            }
          }
        }
        const float g = p[0].steep + (p[1].steep - p[0].steep) * k;
        const float Rs = w * (1 + g * g) / (2 * g), z = sqrtf(Rs * Rs - d2), h = z - w * (1 - g * g) / (2 * g);
        // it falls away to both sides of the track
        const float tu = p[0].tu + (p[1].tu - p[0].tu) * k, tv = p[0].tv + (p[1].tv - p[0].tv) * k;
        const float side = tu * ey - tv * ex > 0 ? 1 : -1, tilt = side * sqrtf(d2 / (tu * tu + tv * tv + 1e-9f)) / z;
        const float q3 = h * h * h;
        if (h > highest[o + sx]) {
          highest[o + sx] = h;
          kind[o + sx] = TRACK;
        }
        S0[o + sx] += q3 * h;
        S1[o + sx] += q3 * tilt * tv;
        S2[o + sx] += q3 * -tilt * tu;
      }
    }
  }
};
