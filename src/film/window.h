#pragma once
// The window surround and cabin wall: a moulded profile around a rounded opening, lit by the real view outside.
#include "camera.h"

// half width, half height and corner radius of the opening, metres
static const float OPEN_X = .113f, OPEN_Z = .161f, OPEN_R = .086f;

// signed distance to the edge of the opening, with its gradient
static inline float outline(float x, float z, float& gx, float& gz) {
  float ax = fabsf(x) - (OPEN_X - OPEN_R), az = fabsf(z) - (OPEN_Z - OPEN_R);
  float sx = x < 0 ? -1 : 1, sz = z < 0 ? -1 : 1;
  if (ax > 0 && az > 0) {
    float l = sqrtf(ax * ax + az * az);
    gx = sx * ax / l;
    gz = sz * az / l;
    return l - OPEN_R;
  }
  if (ax > az) {
    gx = sx;
    gz = 0;
    return ax - OPEN_R;
  }
  gx = 0;
  gz = sz;
  return az - OPEN_R;
}

// profile of the moulding: distance from the opening, and depth (cabin y) there
static const float PQ[] = {0.f,    .0035f, .0050f, .0120f, .0215f, .0255f, .0310f, .0390f,
                           .0600f, .0790f, .0800f, .0812f, .0822f, .1100f, .2000f, .6f};
static const float PY[] = {1.9265f, 1.9215f, 1.9185f, 1.8990f, 1.8725f, 1.8662f, 1.8632f, 1.8628f,
                           1.8645f, 1.8668f, 1.8700f, 1.8700f, 1.8678f, 1.8690f, 1.8790f, 1.96f};
static const int NP = 16;

static inline float exactProfile(float q, float& dy) {
  if (q <= 0) {
    dy = 0;
    return PY[0];
  }
  int i = 0;
  while (i < NP - 2 && q > PQ[i + 1]) i++;
  auto m = [&](int k) -> float {
    if (k <= 0) return (PY[1] - PY[0]) / (PQ[1] - PQ[0]);
    if (k >= NP - 1) return (PY[NP - 1] - PY[NP - 2]) / (PQ[NP - 1] - PQ[NP - 2]);
    float a = (PY[k] - PY[k - 1]) / (PQ[k] - PQ[k - 1]), b = (PY[k + 1] - PY[k]) / (PQ[k + 1] - PQ[k]);
    return a * b <= 0 ? 0 : 2 * a * b / (a + b);
  };
  float h = PQ[i + 1] - PQ[i], t = sat((q - PQ[i]) / h), m0 = m(i) * h, m1 = m(i + 1) * h;
  float t2 = t * t, t3 = t2 * t;
  dy =
      ((6 * t2 - 6 * t) * PY[i] + (3 * t2 - 4 * t + 1) * m0 + (-6 * t2 + 6 * t) * PY[i + 1] + (3 * t2 - 2 * t) * m1) /
      h;
  return (2 * t3 - 3 * t2 + 1) * PY[i] + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * PY[i + 1] + (t3 - t2) * m1;
}

// the same, from a table: this is asked for millions of times per frame
static inline float profile(float q, float& dy) {
  static const int N = 24000;
  static const float END = .6f;
  static const vector<float> table = [] {
    vector<float> t((N + 2) * 2);
    for (int i = 0; i < N + 2; i++) t[i * 2] = exactProfile(i * END / N, t[i * 2 + 1]);
    return t;
  }();
  if (q <= 0 || q >= END) return exactProfile(q, dy);
  float x = q * (N / END);
  int i = (int)x;
  float f = x - i;
  const float* t = &table[i * 2];
  dy = t[1] + (t[3] - t[1]) * f;
  return t[0] + (t[2] - t[0]) * f;
}

