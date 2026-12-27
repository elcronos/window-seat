#pragma once
// The wing is rendered once in Blender, from one reference camera, as separate passes: overcast light, fog light, sky
// light at five moments and sunlight from ten directions. Every frame mixes those passes with the light of that
// moment, and bends the result to the camera and wing flex of that frame.
#include <map>

#include "camera.h"
#include "image.h"

#ifndef __FLT16_MAX__
#error \
    "This compiler has no half precision numbers. Use GCC 12, Clang 15 or a newer one, for example: make CXX=g++-12"
#endif

static const float REF_W = 4480, REF_H = 2240;  // size of the passes

// Vector types that compile to AVX-512, AVX2 or NEON, whichever the machine has.
typedef _Float16 Half16 __attribute__((vector_size(32)));
typedef float Wide16 __attribute__((vector_size(64)));

struct HalfImage {
  int W = 0, H = 0;
  vector<_Float16> d;
  bool ok = false;

  bool load(const string& path, int w, int h, int shrink) {
    vector<_Float16> full((size_t)w * h * 4);
    if (!loadbin(path, full.data(), full.size() * 2)) return false;
    ok = true;
    W = w / shrink;
    H = h / shrink;
    if (shrink == 1) {
      d.swap(full);
      return true;
    }
    d.resize((size_t)W * H * 4);
#pragma omp parallel for
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        for (int c = 0; c < 4; c++) {
          float a = 0;
          for (int j = 0; j < shrink; j++)
            for (int i = 0; i < shrink; i++)
              a += (float)full[((size_t)(y * shrink + j) * w + x * shrink + i) * 4 + c];
          d[((size_t)y * W + x) * 4 + c] = (_Float16)(a / (shrink * shrink));
        }
    return true;
  }
  float alpha(int x, int y) const { return (float)d[((size_t)y * W + x) * 4 + 3]; }

  // Catmull-Rom sample of all four channels, held to the range of the nearest four pixels so edges cannot ring.
  void sample(float x, float y, float* out) const {
    x -= .5f;
    y -= .5f;
    int xi = (int)floorf(x), yi = (int)floorf(y);
    if (xi < 1 || yi < 1 || xi > W - 3 || yi > H - 3) {
      out[0] = out[1] = out[2] = out[3] = 0;
      return;
    }
    float wx[4], wy[4], s[16];
    cubic(x - xi, wx);
    cubic(y - yi, wy);
    Wide16 sum = {};
    for (int j = 0; j < 4; j++) {
      Half16 row;
      memcpy(&row, &d[((size_t)(yi - 1 + j) * W + xi - 1) * 4], sizeof(row));
      sum += __builtin_convertvector(row, Wide16) * wy[j];
    }
    memcpy(s, &sum, sizeof(s));
    const _Float16 *a = &d[((size_t)yi * W + xi) * 4], *b = a + (size_t)W * 4;
    for (int c = 0; c < 4; c++) {
      float v = s[c] * wx[0] + s[4 + c] * wx[1] + s[8 + c] * wx[2] + s[12 + c] * wx[3];
      float q0 = a[c], q1 = a[4 + c], q2 = b[c], q3 = b[4 + c];
      out[c] = min(max(v, min(min(q0, q1), min(q2, q3)) * .92f), max(max(q0, q1), max(q2, q3)) * 1.08f);
    }
  }
  static void cubic(float t, float* w) {
    float t2 = t * t, t3 = t2 * t;
    w[0] = -.5f * t3 + t2 - .5f * t;
    w[1] = 1.5f * t3 - 2.5f * t2 + 1;
    w[2] = -1.5f * t3 + 2 * t2 + .5f * t;
    w[3] = .5f * t3 - .5f * t2;
  }
};

// Where each pixel of the frame looks up the reference passes: a quartic polynomial in screen space, fitted to a few
// thousand points on the wing. It absorbs parallax and flex, and being smooth it cannot make edges wobble.
struct Warp {
  static const int TERMS = 15;
  double c[TERMS * 2];
  double scale, half;

  static void terms(double x, double y, double* m) {
    m[0] = 1;
    m[1] = x;
    m[2] = y;
    m[3] = x * x;
    m[4] = x * y;
    m[5] = y * y;
    m[6] = m[3] * x;
    m[7] = m[3] * y;
    m[8] = x * m[5];
    m[9] = m[5] * y;
    m[10] = m[6] * x;
    m[11] = m[6] * y;
    m[12] = m[3] * m[5];
    m[13] = x * m[9];
    m[14] = m[9] * y;
  }
  void at(float px, float py, float& sx, float& sy) const {
    double m[TERMS], a = 0, b = 0;
    terms(px * scale - 1, (py - half) * scale, m);
    for (int k = 0; k < TERMS; k++) {
      a += m[k] * c[k * 2];
      b += m[k] * c[k * 2 + 1];
    }
    sx = a;
    sy = b;
  }
};

struct Wing {
  struct Anchor {
    float x, y;  // in the reference image
    V3 p;        // on the wing, cabin frame
  };
  struct Layer {
    const HalfImage* image;
    V3 weight;
  };
  std::map<string, HalfImage> passes;
  vector<float> position;  // cabin-frame position of every second reference pixel
  vector<Anchor> anchors;
  vector<V3> suns;  // the ten sun directions
  int shrink = 1;

