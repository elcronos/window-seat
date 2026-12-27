#pragma once
// Ray-marches the cloud deck: single scattering from an exact shadow volume, multiple scattering from light.cpp.
#include "grid.h"

struct Clouds {
  vector<int16_t> S0, S1, S2, S3;
  vector<float> OD;
  vector<float> MS, MK;
  vector<uint8_t> DT;
  vector<uint8_t> DM[4];
  vector<float> sky;
  int SW = 0, SH = 0;
  V3 sd;
  float saz = 0, sel = 0;
  V3 Esun;
  static const int DN = 128;
  float DV = 1.35f;  // detail tile voxel size
  float coarse = 1;  // far clouds are read from smaller copies; 0 reads every one in full, which takes longer
  static constexpr float G1 = 0.86f, G2 = -0.3f, WF = 0.94f;
  static constexpr float RE = 6.371e6f;
  static inline float hg(float c, float g) {
    float d = 1 + g * g - 2 * g * c;
    return (1 - g * g) / (4 * (float)M_PI * d * sqrtf(d));
  }
  static inline float phase(float c) { return WF * hg(c, G1) + (1 - WF) * hg(c, G2); }
  template <class T>
  static void read(const char* name, vector<T>& to, size_t count) {
    to.resize(count);
    if (!loadbin(work(name), to.data(), count * sizeof(T))) die(work(name));
  }