struct Surround {
  static const int NA = 128, NQ = 48;
  vector<V3> E;  // light arriving at NA angles around the opening and NQ distances from it
  V3 inside, sunlight, sun;
  static float qk(int k) {
    float t = k / (float)(NQ - 1);
    return t < .1f
               ? mixf(0, .0035f, t / .1f)
               : (t < .55f
                      ? mixf(.0035f, .0255f, (t - .1f) / .45f)
                      : (t < .75f ? mixf(.0255f, .045f, (t - .55f) / .2f) : mixf(.045f, .20f, (t - .75f) / .25f)));
  }
  static float kq(float q) {
    return (NQ - 1) * (q < .0035f ? .1f * q / .0035f
                                  : (q < .0255f ? .1f + .45f * (q - .0035f) / .022f
                                                : (q < .045f ? .55f + .2f * (q - .0255f) / .0195f
                                                             : min(1.f, .75f + .25f * (q - .045f) / .155f))));
  }
  // point on the outline at angle a, offset q
  static V3 pt(float a, float q) {
    float c = cosf(a), s = sinf(a);
    float lo = 0, hi = .5f;
    float gx, gz;
    for (int i = 0; i < 18; i++) {
      float m = .5f * (lo + hi);
      if (outline(c * m, s * m, gx, gz) < q)
        lo = m;
      else
        hi = m;
    }
    float dy;
    return V3(c * lo, profile(q, dy), s * lo);
  }

  // gather the light that reaches the moulding through the window
  template <class ENV>
  void light(const ENV& env, V3 in) {
    inside = in;
    E.assign(NA * NQ, V3(0, 0, 0));
#pragma omp parallel for schedule(dynamic, 4)
    for (int a = 0; a < NA; a++) {
      Rng g(a * 91 + 3);
      for (int k = 0; k < NQ; k++) {
        float q = qk(k);
        V3 p = pt(a * 2 * M_PI / NA, q);
        float gx, gz, dy;
        outline(p.x, p.z, gx, gz);
        profile(q, dy);
        V3 n = norm(V3(dy * gx, -1, dy * gz));
        V3 t = fabsf(n.y) < .9f ? norm(cross(V3(0, 1, 0), n)) : V3(1, 0, 0), b = cross(n, t);
        V3 acc(0, 0, 0);
        const int S = 144;
        for (int s = 0; s < S; s++) {
          float u = ((s % 12) + g.f()) / 12, v = ((s / 12) + g.f()) / 12 * 2 * M_PI;
          float r = sqrtf(u), z = sqrtf(1 - u);
          V3 w = t * (r * cosf(v)) + b * (r * sinf(v)) + n * z;
          if (w.y > .01f) {
            float d = (1.9265f - p.y) / w.y;
            float x = p.x + w.x * d, zz = p.z + w.z * d;
            float ga, gb;
            float o = outline(x, zz, ga, gb);
            if (o < 0)
              acc += env(w) * .86f;
            else
              acc += in * 2.2f;
          } else
            acc += in;
        }
        E[a * NQ + k] = acc * (1.f / S);
      }
    }
    // light bounced around inside the reveal
    V3 m(0, 0, 0);
    for (int a = 0; a < NA; a++)
      for (int k = 6; k < 26; k++) m += E[a * NQ + k];
    m = m * (1.f / (NA * 20));
    for (int a = 0; a < NA; a++)
      for (int k = 0; k < NQ; k++) {
        float w = k < 27 ? .24f : .06f;
        E[a * NQ + k] += m * w;
      }
  }
  V3 irr(float x, float z, float q) const {
    float a = atan2f(z, x) / (2 * M_PI) * NA;
    if (a < 0) a += NA;
    int i = (int)a;
    float f = a - i;
    int i0 = i % NA, i1 = (i + 1) % NA;
    float k = clampf(kq(q), 0, NQ - 1.001f);
    int k0 = (int)k;
    float g = k - k0;
    return (E[i0 * NQ + k0] * (1 - f) + E[i1 * NQ + k0] * f) * (1 - g) +
           (E[i0 * NQ + k0 + 1] * (1 - f) + E[i1 * NQ + k0 + 1] * f) * g;
  }

