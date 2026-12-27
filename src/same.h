#pragma once
// exp, sin and the like, with the same answer on every computer.
//
// The ones that come with a system can differ in the last digit from one computer to the next. No picture shows that,
// but the raindrops and the photons in the clouds need every digit (rain.cpp explains why). These consist of plain
// arithmetic, which does not differ. They only cover the range of numbers that is needed there, and give what Ubuntu
// 24.04 gives.
//
// exp, log, pow, sin and cos follow Arm's Optimized Routines:
//   Copyright (c) 2017-2021, Arm Limited. MIT License, with the terms in the file LICENSE.
// atan2 and tan follow fdlibm:
//   Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. Developed at SunPro, a Sun Microsystems, Inc.
//   business. Permission to use, copy, modify, and distribute this software is freely granted, provided that this
//   notice is preserved.
// cbrt takes the same steps as the one in the GNU C library.
#include <cmath>
#include <cstdint>
#include <cstring>

namespace same {

template <class To, class From>
static inline To bits(From x) {
  static_assert(sizeof(To) == sizeof(From), "the same number of bits");
  To y;
  memcpy(&y, &x, sizeof(y));
  return y;
}

// a x + b with a single rounding at the end
static inline float muladd(float a, float x, float b) { return std::fma(a, x, b); }

// 2^x. The table holds 2^(i/32), less the part of the exponent that i contributes.
static inline double powerOfTwo(double x, double c0, double c1, double c2, double unit) {
  static const uint64_t table[32] = {0x3ff0000000000000, 0x3fefd9b0d3158574, 0x3fefb5586cf9890f, 0x3fef9301d0125b51,
                                     0x3fef72b83c7d517b, 0x3fef54873168b9aa, 0x3fef387a6e756238, 0x3fef1e9df51fdee1,
                                     0x3fef06fe0a31b715, 0x3feef1a7373aa9cb, 0x3feedea64c123422, 0x3feece086061892d,
                                     0x3feebfdad5362a27, 0x3feeb42b569d4f82, 0x3feeab07dd485429, 0x3feea47eb03a5585,
                                     0x3feea09e667f3bcd, 0x3fee9f75e8ec5f74, 0x3feea11473eb0187, 0x3feea589994cce13,
                                     0x3feeace5422aa0db, 0x3feeb737b0cdc5e5, 0x3feec49182a3f090, 0x3feed503b23e255d,
                                     0x3feee89f995ad3ad, 0x3feeff76f2fb5e47, 0x3fef199bdd85529c, 0x3fef3720dcef9069,
                                     0x3fef5818dcfba487, 0x3fef7c97337b9b5f, 0x3fefa4afa2a490da, 0x3fefd0765b6e4540};
  const double k = std::nearbyint(x / unit), r = x - k * unit;
  const int64_t i = (int64_t)k;
  const double whole = bits<double>(table[i & 31] + ((uint64_t)i << 47));
  return ((c0 * r + c1) * (r * r) + (c2 * r + 1)) * whole;
}

static inline float exp(float x) {
  const double n = 32;
  return (float)powerOfTwo(0x1.71547652b82fep+0 * n * x, 0x1.c6af84b912394p-5 / n / n / n,
                           0x1.ebfce50fac4f3p-3 / n / n, 0x1.62e42ff0c52d6p-1 / n, 1);
}

namespace {
// x = 2^k z, with z between 0.7 and 1.4 and close to 1 / inverse[i]
struct Split {
  int i, k;
  double r;  // z inverse[i] - 1
  explicit Split(float x) {
    static const double inverse[16] = {
        0x1.661ec79f8f3bep+0, 0x1.571ed4aaf883dp+0, 0x1.49539f0f010bp+0,  0x1.3c995b0b80385p+0, 0x1.30d190c8864a5p+0,
        0x1.25e227b0b8eap+0,  0x1.1bb4a4a1a343fp+0, 0x1.12358f08ae5bap+0, 0x1.0953f419900a7p+0, 0x1p+0,
        0x1.e608cfd9a47acp-1, 0x1.ca4b31f026aap-1,  0x1.b2036576afce6p-1, 0x1.9c2d163a1aa2dp-1, 0x1.886e6037841edp-1,
        0x1.767dcf5534862p-1};
    const uint32_t ix = bits<uint32_t>(x), above = ix - 0x3f330000;
    i = (above >> 19) & 15;
    k = (int32_t)above >> 23;
    r = bits<float>(ix - (above & 0xff800000)) * inverse[i] - 1;
  }
};
}  // namespace

static inline float log(float x) {
  static const double table[16] = {-0x1.57bf7808caadep-2, -0x1.2bef0a7c06ddbp-2,
                                   -0x1.01eae7f513a67p-2, -0x1.b31d8a68224e9p-3,
                                   -0x1.6574f0ac07758p-3, -0x1.1aa2bc79c81p-3,
                                   -0x1.a4e76ce8c0e5ep-4, -0x1.1973c5a611cccp-4,
                                   -0x1.252f438e10c1ep-5, 0x0p+0,
                                   0x1.aa5aa5df25984p-5,  0x1.c5e53aa362eb4p-4,
                                   0x1.526e57720db08p-3,  0x1.bc2860d22477p-3,
                                   0x1.1058bc8a07ee1p-2,  0x1.4043057b6ee09p-2};
  const Split s(x);
  const double r = s.r, r2 = r * r, start = table[s.i] + s.k * 0x1.62e42fefa39efp-1;
  return (float)((-0x1.00ea348b88334p-2 * r2 + (0x1.5575b0be00b6ap-2 * r + -0x1.ffffef20a4123p-2)) * r2 +
                 (start + r));
}

static inline float pow(float x, float y) {
  static const double table[16] = {-0x1.efec65b963019p-2, -0x1.b0b6832d4fca4p-2,
                                   -0x1.7418b0a1fb77bp-2, -0x1.39de91a6dcf7bp-2,
                                   -0x1.01d9bf3f2b631p-2, -0x1.97c1d1b3b7afp-3,
                                   -0x1.2f9e393af3c9fp-3, -0x1.960cbbf788d5cp-4,
                                   -0x1.a6f9db6475fcep-5, 0x0p+0,
                                   0x1.338ca9f24f53dp-4,  0x1.476a9543891bap-3,
                                   0x1.e840b4ac4e4d2p-3,  0x1.40645f0c6651cp-2,
                                   0x1.88e9c2c1b9ff8p-2,  0x1.ce0a44eb17bccp-2};
  if (x == 0) return 0;
  const Split s(x);
  const double r = s.r, r2 = r * r;
  const double high = 0x1.27616c9496e0bp-2 * r + -0x1.71969a075c67ap-2;
  const double middle = 0x1.ec70a6ca7baddp-2 * r + -0x1.7154748bef6c8p-1;
  const double low = 0x1.71547652ab82bp0 * r + (table[s.i] + s.k);
  return (float)powerOfTwo(y * (high * (r2 * r2) + (middle * r2 + low)), 0x1.c6af84b912394p-5, 0x1.ebfce50fac4f3p-3,
                           0x1.62e42ff0c52d6p-1, 1 / 32.);
}

// the sine of an angle that is this many quarter turns further
static inline float wave(float angle, int quarters) {
  const int n = ((int32_t)(angle * 0x1.45F306DC9C883p+23) + 0x800000) >> 24;
  double x = angle - n * 0x1.921FB54442D18p0;
  const double x2 = x * x, x4 = x2 * x2;
  const int quarter = (n + quarters) & 3;
  if (quarter & 1) {
    const double y = (1 + x2 * -0x1.ffffffd0c621cp-2) + x4 * 0x1.55553e1068f19p-5 +
                     x4 * x2 * (-0x1.6c087e89a359dp-10 + x2 * 0x1.99343027bf8c3p-16);
    return (float)(quarter == 1 ? y : -y);
  }
  if (quarter == 2) x = -x;
  const double x3 = x * x2;
  return (float)(x + x3 * -0x1.555545995a603p-3 + x3 * x2 * (0x1.1107605230bc4p-7 + x2 * -0x1.994eb3774cf24p-13));
}
static inline float sin(float angle) { return wave(angle, 0); }
static inline float cos(float angle) { return wave(angle, 1); }

// for angles below 0.67
static inline float tan(float x) {
  const float z = x * x, w = z * z, s = z * x;
  const float odd =
      1.3333334029e-01f +
      w * (2.1869488060e-02f +
           w * (3.5920790397e-03f + w * (5.8804126456e-04f + w * (7.8179444245e-05f + w * -1.8558637748e-05f))));
  const float even =
      z * (5.3968254477e-02f +
           w * (8.8632395491e-03f +
                w * (1.4562094584e-03f + w * (2.4646313977e-04f + w * (7.1407252108e-05f + w * 2.5907305826e-05f)))));
  float r = z * (s * (odd + even));
  r += 3.3333334327e-01f * s;
  return x + r;
}

// for x >= 0
static inline float atan2(float y, float x) {
  float t = std::fabs(y / x), high = 0, low = 0;
  if (!(t < 0x1p25f)) return y < 0 ? -1.5707963705f : 1.5707963705f;
  if (t >= 2.4375f) {
    t = -1 / t;
    high = 1.5707962513f, low = 7.5497894159e-08f;
  } else if (t >= 1.1875f) {
    t = (t - 1.5f) / (1 + 1.5f * t);
    high = 9.8279368877e-01f, low = 3.4473217170e-08f;
  } else if (t >= .6875f) {
    t = (t - 1) / (t + 1);
    high = 7.8539812565e-01f, low = 3.7748947079e-08f;
  } else if (t >= .4375f) {
    t = (2 * t - 1) / (2 + t);
    high = 4.6364760399e-01f, low = 5.0121582440e-09f;
  }
  const float z = t * t, w = z * z;
  const float odd =
      z * (3.3333334327e-01f +
           w * (1.4285714924e-01f +
                w * (9.0908870101e-02f + w * (6.6610731184e-02f + w * (4.9768779427e-02f + w * 1.6285819933e-02f)))));
  const float even =
      w * (-2.0000000298e-01f +
           w * (-1.1111110449e-01f + w * (-7.6918758452e-02f + w * (-5.8335702866e-02f + w * -3.6531571299e-02f))));
  const float angle = high == 0 ? t - t * (odd + even) : high - ((t * (odd + even) - low) - t);
  return y < 0 ? -angle : angle;
}

// for x > 0: a parabola comes within a third of a percent, and one step of Halley's method does the rest
static inline float cbrt(float x) {
  static const double third[5] = {1 / 1.5874010519681994748, 1 / 1.2599210498948731648, 1, 1.2599210498948731648,
                                  1.5874010519681994748};
  int e;
  const float m = std::frexp(x, &e);
  const float y = 0.492659620528969547 + (0.697570460207922770 - 0.191502161678719066 * m) * m;
  const float y3 = y * y * y;
  const float root = y * (y3 + 2.0 * m) / (2.0 * y3 + m) * third[2 + e % 3];
  return std::ldexp(root, e / 3);
}

// 1 / sqrt(x). The processor that made the film guesses it from the first digits of x, and one step of Newton's
// method improves on that. The last digit then still depends on the guess, so this makes the same one.
static inline float inverseSqrt(float x) {
  int e;
  const float middle = bits<float>((bits<uint32_t>(x) & 0xffffe000) | 0x1000);
  const double exact = std::frexp(1 / std::sqrt((double)middle), &e);
  const float guess = (float)std::ldexp(std::nearbyint(exact * 8192), e - 13);
  return muladd(guess * x, guess, -3) * (guess * -.5f);
}

static inline float hypot(float x, float y) { return (float)std::sqrt((double)x * x + (double)y * y); }

}  // namespace same