  void load(float scale) {
    shrink = scale > .6f ? 1 : scale > .3f ? 2 : scale > .15f ? 4 : 8;
    vector<string> names = {"overcast", "fog", "strobe"};
    for (int i = 0; i < 5; i++) names.push_back("sky_" + std::to_string(i));
    for (int i = 0; i < 10; i++) names.push_back("sun_" + std::to_string(i));
    for (auto& n : names)
      if (!passes[n].load(work("wing/" + n + ".f16"), (int)REF_W, (int)REF_H, shrink)) die("wing/" + n + ".f16");
    position.resize(2240 * 1120 * 3);
    if (!loadbin(work("wing/position.f32"), position.data(), position.size() * 4)) die("wing/position.f32");
    suns.resize(10);
    if (!loadbin(work("wing/suns.f32"), suns.data(), 120)) die("wing/suns.f32");
    const HalfImage& a = passes["overcast"];
    for (int y = 6; y < 1114; y += 9)
      for (int x = 6; x < 2234; x += 9) {
        int ax = 2 * x / shrink, ay = 2 * y / shrink;
        if (ax >= a.W || ay >= a.H || a.alpha(ax, ay) < .98f) continue;
        const float* p = &position[((size_t)y * 2240 + x) * 3];
        anchors.push_back({2 * x + 1.f, 2 * y + 1.f, V3(p[0], p[1], p[2])});
      }
  }

  V3 positionAt(float x, float y) const {
    int xi = (int)clampf(x * .5f, 0, 2239), yi = (int)clampf(y * .5f, 0, 1119);
    const float* p = &position[((size_t)yi * 2240 + xi) * 3];
    return V3(p[0], p[1], p[2]);
  }

  // flex is the height of the tip in metres; the passes were rendered at 0.62
  Warp fit(const Camera& cam, float flex) const {
    const int n = Warp::TERMS;
    Warp w;
    w.scale = 2.0 / cam.W;
    w.half = cam.H * .5;
    vector<double> A(n * n, 0.0), b(n * 2, 0.0);
    double m[Warp::TERMS];
    for (auto& a : anchors) {
      V3 p = a.p;
      float out = max(0.f, (p.y - 1.98f) / 14.32f), px, py;
      p.z += (flex - .62f) * out * out;
      if (!cam.project(p, px, py)) continue;
      double X = px * w.scale - 1, Y = (py - w.half) * w.scale;
      if (fabs(X) > 1.25 || fabs(Y) > .8) continue;
      Warp::terms(X, Y, m);
      for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) A[i * n + j] += m[i] * m[j];
        b[i * 2] += m[i] * a.x;
        b[i * 2 + 1] += m[i] * a.y;
      }
    }
    for (int i = 0; i < n; i++) A[i * n + i] *= 1 + 1e-9;
    // Gauss-Jordan elimination
    for (int i = 0; i < n; i++) {
      int p = i;
      for (int r = i + 1; r < n; r++)
        if (fabs(A[r * n + i]) > fabs(A[p * n + i])) p = r;
      if (p != i) {
        for (int c = 0; c < n; c++) std::swap(A[p * n + c], A[i * n + c]);
        for (int c = 0; c < 2; c++) std::swap(b[p * 2 + c], b[i * 2 + c]);
      }
      for (int r = 0; r < n; r++) {
        if (r == i) continue;
        double f = A[r * n + i] / A[i * n + i];
        for (int c = i; c < n; c++) A[r * n + c] -= f * A[i * n + c];
        for (int c = 0; c < 2; c++) b[r * 2 + c] -= f * b[i * 2 + c];
      }
    }
    for (int i = 0; i < n; i++)
      for (int c = 0; c < 2; c++) w.c[i * 2 + c] = b[i * 2 + c] / A[i * n + i];
    return w;
  }

  void add(vector<Layer>& mix, const string& name, V3 weight) const {
    if (weight.x + weight.y + weight.z > 1e-5f) mix.push_back({&passes.at(name), weight});
  }
  // sunlight between the two nearest rendered directions
  void addSun(vector<Layer>& mix, V3 sun, V3 light) const {
    float best = 1e9, bu = 0;
    int bi = 0;
    for (int k = 0; k < 9; k++) {
      V3 e = suns[k + 1] - suns[k];
      float u = sat(dot(sun - suns[k], e) / dot(e, e));
      V3 q = suns[k] + e * u - sun;
      if (dot(q, q) < best) {
        best = dot(q, q);
        bi = k;
        bu = u;
      }
    }
    add(mix, "sun_" + std::to_string(bi), light * (1 - bu));
    add(mix, "sun_" + std::to_string(bi + 1), light * bu);
  }
  // skylight between the two nearest rendered moments, on the cloud act's clock
  void addSky(vector<Layer>& mix, float clock, float amount) const {
    static const float key[5] = {14.5f, 16.f, 19.f, 23.f, 26.8333f};
    int a = 0;
    while (a < 3 && clock > key[a + 1]) a++;
    float u = sat((clock - key[a]) / (key[a + 1] - key[a]));
    add(mix, "sky_" + std::to_string(a), V3(1, 1, 1) * (amount * (1 - u)));
    add(mix, "sky_" + std::to_string(a + 1), V3(1, 1, 1) * (amount * u));
  }
};