  // colour c and distance tt where a ray from the camera meets the surround; false if it goes out of the window
  template <class ENV>
  bool hit(V3 o, V3 d, const ENV& env, V3& c, float& tt) const {
    if (d.y < .02f) return false;
    o.z -= WINDOW_Z;
    {
      float a, b_;
      float t1 = (1.8620f - o.y) / d.y, t2 = (1.9265f - o.y) / d.y;
      if (outline(o.x + d.x * t1, o.z + d.z * t1, a, b_) < 0 && outline(o.x + d.x * t2, o.z + d.z * t2, a, b_) <= 0)
        return false;
    }
    float y0 = 1.8620f, y1 = 1.9265f;
    float gx, gz, dy;
    auto F = [&](float y, float& q) {
      float t = (y - o.y) / d.y;
      q = outline(o.x + d.x * t, o.z + d.z * t, gx, gz);
      return profile(q, dy) - y;
    };
    float q;
    if (o.y >= y0) return false;
    float ya = y0;
    if (F(ya, q) <= 0) {  // hits the face directly: refine backwards
      float lo = o.y + .001f, hi = ya;
      for (int i = 0; i < 16; i++) {
        float m = .5f * (lo + hi);
        if (F(m, q) > 0)
          lo = m;
        else
          hi = m;
      }
      ya = hi;
    } else {
      float yb = ya;
      bool h = false;
      const int S = 30;
      for (int i = 1; i <= S; i++) {
        yb = y0 + (y1 - y0) * i / S;
        if (F(yb, q) <= 0) {
          h = true;
          break;
        }
        ya = yb;
      }
      if (!h || (q <= 0)) return false;
      float lo = ya, hi = yb;
      for (int i = 0; i < 14; i++) {
        float m = .5f * (lo + hi);
        if (F(m, q) > 0)
          lo = m;
        else
          hi = m;
      }
      ya = hi;
    }
    float t = (ya - o.y) / d.y;
    V3 p = o + d * t;
    q = outline(p.x, p.z, gx, gz);
    profile(q, dy);
    V3 n = norm(V3(dy * gx, -1, dy * gz));
    tt = t;
    float mm = 1000;
    float g1 = perlin(p.x * mm * .85f, p.z * mm * .85f, p.y * mm * .85f, 4096, 4096, 51),
          g2 = perlin(p.x * mm * .33f, p.z * mm * .33f, p.y * mm * .33f, 4096, 4096, 52);
    bool seal = q < .0040f;  // the black rubber seal
    n = norm(n + V3(g1, 0, g2) * (seal ? .006f : .045f));
    V3 alb(.70f, .69f, .665f);
    float ru = 0;
    if (q < .0040f) {
      alb = V3(.018f, .018f, .019f);
      ru = 1;
    }
    if (q > .0792f && q < .0818f) alb = alb * .12f;
    if (!ru) {
      float gq = smooth(.0066f, .0073f, q) * (1 - smooth(.0083f, .0090f, q));
      alb = alb * (1 - .80f * gq);
    }
    alb = alb * (1 + .030f * g1 + .04f * g2);
    if (!ru) alb = alb * (1 - .35f * smooth(.0085f, .0035f, q));
    V3 e = irr(p.x, p.z, q);
    V3 v = d * -1.f;
    float nv = max(.03f, dot(n, v));
    V3 r = n * (2 * dot(n, v)) - v;
    V3 s = inside;
    if (r.y > .0f) {
      float dd = (1.9265f - p.y) / max(r.y, .03f);
      float a, b;
      float oo = outline(p.x + r.x * dd, p.z + r.z * dd, a, b);
      float w = smooth(.030f, -.030f, oo) * smooth(.0f, .30f, r.y);
      V3 r2 = norm(V3(r.x * .8f, max(r.y, .25f), r.z * .8f));
      s = env(r2) * (w * .8f) + inside * (1 - w);
    }
    float m5 = 1 - nv;
    m5 = m5 * m5 * m5 * m5 * m5;
    float Fr = (.035f + .75f * m5 * .5f) * (ru ? .55f : .75f);
    c = alb * e + s * Fr;
    if (sunlight.x > 0 && sun.y > .02f) {
      float nl = dot(n, sun);
      if (nl > 0) {
        float dd = (1.9265f - p.y) / sun.y;
        float a, b;
        float oo = outline(p.x + sun.x * dd, p.z + sun.z * dd, a, b);
        float vis = smooth(.0012f + dd * .006f, -.0012f - dd * .006f, oo);
        c += alb * sunlight * (nl * vis * .31831f * .86f);
      }
    }
    return true;
  }
};