  void load() {
    sel = SUN_ELEVATION * M_PI / 180;
    saz = SUN_AZIMUTH * M_PI / 180;
    sd = V3(cosf(saz) * cosf(sel), sinf(saz) * cosf(sel), sinf(sel));
    Esun = SUNLIGHT;
    read("clouds/field.bin", S0, (size_t)NX * NY * NZ);
    auto down = [&](vector<int16_t>& A, int nx, int nz, vector<int16_t>& B) {
      int mx = nx / 2, mz = nz / 2;
      B.resize((size_t)mx * mx * mz);
#pragma omp parallel for
      for (int k = 0; k < mz; k++)
        for (int j = 0; j < mx; j++)
          for (int i = 0; i < mx; i++) {
            int a = 0;
            for (int q = 0; q < 8; q++)
              a += A[((size_t)(2 * k + (q >> 2)) * nx + 2 * j + ((q >> 1) & 1)) * nx + 2 * i + (q & 1)];
            B[((size_t)k * mx + j) * mx + i] = a / 8;
          }
    };
    down(S0, NX, NZ, S1);
    down(S1, NX / 2, NZ / 2, S2);
    down(S2, NX / 4, NZ / 4, S3);
    read("clouds/depth.bin", OD, (size_t)LNX * LNY * LNZ);
    size_t MC = (size_t)MNX * MNY * MNZ;
    read("clouds/sunlight.bin", MS, MC * 16);
    read("clouds/skylight.bin", MK, MC * 12);
    SW = 4096;
    SH = 2048;
    read("sky/dome.f32", sky, (size_t)SW * SH * 3);
    // small-scale billows, one tile repeated everywhere
    DT.resize(DN * DN * DN);
#pragma omp parallel for
    for (int k = 0; k < DN; k++)
      for (int j = 0; j < DN; j++)
        for (int i = 0; i < DN; i++) {
          float x = i / (float)DN, y = j / (float)DN, z = k / (float)DN;
          auto W = [&](int p, uint32_t s) {  // fully periodic worley
            float X = x * p, Y = y * p, Z = z * p;
            int xi = (int)X, yi = (int)Y, zi = (int)Z;
            float best = 9;
            for (int c = -1; c <= 1; c++)
              for (int b = -1; b <= 1; b++)
                for (int a = -1; a <= 1; a++) {
                  uint32_t h = hash3(wrapi(xi + a, p), wrapi(yi + b, p), wrapi(zi + c, p), s);
                  float ox = xi + a + (h & 1023) / 1023.f - X, oy = yi + b + ((h >> 10) & 1023) / 1023.f - Y,
                        oz = zi + c + ((h >> 20) & 1023) / 1023.f - Z;
                  best = min(best, ox * ox + oy * oy + oz * oz);
                }
            return 1 - sqrtf(best);
          };
          float v = 0.50f * W(6, 1) + 0.27f * W(13, 2) + 0.16f * W(27, 3) + 0.09f * W(54, 4);
          DT[(k * DN + j) * DN + i] = (uint8_t)(255 * sat((v - 0.12f) / 0.74f));
        }
    DM[0] = DT;
    for (int m = 1; m < 4; m++) {
      int n = DN >> m;
      DM[m].resize((size_t)n * n * n);
      const vector<uint8_t>& A = DM[m - 1];
      int n2 = n * 2;
      for (int k = 0; k < n; k++)
        for (int j = 0; j < n; j++)
          for (int i = 0; i < n; i++) {
            int a = 0;
            for (int q = 0; q < 8; q++)
              a += A[((size_t)(2 * k + (q >> 2)) * n2 + 2 * j + ((q >> 1) & 1)) * n2 + 2 * i + (q & 1)];
            DM[m][((size_t)k * n + j) * n + i] = (a + 4) / 8;
          }
    }
  }
  static inline float tri16(const int16_t* A, int n, int nz, float fx, float fy, float fz) {
    int i = (int)floorf(fx), j = (int)floorf(fy), k = (int)floorf(fz);
    fx -= i;
    fy -= j;
    fz -= k;
    int m = n - 1;
    int i0 = i & m, i1 = (i + 1) & m, j0 = j & m, j1 = (j + 1) & m;
    int k0 = k < 0 ? 0 : (k >= nz ? nz - 1 : k), k1 = k + 1 < 0 ? 0 : (k + 1 >= nz ? nz - 1 : k + 1);
    const int16_t *a = A + ((size_t)k0 * n + j0) * n, *b = A + ((size_t)k0 * n + j1) * n,
                  *c = A + ((size_t)k1 * n + j0) * n, *d = A + ((size_t)k1 * n + j1) * n;
    float p = mixf(mixf(a[i0], a[i1], fx), mixf(b[i0], b[i1], fx), fy),
          q = mixf(mixf(c[i0], c[i1], fx), mixf(d[i0], d[i1], fx), fy);
    return mixf(p, q, fz) * (1.f / SCL);
  }
  inline float sfield(float x, float y, float z, float t) const {
    float zz = z > ZTOP - DZ ? ZTOP - DZ : z;
    float ex = z - zz;
    float s;
    auto L0 = [&]() { return tri16(S0.data(), NX, NZ, x / DX, y / DX, zz / DZ); };
    auto Lk = [&](const vector<int16_t>& V, int k) {
      float f = (float)(1 << k), o = 0.5f * (1 - 1 / f);
      return tri16(V.data(), NX >> k, NZ >> k, x / (f * DX) - o, y / (f * DX) - o, zz / (f * DZ) - o);
    };
    // distance-matched detail with soft hand-over between levels
    t *= coarse;
    if (t < 2600)
      s = L0();
    else if (t < 3400) {
      float u = (t - 2600) / 800;
      s = L0() * (1 - u) + Lk(S1, 1) * u;
    } else if (t < 6500)
      s = Lk(S1, 1);
    else if (t < 8500) {
      float u = (t - 6500) / 2000;
      s = Lk(S1, 1) * (1 - u) + Lk(S2, 2) * u;
    } else if (t < 14000)
      s = Lk(S2, 2);
    else if (t < 18000) {
      float u = (t - 14000) / 4000;
      s = Lk(S2, 2) * (1 - u) + Lk(S3, 3) * u;
    } else
      s = Lk(S3, 3);
    return s - ex;
  }
  inline float detail(float x, float y, float z, int lod = 0) const {
    float iv = 1 / (DV * (1 << lod)), of = lod ? 0.5f * (1 - 1.f / (1 << lod)) : 0;
    float fx = x * iv - of, fy = y * iv - of, fz = z * iv - of;
    int i = (int)floorf(fx), j = (int)floorf(fy), k = (int)floorf(fz);
    fx -= i;
    fy -= j;
    fz -= k;
    int N = DN >> lod, m = N - 1;
    int i0 = i & m, i1 = (i + 1) & m, j0 = j & m, j1 = (j + 1) & m, k0 = k & m, k1 = (k + 1) & m;
    const uint8_t* A = DM[lod].data();
    const uint8_t *a = A + (k0 * N + j0) * N, *b = A + (k0 * N + j1) * N, *c = A + (k1 * N + j0) * N,
                  *d = A + (k1 * N + j1) * N;
    float p = mixf(mixf(a[i0], a[i1], fx), mixf(b[i0], b[i1], fx), fy),
          q = mixf(mixf(c[i0], c[i1], fx), mixf(d[i0], d[i1], fx), fy);
    return mixf(p, q, fz) * (1 / 255.f);
  }
  inline float od(float x, float y, float z) const {
    float fx = x / LDX - 0.5f, fy = y / LDX - 0.5f, fz = z / LDZ - 0.5f;
    int i = (int)floorf(fx), j = (int)floorf(fy), k = (int)floorf(fz);
    fx -= i;
    fy -= j;
    fz -= k;
    int m = LNX - 1;
    int i0 = i & m, i1 = (i + 1) & m, j0 = j & m, j1 = (j + 1) & m;
    int k0 = max(0, min(LNZ - 1, k)), k1 = max(0, min(LNZ - 1, k + 1));
    const float *a = &OD[((size_t)k0 * LNY + j0) * LNX], *b = &OD[((size_t)k0 * LNY + j1) * LNX],
                *c = &OD[((size_t)k1 * LNY + j0) * LNX], *d = &OD[((size_t)k1 * LNY + j1) * LNX];
    return mixf(mixf(mixf(a[i0], a[i1], fx), mixf(b[i0], b[i1], fx), fy),
                mixf(mixf(c[i0], c[i1], fx), mixf(d[i0], d[i1], fx), fy), fz);
  }
  // multiple scattering source: interpolated between stored directions
  struct Dir {
    int a, b;
    float w;
    int a2, b2;
    float side;
    int ka;
    float kw;
    float ph;
  };
  Dir prep(V3 d) const {
    Dir r;
    float c = clampf(dot(d, sd), -1, 1);
    float ang = acosf(c) * 180 / M_PI;
    float az = atan2f(d.y, d.x) - saz;
    az -= 2 * M_PI * floorf((az + M_PI) / (2 * M_PI));
    static const float ph6[8] = {0.f, 2.5f, 7, 14, 24, 38, 62, 100};
    int i = 0;
    while (i < 6 && ang > ph6[i + 1]) i++;
    r.w = sat((ang - ph6[i]) / (ph6[i + 1] - ph6[i]));
    r.a = 7 + i;
    r.b = 8 + i;
    r.a2 = 7 - i;
    r.b2 = 6 - i;
    r.side = smooth(-0.45f, 0.45f, az);
    static const float pk[4] = {1, 38, 62, 100};
    int k = 0;
    while (k < 2 && ang > pk[k + 1]) k++;
    r.ka = k;
    r.kw = sat((ang - pk[k]) / (pk[k + 1] - pk[k]));
    r.ph = phase(c);
    return r;
  }
  inline void ms(float x, float y, float z, const Dir& D, float& sun, V3& sk) const {
    float fx = x / MDX - 0.5f, fy = y / MDX - 0.5f, fz = z / MDZ - 0.5f;
    int i = (int)floorf(fx), j = (int)floorf(fy), k = (int)floorf(fz);
    fx -= i;
    fy -= j;
    fz -= k;
    int m = MNX - 1;
    float A0 = 1e-9f, B0 = 1e-9f, A1 = 1e-9f, B1 = 1e-9f;
    sk = V3(0, 0, 0);
    for (int q = 0; q < 8; q++) {
      int ii = (i + (q & 1)) & m, jj = (j + ((q >> 1) & 1)) & m, kk = max(0, min(MNZ - 1, k + (q >> 2)));
      float w = ((q & 1) ? fx : 1 - fx) * ((q & 2) ? fy : 1 - fy) * ((q & 4) ? fz : 1 - fz);
      size_t o0 = ((size_t)kk * MNY + jj) * MNX + ii;
      const float* f = &MS[o0 * 16];
      A0 += w * f[D.a];
      B0 += w * f[D.b];
      A1 += w * f[D.a2];
      B1 += w * f[D.b2];
      const float* g = &MK[o0 * 12];
      float wa = w * (1 - D.kw), wb = w * D.kw;
      const float *ga = g + D.ka * 3, *gb = ga + 3;
      sk.x += wa * ga[0] + wb * gb[0];
      sk.y += wa * ga[1] + wb * gb[1];
      sk.z += wa * ga[2] + wb * gb[2];
    }
    // smooth (geometric) interpolation in angle
    float r0 = A0 * A0 * 0 + expf(logf(A0) * (1 - D.w) + logf(B0) * D.w),
          r1 = expf(logf(A1) * (1 - D.w) + logf(B1) * D.w);
    sun = D.side * r0 + (1 - D.side) * r1;
  }
  V3 skyc(V3 d) const {
    float zen = acosf(clampf(d.z, -1, 1));
    float a = (atan2f(d.y, d.x) - saz) / (2 * M_PI) + 0.5f;
    a -= floorf(a);
    float fx = a * SW - 0.5f, fy = zen / M_PI * SH - 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    fx -= x0;
    fy -= y0;
    int x1 = (x0 + 1 + SW) % SW;
    x0 = (x0 + SW) % SW;
    int y1 = min(SH - 1, y0 + 1);
    y0 = max(0, y0);
    const float *A = &sky[((size_t)y0 * SW + x0) * 3], *B = &sky[((size_t)y0 * SW + x1) * 3],
                *C = &sky[((size_t)y1 * SW + x0) * 3], *E = &sky[((size_t)y1 * SW + x1) * 3];
    V3 r;
    r.x = mixf(mixf(A[0], B[0], fx), mixf(C[0], E[0], fx), fy);
    r.y = mixf(mixf(A[1], B[1], fx), mixf(C[1], E[1], fx), fy);
    r.z = mixf(mixf(A[2], B[2], fx), mixf(C[2], E[2], fx), fy);
    return r;
  }
  struct Res {
    V3 L;                // light the cloud adds
    float T;             // share of the light behind it that gets through
    float depth;         // average distance of the cloud that is seen
    bool below = false;  // the ray left through the bottom of the layer
  };
  // march; o in local coords (z relative to the layer origin)
  struct Lit {
    V3 v;
  };
  inline V3 light(V3 o, V3 d, float hz, float t, const Dir& D) const {
    float x = o.x + d.x * t, y = o.y + d.y * t, z = clampf(o.z + d.z * t + hz * t * t, 0, ZTOP - 1);
    float su;
    V3 sk;
    ms(x, y, z, D, su, sk);
    return Esun * su + sk;
  }
  inline float direct(V3 o, V3 d, float hz, float t, const Dir& D) const {
    return D.ph * expf(-od(o.x + d.x * t, o.y + d.y * t, clampf(o.z + d.z * t + hz * t * t, 0, ZTOP - 1)));
  }
  // antiderivative of the edge ramp f(s)=smoothstep(s/w): lets a segment with linearly varying s be integrated
  // exactly
  static inline float Fs(float s) {
    const float w = 15.f;
    if (s <= 0) return 0;
    float e = s / w;
    if (e < 1) return w * (e * e * e - 0.5f * e * e * e * e);
    return w * 0.5f + (s - w);
  }
  static inline float avgDen(float s0, float s1) {
    float d = s1 - s0;
    if (fabsf(d) < 0.05f) {
      float e = sat(0.5f * (s0 + s1) / 15.f);
      return e * e * (3 - 2 * e);
    }
    return (Fs(s1) - Fs(s0)) / d;
  }
  Res march(V3 o, V3 d, float tmax, float jit, float q = 1.f) const {
    Res r;
    r.L = V3(0, 0, 0);
    r.T = 1;
    r.depth = 0;
    float wsum = 0;
    Dir D = prep(d);
    float hz = (1 - d.z * d.z) / (2 * RE);
    float t = 0;
    float disc;
    if (o.z > ZTOP) {
      float b = d.z, c = o.z - ZTOP;
      disc = b * b - 4 * hz * c;
      if (disc < 0 || b >= 0) return r;
      t = (-b - sqrtf(disc)) / (2 * hz);
      if (hz < 1e-12f) t = -c / b;
    }
    int n = 0;
    float Tc = 1;
    float step = 0;
    bool first = true;
    float ps = 0;
    int bis = 0;
    float tA = -1, tB = -1;
    V3 LA(0, 0, 0), LB(0, 0, 0);
    auto dens = [&](float x, float y, float z, float t, float& s, float& mod, bool full) {
      float da = t < 3600 ? 11.5f * (1 - sat((t - 1200) / 2400)) : 0;
      mod = 1;
      if (!full) {
        mod = t < 320 ? .86f : 1.f;
        return;
      }
      if (da > 0.05f && (s < 30 || t < 260)) {
        float st_ = 2.3f + 0.0048f * t;
        int lod = st_ > 12.f ? 3 : (st_ > 6.2f ? 2 : (st_ > 3.3f ? 1 : 0));
        float n1 = detail(x, y, z, lod);
        s += da * 2.f * (n1 - 0.52f);
        float nf = 1 - sat((t - 120) / 320);
        if (nf > 0) {
          float n2 = detail(x * 0.41f + 37, y * 0.41f + 11, z * 0.55f + 5, 0);
          mod = mixf(1.f, clampf(0.25f + 1.05f * n1 + 0.55f * n2, 0.15f, 1.6f), 0.8f * nf);
        }
      }
    };
    float tp = t, sp = -60, mp = 1;
    if (t == 0) {
      float z = clampf(o.z, 0, ZTOP);
      sp = sfield(o.x, o.y, z, 0);
      dens(o.x, o.y, z, 0, sp, mp, true);
    }
    auto integ = [&](float t0, float s0, float t1, float s1, float z, float mod) -> bool {
      float a = avgDen(s0, s1) * (0.62f + 0.38f * sat(z / 300.f)) * mod;
      if (a < 1e-4f) return false;
      float od_ = SIG0 * a * (t1 - t0), dT = expf(-od_);
      float te = t0, Lg = t1 - t0;
      if (s0 < 0 && s1 > 0) {
        te = t0 + Lg * (-s0) / (s1 - s0);
        Lg = t1 - te;
      } else if (s0 > 0 && s1 < 0)
        Lg *= s0 / (s0 - s1);
      float fr = od_ > .02f ? 1 / od_ - dT / (1 - dT) : 0.5f - od_ * 0.0833f;
      float tm = te + Lg * fr;
      if (tB < tm) {
        float dl = max(15.f * q, 0.022f * tm);
        if (tB >= 0 && tm - tB < dl * 1.5f) {
          tA = tB;
          LA = LB;
        } else {
          tA = tm;
          LA = light(o, d, hz, tm, D);
        }
        tB = tm + dl;
        LB = light(o, d, hz, tB, D);
      }
      float u = sat((tm - tA) / (tB - tA));
      V3 src = LA * (1 - u) + LB * u + Esun * direct(o, d, hz, tm, D);
      float w = Tc * (1 - dT);
      r.L += src * w;
      r.depth += w * tm;
      wsum += w;
      Tc *= dT;
      if (Tc < 0.012f) {
        float k = 1 / (1 - Tc);
        r.L = r.L * k;
        Tc = 0;
        return true;
      }
      return false;
    };
    bool done = false;
    while (t < tmax && n < 900) {
      n++;
      float base = (t < 2500 ? 2.3f + 0.0048f * t : 14.3f + 0.0034f * (t - 2500)) * q;
      step = base * (1 + 1.7f * (1 - Tc));
      if (first) {
        t += jit * step;
        first = false;
        if (t >= tmax) break;
      }
      float z = o.z + d.z * t + hz * t * t;
      if (z > ZTOP + 1) {
        if (sp > 0) {
          if ((done = integ(tp, sp, t, -5, ZTOP, mp))) break;
        }
        if (d.z + 2 * hz * t > 0) break;
        tp = t;
        sp = -60;
        t += max(step, (z - ZTOP) * 0.8f);
        ps = 0;
        bis = 0;
        continue;
      }
      if (z < 0) {
        r.below = true;
        break;
      }
      float x = o.x + d.x * t, y = o.y + d.y * t;
      float s = sfield(x, y, z, t);
      float da = t < 3600 ? 11.5f * (1 - sat((t - 1200) / 2400)) : 0;
      if (s < -da - 0.5f) {
        if (sp > 0) {
          if ((done = integ(tp, sp, t, s, z, mp))) break;
        }
        tp = t;
        sp = s;
        float sk = max(step * (s > -45 ? 0.5f : 1.f), (-s - da) * 0.56f);
        if (bis > 0) {
          sk = ps * 0.5f;
          if (++bis > 4) bis = 0;
        }
        ps = sk;
        t += sk;
        continue;
      }
      if (ps > step * 1.5f && bis < 4) {
        bis++;
        ps *= 0.5f;
        t -= ps;
        continue;
      }
      if (ps > 0) {
        ps = 0;
        bis = 0;
        t += jit * step * 0.7f;
        continue;
      }
      float mod;
      dens(x, y, z, t, s, mod, Tc > .22f);
      if (max(s, sp) > 0)
        if ((done = integ(tp, sp, t, s, z, mod))) break;
      tp = t;
      sp = s;
      mp = mod;
      t += (t > 700 && s < 20) ? step * 0.5f : step;
    }
    if (!done && Tc > 0 && tmax < 1e4f && tp < tmax && t >= tmax) {
      float z = o.z + d.z * tmax;
      if (z > 0 && z < ZTOP) {
        float s = sfield(o.x + d.x * tmax, o.y + d.y * tmax, z, tmax), m;
        dens(o.x + d.x * tmax, o.y + d.y * tmax, z, tmax, s, m, true);
        if (max(s, sp) > 0) integ(tp, sp, tmax, s, z, m);
      }
    }
    r.T = Tc;
    r.depth = wsum > 1e-6f ? r.depth / wsum : tmax;
    return r;
  }
};
