#pragma once
// The cloud deck lives in a periodic box, 8.2 km square and 504 m tall.
#include "../common.h"

// voxel field
static const int NX = 1024, NY = 1024, NZ = 84;
static const float DX = 8.f, DZ = 6.f, LX = NX * DX;
static const float SCL = 64.f;
static const float ZTOP = NZ * DZ;
// lighting grid
static const int LNX = 512, LNY = 512, LZF = 1, LNZ = NZ / LZF;
static const float LDX = 16.f, LDZ = DZ * LZF;
// multiple-scattering grid
static const int MNX = 256, MNY = 256, MNZ = 42;
static const float MDX = 32.f, MDZ = 12.f;
static const float SIG0 = 0.045f;  // extinction per metre inside dense cloud
// density 0..1 from signed field; edges soft
static inline float densFromS(float s, float z) {
  if (s <= 0) return 0;
  float e = s * (1.f / 15.f);
  if (e > 1) e = 1;
  e = e * e * (3 - 2 * e);
  return e * (0.62f + 0.38f * sat(z / 300.f));
}

// the evening: sun 4 degrees up, just ahead of the left wing, and the light it delivers after its trip through the
// air
static const float SUN_ELEVATION = 4, SUN_AZIMUTH = 89;
static const V3 SUNLIGHT(84.1f, 47.2f, 14.57f);
