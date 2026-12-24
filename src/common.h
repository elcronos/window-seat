#pragma once
// Small maths toolkit: vectors, noise, random numbers, files.
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <cstring>
#include <omp.h>
#include <sys/time.h>
using std::max;
using std::min;
using std::string;
using std::vector;
static inline double now() {
  timeval t;
  gettimeofday(&t, 0);
  return t.tv_sec + t.tv_usec * 1e-6;
}
static inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float sat(float x) { return clampf(x, 0.f, 1.f); }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float smooth(float a, float b, float x) {
  float t = sat((x - a) / (b - a));
  return t * t * (3 - 2 * t);
}
struct V3 {
  float x, y, z;
  V3() {}
  V3(float a, float b, float c) : x(a), y(b), z(c) {}
  V3 operator+(V3 o) const { return V3(x + o.x, y + o.y, z + o.z); }
  V3 operator-(V3 o) const { return V3(x - o.x, y - o.y, z - o.z); }
  V3 operator*(float s) const { return V3(x * s, y * s, z * s); }
  V3 operator*(V3 o) const { return V3(x * o.x, y * o.y, z * o.z); }
  V3& operator+=(V3 o) {
    x += o.x;
    y += o.y;
    z += o.z;
    return *this;
  }
};
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float len(V3 a) { return sqrtf(dot(a, a)); }
static inline V3 norm(V3 a) { return a * (1.f / len(a)); }
static inline uint32_t hash3(int x, int y, int z, uint32_t s) {
  uint32_t h = s * 0x9E3779B1u;
  h ^= (uint32_t)x * 0x85EBCA77u;
  h = (h << 13) | (h >> 19);
  h *= 0xC2B2AE3Du;
  h ^= (uint32_t)y * 0x27D4EB2Fu;
  h = (h << 13) | (h >> 19);
  h *= 0x165667B1u;
  h ^= (uint32_t)z * 0x9E3779B1u;
  h = (h << 13) | (h >> 19);
  h *= 0x85EBCA77u;
  h ^= h >> 15;
  h *= 0xC2B2AE3Du;
  h ^= h >> 13;
  return h;
}
static inline float h01(uint32_t h) { return (h >> 8) * (1.f / 16777216.f); }
static inline int wrapi(int a, int n) {
  a %= n;
  return a < 0 ? a + n : a;
}
struct Rng {
  uint64_t s;
  Rng(uint64_t a = 1) {
    s = a * 0x9E3779B97F4A7C15ull + 0x1234567;
    for (int i = 0; i < 4; i++) next();
  }
  uint32_t next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (uint32_t)(s >> 20);
  }
  float f() { return (next() >> 8) * (1.f / 16777216.f); }
};
// Periodic gradient noise, period in cells (px,py), z unwrapped ; returns ~[-1,1]
static inline float gradn(uint32_t h, float x, float y, float z) {
  int g = h & 15;
  float u = g < 8 ? x : y;
  float v = g < 4 ? y : (g == 12 || g == 14 ? x : z);
  return ((g & 1) ? -u : u) + ((g & 2) ? -v : v);
}
static inline float fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
static inline float perlin(float x, float y, float z, int px, int py, uint32_t s) {
  int xi = (int)floorf(x), yi = (int)floorf(y), zi = (int)floorf(z);
  float fx = x - xi, fy = y - yi, fz = z - zi;
  float u = fade(fx), v = fade(fy), w = fade(fz);
  int x0 = wrapi(xi, px), x1 = wrapi(xi + 1, px), y0 = wrapi(yi, py), y1 = wrapi(yi + 1, py);
  float a = gradn(hash3(x0, y0, zi, s), fx, fy, fz), b = gradn(hash3(x1, y0, zi, s), fx - 1, fy, fz),
        c = gradn(hash3(x0, y1, zi, s), fx, fy - 1, fz), d = gradn(hash3(x1, y1, zi, s), fx - 1, fy - 1, fz);
  float e = gradn(hash3(x0, y0, zi + 1, s), fx, fy, fz - 1), f = gradn(hash3(x1, y0, zi + 1, s), fx - 1, fy, fz - 1),
        g = gradn(hash3(x0, y1, zi + 1, s), fx, fy - 1, fz - 1),
        h = gradn(hash3(x1, y1, zi + 1, s), fx - 1, fy - 1, fz - 1);
  float ab = mixf(a, b, u), cd = mixf(c, d, u), ef = mixf(e, f, u), gh = mixf(g, h, u);
  return mixf(mixf(ab, cd, v), mixf(ef, gh, v), w);
}
// Periodic cellular noise: returns 1-F1 (rounded bumps, 1 at feature points)
static inline float worley(float x, float y, float z, int px, int py, uint32_t s) {
  int xi = (int)floorf(x), yi = (int)floorf(y), zi = (int)floorf(z);
  float fx = x - xi, fy = y - yi, fz = z - zi;
  float best = 9;
  for (int k = -1; k <= 1; k++)
    for (int j = -1; j <= 1; j++)
      for (int i = -1; i <= 1; i++) {
        uint32_t h = hash3(wrapi(xi + i, px), wrapi(yi + j, py), zi + k, s);
        float ox = i + (h & 1023) / 1023.f - fx, oy = j + ((h >> 10) & 1023) / 1023.f - fy,
              oz = k + ((h >> 20) & 1023) / 1023.f - fz;
        float d = ox * ox + oy * oy + oz * oz;
        if (d < best) best = d;
      }
  return 1.f - sqrtf(best);
}
static inline float worley2(float x, float y, int px, int py, uint32_t s) {
  int xi = (int)floorf(x), yi = (int)floorf(y);
  float fx = x - xi, fy = y - yi;
  float best = 9;
  for (int j = -1; j <= 1; j++)
    for (int i = -1; i <= 1; i++) {
      uint32_t h = hash3(wrapi(xi + i, px), wrapi(yi + j, py), 7, s);
      float ox = i + (h & 65535) / 65535.f - fx, oy = j + (h >> 16) / 65535.f - fy;
      float d = ox * ox + oy * oy;
      if (d < best) best = d;
    }
  return 1.f - sqrtf(best);
}
// ---- files: everything generated lives under work/, or wherever WINDOW_SEAT_WORK points ----
static inline string work(const string& name) {
  const char* dir = getenv("WINDOW_SEAT_WORK");
  return string(dir ? dir : "work") + "/" + name;
}
[[noreturn]] static inline void die(const string& file) {
  fprintf(stderr, "cannot read %s: run ./render.sh to build it\n", file.c_str());
  exit(1);
}
static inline void savebin(const string& path, const void* p, size_t n) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f || fwrite(p, 1, n, f) != n) {
    perror(path.c_str());
    exit(1);
  }
  fclose(f);
}
static inline bool loadbin(const string& path, void* p, size_t n) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  size_t r = fread(p, 1, n, f);
  fclose(f);
  return r == n;
}
