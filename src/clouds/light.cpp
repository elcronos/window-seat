// Light inside the cloud deck. Two things are worked out once and stored:
//   depth.bin                      how much cloud lies between every point and the sun
//   sunlight.bin, skylight.bin     light that has scattered more than once, seen from 16 (sun) or 4 (sky) directions
// The second part follows millions of photons through the deck until they leave it.
//
//   build/cloud_light <million sun photons> <million sky photons>
//
// The path of a photon hangs on the last digit of every number, like that of a raindrop, so this file is written and
// built with the same care. film/rain.cpp explains how.
#include "../same.h"
#include "grid.h"

#ifdef __FAST_MATH__
#error "Build this file the way the Makefile does, without -ffast-math."
#endif

using same::muladd;

static vector<uint8_t> D;
static inline float dens(float x, float y, float z) {  // trilinear, metres
  float fx = x / LDX - 0.5f, fy = y / LDX - 0.5f, fz = z / LDZ - 0.5f;
  int i = (int)floorf(fx), j = (int)floorf(fy), k = (int)floorf(fz);
  fx -= i;
  fy -= j;
  fz -= k;
  if (k < -1 || k >= LNZ) return 0;
  int i0 = i & (LNX - 1), i1 = (i + 1) & (LNX - 1), j0 = j & (LNY - 1), j1 = (j + 1) & (LNY - 1);
  auto G = [&](int a, int b, int c) -> float {
    return (c < 0 || c >= LNZ) ? 0.f : D[((size_t)c * LNY + b) * LNX + a];
  };
  float a = mixf(mixf(G(i0, j0, k), G(i1, j0, k), fx), mixf(G(i0, j1, k), G(i1, j1, k), fx), fy);
  float b = mixf(mixf(G(i0, j0, k + 1), G(i1, j0, k + 1), fx), mixf(G(i0, j1, k + 1), G(i1, j1, k + 1), fx), fy);
  return mixf(a, b, fz) * (1 / 255.f);
}
static inline float hg(float c, float g) {
  float d = 1 + g * g - 2 * g * c;
  return (1 - g * g) / (4 * (float)M_PI * d * sqrtf(d));
}
static const float G1 = 0.86f, G2 = -0.3f, WF = 0.94f;
static inline float phase(float c) { return WF * hg(c, G1) + (1 - WF) * hg(c, G2); }
int main(int argc, char** argv) {
  const float el = SUN_ELEVATION * M_PI / 180, az = SUN_AZIMUTH * M_PI / 180;
  const double NS = (argc > 1 ? atof(argv[1]) : 8) * 1e6, NK = (argc > 2 ? atof(argv[2]) : 2.5) * 1e6;
  D.resize((size_t)LNX * LNY * LNZ);
  if (!loadbin(work("clouds/density.bin"), D.data(), D.size())) die(work("clouds/density.bin"));
  double t0 = now();
  const V3 sd(same::cos(az) * same::cos(el), same::sin(az) * same::cos(el), same::sin(el));
  // optical depth
  {
    vector<float> OD((size_t)LNX * LNY * LNZ);
    const float st = 12.f;
#pragma omp parallel for schedule(dynamic, 1)
    for (int k = 0; k < LNZ; k++)
      for (int j = 0; j < LNY; j++)
        for (int i = 0; i < LNX; i++) {
          float x = (i + .5f) * LDX, y = (j + .5f) * LDX, z = (k + .5f) * LDZ;
          float o = 0, t = st * 0.5f;
          float s = st;
          while (1) {
            float zz = z + sd.z * t;
            if (zz >= ZTOP) break;
            o += dens(x + sd.x * t, y + sd.y * t, zz) * s;
            if (o * SIG0 > 14) break;
            t += s;
            if (t > 400) s = min(24.f, s * 1.03f);
          }
          OD[((size_t)k * LNY + j) * LNX + i] = o * SIG0;
        }
    savebin(work("clouds/depth.bin"), OD.data(), OD.size() * 4);
    printf("shadows %.0f s\n", now() - t0);
  }
  // directions (view dirs), relative azimuth to the sun, slight downward tilt
  static const float phi[16] = {-100, -62, -38, -24, -14, -7, -2.5f, 0, 2.5f, 7, 14, 24, 38, 62, 100, 135};
  float kx[16] = {0}, ky[16] = {0}, kz[16] = {0};
  for (int q = 0; q < 16; q++) {
    float a = az + phi[q] * M_PI / 180;
    float f = 1 - fabsf(phi[q]) / 24.f;
    if (f < 0) f = 0;
    float e = -4 * M_PI / 180 * (1 - f) + el * f;
    kx[q] = -cosf(a) * cosf(e);
    ky[q] = -sinf(a) * cosf(e);
    kz[q] = -sinf(e);
  }  // light travels toward camera = -view
  size_t MC = (size_t)MNX * MNY * MNZ;
  float V = MDX * MDX * MDZ;
  float sm = SIG0;
  const int ND = 16;
  vector<float> F(MC * ND, 0.f);
  double area = (double)LX * LX;
  // The photons come in two streams, each with its own random numbers, so the light does not depend on the number of
  // cores.
  const int STREAMS = 2;
  auto run = [&](bool sun, double N, vector<float>& total) {
    int SW = 1024, SH = 512;
    vector<float> sky(SW * SH * 3);
    if (!loadbin(work("sky/dome_small.f32"), sky.data(), sky.size() * 4)) die(work("sky/dome_small.f32"));
    vector<float> part[STREAMS];
#pragma omp parallel for num_threads(STREAMS) schedule(static, 1)
    for (int stream = 0; stream < STREAMS; stream++) {
      vector<float>& F = part[stream];
      F.assign(total.size(), 0.f);
      Rng r(1234 + stream * 77 + (sun ? 0 : 999));
      for (long p = 0; p < (long)(N / STREAMS); p++) {
        float x = r.f() * LX, y = r.f() * LX, z = ZTOP - 1e-3f;
        float dx, dy, dz;
        float w[3] = {1, 1, 1};
        float w0;
        if (sun) {
          dx = -sd.x;
          dy = -sd.y;
          dz = -sd.z;
          w0 = sinf(el) * area / N;
        } else {
          float u = r.f(), v = r.f() * 2 * M_PI;
          float ct = sqrtf(u), st = sqrtf(1 - u);
          dx = st * same::cos(v);
          dy = st * same::sin(v);
          dz = -ct;  // from direction -d
          float zen = acosf(ct);
          float a = atan2f(-dy, -dx) - az;
          a = a / (2 * M_PI) + 0.5f;
          a -= floorf(a);
          int sx = min(SW - 1, (int)(a * SW)), sy = min(SH / 2 - 2, (int)(zen / M_PI * SH));
          float* L = &sky[(sy * SW + sx) * 3];
          w[0] = L[0];
          w[1] = L[1];
          w[2] = L[2];
          w0 = M_PI * area / N;
        }
        int order = 0;
        float dep = w0 / (sm * V);
        for (int it = 0; it < 4000; it++) {
          float t = -same::log(muladd(-r.f(), 0.9999999f, 1)) / sm;
          x = muladd(dx, t, x);
          y = muladd(dy, t, y);
          z = muladd(dz, t, z);
          if (z <= 0 || z >= ZTOP) break;
          if (!sun || order > 0) {
            int mi = ((int)floorf(x / MDX)) & (MNX - 1), mj = ((int)floorf(y / MDX)) & (MNY - 1),
                mk = min(MNZ - 1, (int)(z / MDZ));
            float* f = &F[(((size_t)mk * MNY + mj) * MNX + mi) * ND];
            if (sun) {
              float ph[16];
              for (int q = 0; q < 16; q++) {
                float c = dx * kx[q] + dy * ky[q] + dz * kz[q];
                float d1 = 1 + G1 * G1 - 2 * G1 * c, d2 = 1 + G2 * G2 - 2 * G2 * c;
                ph[q] = (WF * (1 - G1 * G1) / (d1 * sqrtf(d1)) + (1 - WF) * (1 - G2 * G2) / (d2 * sqrtf(d2))) *
                        (float)(0.25 / M_PI);
              }
              for (int q = 0; q < 16; q++) f[q] += ph[q] * dep;
            } else {
              static const int kk[4] = {7, 12, 13, 14};
              for (int q = 0; q < 4; q++) {
                int a = kk[q], b = 14 - kk[q];
                float c1 = dx * kx[a] + dy * ky[a] + dz * kz[a], c2 = dx * kx[b] + dy * ky[b] + dz * kz[b];
                float pv = 0.5f * (phase(c1) + phase(c2)) * dep;
                f[q * 3] += pv * w[0];
                f[q * 3 + 1] += pv * w[1];
                f[q * 3 + 2] += pv * w[2];
              }
            }
          }
          // real collision? stochastic trilinear
          int ii = ((int)floorf(x / LDX - 0.5f + r.f())) & (LNX - 1),
              jj = ((int)floorf(y / LDX - 0.5f + r.f())) & (LNY - 1),
              kk2 = (int)floorf(muladd(z, 1 / LDZ, -0.5f) + r.f());
          if (kk2 < 0 || kk2 >= LNZ) continue;
          if (r.f() * 255.f < D[((size_t)kk2 * LNY + jj) * LNX + ii]) {
            order++;
            float g = (r.f() < WF) ? G1 : G2;
            float s = (1 - g * g) / muladd(g, 2 * r.f(), 1 - g);
            float c = muladd(-s, s, 1 + g * g) * 0.5f / g;
            c = clampf(c, -1, 1);
            float sn = sqrtf(max(0.f, 1 - c * c)), ph = 2 * M_PI * r.f();
            // the new direction: c along the old one, sn across it, turned by ph
            V3 u = fabsf(dz) < 0.9f ? V3(-dy, dx, 0) : V3(0, -dz, dy);
            u = u * same::inverseSqrt(muladd(u.y, u.y, dy * dy));
            const V3 v(muladd(dy, u.z, -(dz * u.y)), muladd(dz, u.x, -(dx * u.z)), muladd(dx, u.y, -(dy * u.x)));
            const float a = sn * same::cos(ph), b = sn * same::sin(ph);
            V3 nd(muladd(b, v.x, muladd(a, u.x, dx * c)), muladd(b, v.y, muladd(a, u.y, dy * c)),
                  muladd(b, v.z, muladd(a, u.z, dz * c)));
            nd = nd * same::inverseSqrt(muladd(nd.z, nd.z, muladd(nd.x, nd.x, nd.y * nd.y)));
            dx = nd.x;
            dy = nd.y;
            dz = nd.z;
          }
        }
      }
    }
#pragma omp parallel for
    for (size_t i = 0; i < total.size(); i++)
      for (const vector<float>& F : part) total[i] += F[i];
  };
  run(true, NS, F);
  auto blur = [&](vector<float>& F, int it) {
    vector<float> G(F.size());
    for (int q = 0; q < it; q++) {  // small binomial blur in xyz
#pragma omp parallel for
      for (int k = 0; k < MNZ; k++)
        for (int j = 0; j < MNY; j++)
          for (int i = 0; i < MNX; i++) {
            float acc[16] = {0};
            for (int a = -1; a <= 1; a++)
              for (int b = -1; b <= 1; b++)
                for (int c = -1; c <= 1; c++) {
                  float wt = (a ? 1 : 2) * (b ? 1 : 2) * (c ? 1 : 2) / 64.f;
                  int kk = min(MNZ - 1, max(0, k + a));
                  float* f = &F[(((size_t)kk * MNY + ((j + b) & (MNY - 1))) * MNX + ((i + c) & (MNX - 1))) * ND];
                  for (int e = 0; e < ND; e++) acc[e] += wt * f[e];
                }
            float* g = &G[(((size_t)k * MNY + j) * MNX + i) * ND];
            for (int e = 0; e < ND; e++) g[e] = acc[e];
          }
      F.swap(G);
    }
  };
  blur(F, 1);
  savebin(work("clouds/sunlight.bin"), F.data(), F.size() * 4);
  printf("sunlight %.0f s\n", now() - t0);
  std::fill(F.begin(), F.end(), 0.f);
  run(false, NK, F);
  blur(F, 2);
  vector<float> Q(MC * 12);
  for (size_t i = 0; i < MC; i++)
    for (int e = 0; e < 12; e++) Q[i * 12 + e] = F[i * ND + e];
  savebin(work("clouds/skylight.bin"), Q.data(), Q.size() * 4);
  printf("skylight %.0f s\n", now() - t0);
}
