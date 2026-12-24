#pragma once
// Float images and the blurs a lens needs.
#include "../common.h"

struct Image {
  int W = 0, H = 0, C = 0;
  vector<float> d;
  void init(int w, int h, int c) {
    W = w;
    H = h;
    C = c;
    d.assign((size_t)w * h * c, 0.f);
  }
  float* at(int x, int y) { return &d[((size_t)y * W + x) * C]; }
  const float* at(int x, int y) const { return &d[((size_t)y * W + x) * C]; }
};

// half size, box filter
static void halve(const Image& a, Image& b) {
  b.W = a.W / 2;
  b.H = a.H / 2;
  b.C = a.C;
  b.d.resize((size_t)b.W * b.H * b.C);
  int C = a.C;
#pragma omp parallel for
  for (int y = 0; y < b.H; y++) {
    const float *p = a.at(0, 2 * y), *q = a.at(0, 2 * y + 1);
    float* o = b.at(0, y);
    for (int x = 0; x < b.W; x++)
      for (int c = 0; c < C; c++)
        o[x * C + c] = .25f * (p[2 * x * C + c] + p[(2 * x + 1) * C + c] + q[2 * x * C + c] + q[(2 * x + 1) * C + c]);
  }
}

static void upsample(const Image& a, Image& b, int W, int H) {
  b.W = W;
  b.H = H;
  b.C = a.C;
  b.d.resize((size_t)W * H * a.C);
  int C = a.C;
  float sx = (float)a.W / W, sy = (float)a.H / H;
#pragma omp parallel for
  for (int y = 0; y < H; y++) {
    float fy = (y + .5f) * sy - .5f;
    int y0 = (int)floorf(fy);
    fy -= y0;
    int y1 = min(a.H - 1, y0 + 1);
    y0 = max(0, y0);
    const float *p = a.at(0, y0), *q = a.at(0, y1);
    float* o = b.at(0, y);
    for (int x = 0; x < W; x++) {
      float fx = (x + .5f) * sx - .5f;
      int x0 = (int)floorf(fx);
      fx -= x0;
      int x1 = min(a.W - 1, x0 + 1);
      x0 = max(0, x0);
      float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
      for (int c = 0; c < C; c++)
        o[x * C + c] = w00 * p[x0 * C + c] + w10 * p[x1 * C + c] + w01 * q[x0 * C + c] + w11 * q[x1 * C + c];
    }
  }
}

// The blur of an open aperture: a disc with a soft rim, a little brighter towards the edge like a real lens.
static void discBlur(const Image& a, Image& b, float r) {
  int R = (int)ceilf(r);
  int C = a.C, W = a.W, H = a.H;
  b.W = W;
  b.H = H;
  b.C = C;
  b.d.resize(a.d.size());
  vector<vector<float>> K(2 * R + 1);
  float sum = 0;
  for (int j = -R; j <= R; j++) {
    K[j + R].resize(2 * R + 1);
    for (int i = -R; i <= R; i++) {
      float d = sqrtf((float)i * i + j * j);
      float w = sat(r - d + .5f);
      w *= .88f + .22f * sat((d / r - .55f) / .45f);
      K[j + R][i + R] = w;
      sum += w;
    }
  }
  for (auto& k : K)
    for (auto& v : k) v /= sum;
#pragma omp parallel
  {
    vector<float> acc((size_t)W * C);
#pragma omp for schedule(dynamic, 4)
    for (int y = 0; y < H; y++) {
      std::fill(acc.begin(), acc.end(), 0.f);
      for (int j = -R; j <= R; j++) {
        int yy = clampf(y + j, 0, H - 1);
        const float* s = a.at(0, yy);
        for (int i = -R; i <= R; i++) {
          float w = K[j + R][i + R];
          if (w <= 0) continue;
          int lo = max(0, -i), hi = min(W, W - i);
          float* o = &acc[lo * C];
          const float* p = s + (size_t)(lo + i) * C;
          int n = (hi - lo) * C;
          for (int q = 0; q < n; q++) o[q] += w * p[q];
          if (lo > 0)
            for (int x = 0; x < lo; x++)
              for (int c = 0; c < C; c++) acc[x * C + c] += w * s[c];
          if (hi < W)
            for (int x = hi; x < W; x++)
              for (int c = 0; c < C; c++) acc[x * C + c] += w * s[(size_t)(W - 1) * C + c];
        }
      }
      memcpy(b.at(0, y), acc.data(), sizeof(float) * W * C);
    }
  }
}

// the same blur for any radius; wide ones are done at half or quarter size
static void lensBlur(const Image& a, Image& b, float r) {
  if (r < .35f) {
    b = a;
    return;
  }
  if (r <= 5.f) {
    discBlur(a, b, max(r, .5f));
    return;
  }
  Image h;
  halve(a, h);
  if (r <= 11.f) {
    Image q;
    discBlur(h, q, r * .5f);
    upsample(q, b, a.W, a.H);
    return;
  }
  Image h2;
  halve(h, h2);
  Image q;
  discBlur(h2, q, r * .25f);
  upsample(q, b, a.W, a.H);
}

// close to a gaussian: three box passes
static void gaussian(Image& a, float sg) {
  int r = max(1, (int)roundf(sg * 1.0f));
  int C = a.C, W = a.W, H = a.H;
  vector<float> t(a.d.size());
  for (int it = 0; it < 3; it++) {
#pragma omp parallel for
    for (int y = 0; y < H; y++)
      for (int c = 0; c < C; c++) {
        const float* s = &a.d[(size_t)y * W * C + c];
        float* o = &t[(size_t)y * W * C + c];
        double acc = 0;
        for (int i = -r; i <= r; i++) acc += s[(size_t)min(W - 1, max(0, i)) * C];
        for (int x = 0; x < W; x++) {
          o[(size_t)x * C] = acc / (2 * r + 1);
          acc += s[(size_t)min(W - 1, x + r + 1) * C] - s[(size_t)max(0, x - r) * C];
        }
      }
#pragma omp parallel for
    for (int x = 0; x < W; x++)
      for (int c = 0; c < C; c++) {
        const float* s = &t[(size_t)x * C + c];
        float* o = &a.d[(size_t)x * C + c];
        size_t S = (size_t)W * C;
        double acc = 0;
        for (int i = -r; i <= r; i++) acc += s[(size_t)min(H - 1, max(0, i)) * S];
        for (int y = 0; y < H; y++) {
          o[(size_t)y * S] = acc / (2 * r + 1);
          acc += s[(size_t)min(H - 1, y + r + 1) * S] - s[(size_t)max(0, y - r) * S];
        }
      }
  }
}
