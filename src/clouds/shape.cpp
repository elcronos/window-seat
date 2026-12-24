// Grows the cloud deck: for every voxel, roughly how many metres it is inside (+) or outside (-) a cloud.
//
// A slowly rolling top, cut into cauliflower cells of three sizes, then billows of five sizes carved out of its
// surface. Writes work/clouds/field.bin, and density.bin at half resolution for the lighting.
#include "grid.h"

int main() {
  double t0 = now();
  size_t N3 = (size_t)NX * NY * NZ;
  vector<int16_t> S(N3);
  // 2D fields
  vector<float> H(NX * NY), T(NX * NY);  // top height, texture amount
#pragma omp parallel for schedule(dynamic, 8)
  for (int j = 0; j < NY; j++)
    for (int i = 0; i < NX; i++) {
      float x = i * DX, y = j * DX;
      auto P = [&](float wl, uint32_t s, float ox = 0, float oy = 0) {
        int p = (int)roundf(LX / wl);
        float w = LX / p;
        return perlin((x + ox) / w, (y + oy) / w, 0.37f, p, p, s);
      };
      auto W = [&](float wl, uint32_t s, float ox, float oy) {
        int p = (int)roundf(LX / wl);
        float w = LX / p;
        return worley2((x + ox) / w, (y + oy) / w, p, p, s);
      };
      float wx = 170 * P(1100, 11) + 60 * P(420, 12) + 22 * P(170, 13),
            wy = 170 * P(1100, 21) + 60 * P(420, 22) + 22 * P(170, 23);
      float low = P(4096, 31) * 0.6f + P(2048, 32) * 0.55f + P(1024, 33) * 0.28f;
      float c1 = W(1025, 41, wx, wy), c2 = W(480, 42, wx * 0.8f, wy * 0.8f), c3 = W(215, 43, wx * 0.6f, wy * 0.6f);
      float conv = smooth(-0.35f, 0.35f, P(2730, 51) + 0.45f * P(1365, 52));  // convective vs smooth regions
      float h = 300 + 105 * low +
                (0.55f + 0.6f * conv) * (95 * (c1 - 0.45f) + 62 * (c2 - 0.45f) * sat(c1 * 1.6f) + 34 * (c3 - 0.45f));
      H[j * NX + i] = h;
      T[j * NX + i] = conv;
    }
  float hmn = 1e9, hmx = -1e9, hs = 0;
  for (float h : H) {
    hmn = min(hmn, h);
    hmx = max(hmx, h);
    hs += h;
  }
  printf("H min %.1f max %.1f mean %.1f\n", hmn, hmx, hs / H.size());
#pragma omp parallel for schedule(dynamic, 1)
  for (int k = 0; k < NZ; k++) {
    float z = k * DZ;
    for (int j = 0; j < NY; j++)
      for (int i = 0; i < NX; i++) {
        float x = i * DX, y = j * DX;
        float h = H[j * NX + i], cv = T[j * NX + i];
        float s = h - z;
        if (fabsf(s) < 150) {
          auto W3 = [&](float wl, uint32_t sd, float ox, float oy, float oz) {
            int p = (int)roundf(LX / wl);
            float w = LX / p;
            return worley((x + ox) / w, (y + oy) / w, (z + oz) / w, p, p, sd);
          };
          auto P3 = [&](float wl, uint32_t sd) {
            int p = (int)roundf(LX / wl);
            float w = LX / p;
            return perlin(x / w, y / w, z / w, p, p, sd);
          };
          float qx = 16 * P3(130, 61), qy = 16 * P3(130, 62), qz = 12 * P3(130, 63);
          float n1 = W3(178, 71, qx, qy, qz) - 0.38f, n2 = W3(82, 72, qx, qy, qz) - 0.38f,
                n3 = W3(40, 73, qx * 0.7f, qy * 0.7f, qz * 0.7f) - 0.38f, n4 = P3(26, 74),
                n5 = W3(23.5f, 75, qx * 0.5f, qy * 0.5f, qz * 0.5f) - 0.38f;
          float a = 0.5f + 0.95f * cv;
          s += a * (70 * n1 + 42 * n2 + 24 * n3 + 12 * n5) + 4.f * n4;
        }
        // base of the layer
        float b = z - (34 + 30 * perlin(x / 512, y / 512, 0.1f, 16, 16, 81) +
                       14 * perlin(x / 128, y / 128, z / 90, 64, 64, 82));
        s = min(s, b);
        S[((size_t)k * NY + j) * NX + i] = (int16_t)clampf(s * SCL, -32000, 32000);
      }
  }
  savebin(work("clouds/field.bin"), S.data(), N3 * 2);
  // sigma volume at half res for lighting
  vector<uint8_t> D((size_t)LNX * LNY * LNZ);
#pragma omp parallel for
  for (int k = 0; k < LNZ; k++)
    for (int j = 0; j < LNY; j++)
      for (int i = 0; i < LNX; i++) {
        float a = 0;
        for (int q = 0; q < 8; q++) {
          int ii = min(i * 2 + (q & 1), NX - 1), jj = min(j * 2 + ((q >> 1) & 1), NY - 1),
              kk = min(k * LZF + (q >> 2) * (LZF - 1), NZ - 1);
          a += densFromS(S[((size_t)kk * NY + jj) * NX + ii] / (float)SCL, (kk * DZ));
        }
        D[((size_t)k * LNY + j) * LNX + i] = (uint8_t)(255 * sat(a / 8));
      }
  savebin(work("clouds/density.bin"), D.data(), D.size());
  printf("clouds grown in %.0f s\n", now() - t0);
}
