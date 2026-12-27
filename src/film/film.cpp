// The film camera. Every frame is put together in the order light travels:
//
//   airfield or cloud deck > spray > wing > lens blur > rain on the pane > window and cabin > lens > sensor
//
// Usage, from the root of the repository:
//   film <scale> still <name%04d.ppm> <frame> [frame ...]   single frames
//   film <scale> segments <folder> <name>                   the film as <name>-0000.mp4, <name>-0060.mp4, ...
//   film <scale> meter                                      light readings, for exposure.py
//   film 1 water <first> <end>                              raindrops as numbers, for viewport.py
// Scale 1 is 3840 x 2160.
#include <unistd.h>

#include "image.h"
#include "spray.h"
#include "water.h"
#include "window.h"
#include "wing.h"

static const V3 HAZE_COLOR(.70f, .775f, .86f);
static const float OVERCAST = .86f;                   // brightness of the rainy afternoon
static const V3 SPRAY(.90f, .945f, .99f);             // water in the air, under a white sky
static const V3 BELOW(.20f, .22f, .24f);              // the rainy country under the cloud, seen through its base
static const float FLIGHT_X = 3766, FLIGHT_Y = 7223;  // where the flight path crosses the cloud deck
static const V3 STROBE_AT(-1.52f, 16.32f, .86f);      // wing-tip strobe, cabin frame, wing at its reference flex
static const float WING_FLEX = .62f;

static inline float luma(V3 c) { return .3f * c.x + .6f * c.y + .1f * c.z; }

// ---- display transform: one row of pixels ----
struct Development {
  float exposure, red, green, blue;  // brightness and white balance
  float contrast, grain;
};
static inline float filmic(float x) {
  x = x > 0 ? x : 0;
  return (x * (2.51f * x + .03f)) / (x * (2.43f * x + .59f) + .14f);
}
static inline float srgb(float x) {
  x = x < 0 ? 0 : x > 1 ? 1 : x;
  const float curve = 1.055f * powf(x, 1 / 2.4f) - .055f;
  return x <= .0031308f ? 12.92f * x : curve;
}
static inline float punch(float x, float amount) { return x + (x * x * (3 - 2 * x) - x) * amount; }
static inline uint8_t level(float x) { return (uint8_t)(int)(x < 0 ? 0 : x > 255 ? 255 : x); }

// light: linear colour. around: brightness of the surroundings, in stops. noise: five rows of random numbers.
// Plain numbers and no branches, so that the compiler can work on sixteen pixels at a time.
static void developRow(const float* __restrict light, const float* __restrict around, const float* __restrict noise,
                       uint8_t* __restrict out, int W, float ry, Development d) {
#pragma omp simd
  for (int x = 0; x < W; x++) {
    const float rx = (x + .5f) / W - .5f;
    float a = around[x];
    a = a < -7 ? -7 : a > 5 ? 5 : a;
    const float k = d.exposure * powf(2.f, -.17f * (a + 1.6f)) * (1 - .42f * (rx * rx + ry * ry));  // with a vignette
    float r = light[x * 3] * d.red * k, g = light[x * 3 + 1] * d.green * k, b = light[x * 3 + 2] * d.blue * k;
    float l = .2126f * r + .7152f * g + .0722f * b, h = (l - .8f) / 5.2f;
    h = h < 0 ? 0 : h > 1 ? 1 : h;
    h = h * h * (3 - 2 * h) * .35f;  // highlights lose colour, as they do on a sensor
    r += (l - r) * h;
    g += (l - g) * h;
    b += (l - b) * h;
    const float R = filmic(r * .96f + g * .03f + b * .01f), G = filmic(r * .02f + g * .96f + b * .02f),
                B = filmic(r * .01f + g * .04f + b * .95f);
    l = .2126f * R + .7152f * G + .0722f * B;
    r = punch(srgb(l + (R - l) * 1.05f), d.contrast);
    g = punch(srgb(l + (G - l) * 1.05f), d.contrast);
    b = punch(srgb(l + (B - l) * 1.05f), d.contrast);
    l = .3f * r + .6f * g + .1f * b;
    const float dark = l < .04f ? l * 25 : 1, amount = d.grain * (.55f + 1.1f * (1 - l) * dark);
    const float even = noise[x] * amount * 1.9f, tint = noise[W + x] * amount * .55f;
    out[x * 3] = level(255 * (r + even + tint) + noise[2 * W + x]);
    out[x * 3 + 1] = level(255 * (g + even - tint * .3f) + noise[3 * W + x]);
    out[x * 3 + 2] = level(255 * (b + even - tint * 1.1f) + noise[4 * W + x]);
  }
}

// ---- the half-dome in front of the window, which is what a raindrop sees ----
struct Dome {
  static const int N = 256;
  vector<V3> m = vector<V3>(N * N, V3(0, 0, 0));

  static void locate(V3 d, float& x, float& y) {
    float s = sqrtf(d.x * d.x + d.z * d.z) + 1e-9f;
    float r = min(atan2f(s, d.y) / (float)(M_PI / 2), .985f) * .5f * N;
    x = N * .5f + d.x / s * r;
    y = N * .5f - d.z / s * r;
  }
  V3 operator()(V3 d) const {
    float x, y;
    locate(d, x, y);
    x -= .5f;
    y -= .5f;
    int xi = max(0, min(N - 2, (int)floorf(x))), yi = max(0, min(N - 2, (int)floorf(y)));
    float fx = x - floorf(x), fy = y - floorf(y);
    const V3* p = &m[yi * N + xi];
    return (p[0] * (1 - fx) + p[1] * fx) * (1 - fy) + (p[N] * (1 - fx) + p[N + 1] * fx) * fy;
  }
};

struct Plate {  // a small image rendered by Blender: half floats, three channels, no header
  int W = 0, H = 0;
  vector<V3> d;
  bool load(const string& path, float aspect) {  // the size follows from the length of the file and its aspect
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    size_t n = ftell(f) / 6;
    rewind(f);
    vector<_Float16> t(n * 3);
    bool ok = n > 0 && fread(t.data(), 6, n, f) == n;
    fclose(f);
    if (!ok) return false;
    W = (int)lroundf(sqrtf(n * aspect));
    H = n / W;
    d.resize(n);
    for (size_t i = 0; i < n; i++) d[i] = V3(t[i * 3], t[i * 3 + 1], t[i * 3 + 2]);
    return true;
  }
  V3 at(float u, float v) const {
    float x = u * W - .5f, y = v * H - .5f;
    int a = max(0, min(W - 2, (int)floorf(x))), b = max(0, min(H - 2, (int)floorf(y)));
    float f = sat(x - a), g = sat(y - b);
    const V3* p = &d[(size_t)b * W + a];
    return (p[0] * (1 - f) + p[1] * f) * (1 - g) + (p[W] * (1 - f) + p[W + 1] * f) * g;
  }
};

struct Lamp {
  V3 at, color;
  float power, glint, vx, vy, period, duty, phase, beam;
  V3 where(float t) const { return V3(at.x + vx * t, at.y + vy * t, at.z); }
  bool on(float t) const { return period <= 0 || fmodf(t + phase, period) < duty * period; }
};

// Everything about one frame while it is being made.
struct Shot {
  int i, W, H;
  float time, clock, focus, inCloud, haze, murk, height, flex, strobe;
  bool airfield, cloud;  // which worlds are visible; both, briefly, at the cloud base
  float neutral;         // inside the cloud the phone's white balance hides the blue
  Camera cam;
  Axes air;
  Spray spray;
  V3 eye, sun;       // position in the cloud deck; direction of the sun in the cabin frame
  float sunThrough;  // how much of the sun reaches the wing
  V3 sunlight, skylight;
  Image wing, window, picture, water;
  // The view outside, as different water sees it: with every lamp as a point, for drops; with its lamps spread out a
  // little, for the thin tracks, where a point would break up into dots; and without lamps, for what moves too fast.
  Dome dome, glow, soft;
  V3 outside, cabin;  // average light from the window, and light in the cabin
  float farBlur;      // blur radius of the wing and everything beyond, pixels
  float sunX, sunY, sunOnLens;

  float blur(float dioptres) const { return .5f * APERTURE * fabsf(focus - dioptres) * cam.fl; }
};

struct Film {
  Clouds clouds;
  Timeline T;
  Rain rain;
  Surround surround;
  Wing wing;
  vector<float> noise, exposure, white, wingAlpha;
  vector<V3> wingOvercast, wingSky, wingSun;  // the wing as the raindrops see it
  vector<Lamp> lamps;
  Image dirt;
  float scale = 1;
  int W, H;
  int clockZero = 0;  // frame at which the cloud act's clock reads 0
  bool metering = false;
  float reading = 0;
  V3 readingColor;

  void load(float s) {
    scale = s;
    W = (int)roundf(3840 * scale);
    H = (int)roundf(2160 * scale);
    T.load();
    clockZero = T.frameAtClock(0);
    clouds.load();
    wing.load(scale);
    rain.init(T);
    noise.resize(128 * 128);
    if (!loadbin(work("noise.f32"), noise.data(), noise.size() * 4)) die(work("noise.f32"));
    auto dome = [&](const char* name, vector<V3>& to, vector<float>* alpha) {
      vector<float> t(Dome::N * Dome::N * 4);
      if (!loadbin(work(name), t.data(), t.size() * 4)) die(work(name));
      to.resize(t.size() / 4);
      if (alpha) alpha->resize(to.size());
      for (size_t i = 0; i < to.size(); i++) {
        to[i] = V3(t[i * 4], t[i * 4 + 1], t[i * 4 + 2]);
        if (alpha) (*alpha)[i] = t[i * 4 + 3];
      }
    };
    dome("wing/dome_overcast.f32", wingOvercast, &wingAlpha);
    dome("wing/dome_sky.f32", wingSky, nullptr);
    dome("wing/dome_sun.f32", wingSun, nullptr);
    if (FILE* f = fopen(work("lamps.f32").c_str(), "rb")) {
      float v[14];
      while (fread(v, 4, 14, f) == 14)
        lamps.push_back(
            {V3(v[0], v[1], v[2]), V3(v[3], v[4], v[5]), v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13]});
      fclose(f);
    }
    exposure.resize(T.frames);
    if (!loadbin(work("exposure.f32"), exposure.data(), exposure.size() * 4)) exposure.clear();
    white.resize(T.frames * 3);
    if (!loadbin(work("white.f32"), white.data(), white.size() * 4)) white.clear();
    makeDirt();
  }

  // smudges and dried water marks on the inner pane: 280 x 360 mm at 4 pixels per mm
  void makeDirt() {
    dirt.init(1120, 1440, 1);
#pragma omp parallel for
    for (int y = 0; y < 1440; y++)
      for (int x = 0; x < 1120; x++) {
        float u = x * .25f, v = y * .25f;
        float a = .5f + .5f * n2(u / 60, v / 60, 201) + .3f * n2(u / 22, v / 22, 202);
        float wipe = n2(u / 3.5f + .35f * v / 9, v / 42 - .12f * u / 9, 203) * .5f +
                     n2((u * .8f + v * .6f) / 2.2f, (u * -.6f + v * .8f) / 55, 204) * .5f;
        dirt.at(x, y)[0] = sat(a - .35f) * (.55f + .8f * sat(wipe + .35f));
      }
    Rng r(5);
    for (int k = 0; k < 520; k++) {
      float u = r.f() * 1120, v = r.f() * 1440, q = .6f + 6.6f * r.f() * r.f() * r.f(), am = .25f + .6f * r.f();
      for (int y = max(0, (int)(v - q - 1)); y < min(1440.f, v + q + 2); y++)
        for (int x = max(0, (int)(u - q - 1)); x < min(1120.f, u + q + 2); x++)
          dirt.at(x, y)[0] += am * sat(q - hypotf(x - u, y - v) + .5f);
    }
  }

  // ---- looking into the cloud deck ----
  struct Look {
    V3 L;
    float T, d;
  };
  V3 neutralise(V3 L, float k) const {
    if (k <= 0) return L;
    return L * (1 - k) + V3(.920f, 1.018f, 1.130f) * (luma(L) * k);
  }
  V3 skyBehind(V3 d) const { return clouds.skyc(d.z < .002f ? norm(V3(d.x, d.y, .002f)) : d); }
  Look look(V3 from, V3 d, float jitter, float neutral) const {
    auto R = clouds.march(from, d, 100000, jitter);
    // air between here and the cloud: dims it, and adds the colour of the horizon
    V3 horizon = clouds.skyc(norm(V3(d.x, d.y, .012f)));
    V3 clear(expf(-6e-6f * R.depth), expf(-1.05e-5f * R.depth), expf(-2.0e-5f * R.depth));
    V3 L = R.L * clear + horizon * (V3(1, 1, 1) - clear) * (1 - R.T);
    Look p;
    p.L = neutralise(L + (R.below ? BELOW : skyBehind(d)) * R.T, neutral);
    p.T = R.T;
    p.d = R.T > .5f ? 1e5f : R.depth;
    return p;
  }
  float jitterAt(int i, int x, int y) const {  // blue noise, different on every frame
    i -= clockZero;
    float v = noise[((y + i * 37) & 127) * 128 + ((x + i * 71) & 127)] + i * .618034f;
    return v - floorf(v);
  }

  // ---- 1. set the scene ----
  void begin(Shot& s, int i) const {
    s.i = i;
    s.W = W;
    s.H = H;
    s.time = i / (float)FPS;
    s.clock = T.at(i, CLOCK);
    s.focus = T.at(i, FOCUS);
    s.inCloud = T.at(i, IN_CLOUD);
    s.haze = T.at(i, HAZE);
    s.murk = T.at(i, MURK);
    s.height = T.at(i, HEIGHT);
    s.flex = T.at(i, FLEX);
    s.strobe = T.at(i, STROBE);
    s.airfield = s.inCloud < 1;
    s.cloud = s.inCloud > 0;
    s.neutral = .92f * (1 - smooth(11.3f, 13.2f, s.clock));
    s.cam = cameraAt(T, i, W, H);
    s.cam.fl *= 1 + .0065f * s.focus;  // the picture breathes a little as the lens focuses
    s.air = attitude(T.at(i, PITCH), T.at(i, ROLL), T.at(i, HEADING));
    s.eye = V3(FLIGHT_X + T.at(i, CLOUD_X), FLIGHT_Y + T.at(i, CLOUD_Y), T.at(i, CLOUD_Z)) + s.air.toWorld(s.cam.p);
    s.sun = s.air.toCabin(clouds.sd);
    s.farBlur = s.focus < .2f ? 0 : s.blur(1 / 9.f);
    s.sunThrough = 0;
    s.skylight = V3(0, 0, 0);
    if (s.airfield) s.spray.set(T, s.time);
    if (s.cloud) {
      for (int k = 0; k < 6; k++) {
        V3 q = s.eye + s.air.toWorld(V3(0, 2.4f * k, -.8f));
        s.sunThrough += clouds.march(q, clouds.sd, 60000, .2f + .1f * k).T / 6;
      }
      for (int k = 0; k < 40; k++) {
        float z = 1 - 2 * (k + .5f) / 40, r = sqrtf(1 - z * z), a = 2.39996f * k;
        s.skylight += look(s.eye, V3(r * cosf(a), r * sinf(a), z), .5f, s.neutral).L * (1.f / 40);
      }
    }
    s.sunlight = SUNLIGHT * (s.sunThrough * s.inCloud);
  }

  // thicker or thinner cloud over the same distance: T is the share of light that gets through, L what the cloud adds
  static void thicken(V3& L, float& T, float by) {
    if (by == 1) return;
    float t = powf(T, by);
    L = L * ((1 - t) / max(1e-4f, 1 - T));
    T = t;
  }

  // ---- 2. the wing: mix its light passes, bend it to this frame, put air in front of it ----
  void drawWing(Shot& s) const {
    const Warp warp = wing.fit(s.cam, s.flex);
    vector<Wing::Layer> mix;
    if (s.airfield) {
      float damp = smooth(200.f, 420.f, s.height);  // light flattens out as the cloud base comes down to meet us
      wing.add(mix, "overcast", V3(1, 1, 1) * (OVERCAST * (1 - s.inCloud) * (1 - damp)));
      wing.add(mix, "fog", HAZE_COLOR * (OVERCAST * (1 - s.inCloud) * damp));
    }
    if (s.cloud) {
      float open = smooth(13.667f, 14.533f, s.clock);  // breaking out: fog light gives way to real sky
      wing.add(mix, "fog", s.skylight * (s.inCloud * (1 - open) / .98f));
      if (open > 0) wing.addSky(mix, s.clock, open * s.inCloud);
      if (s.sunThrough > 1e-3f) wing.addSun(mix, s.sun, s.sunlight);
    }
    if (s.strobe > 0) wing.add(mix, "strobe", V3(.95f, 1.f, 1.08f) * (s.strobe * .75f));

    // the warp and the air in front of the wing change slowly, so both are worked out on a coarse grid
    const int step = max(2, (int)roundf(16 * scale)), gw = W / step + 2, gh = H / step + 2;
    struct Node {
      float x, y, T;
      V3 L;
    };
    vector<Node> grid((size_t)gw * gh);
#pragma omp parallel for schedule(dynamic, 2)
    for (int y = 0; y < gh; y++)
      for (int x = 0; x < gw; x++) {
        Node& n = grid[(size_t)y * gw + x];
        float px = x * step, py = y * step;
        warp.at(px, py, n.x, n.y);
        float away = clampf(len(wing.positionAt(n.x, n.y) - s.cam.p), 2.5f, 20.f);
        n.L = V3(0, 0, 0);
        n.T = 1;
        if (s.cloud) {
          auto r = clouds.march(s.eye, s.air.toWorld(s.cam.ray(px, py)), away, .5f, .6f);
          n.L = neutralise(r.L, s.neutral);
          n.T = r.T;
          thicken(n.L, n.T, s.murk);
        }
        if (s.airfield) {
          float clear = expf(-s.haze * away);
          n.L = n.L * s.inCloud + HAZE_COLOR * (OVERCAST * (1 - clear) * (1 - s.inCloud));
          n.T = n.T * s.inCloud + clear * (1 - s.inCloud);
        }
      }

    s.wing.init(W, H, 4);
    if (mix.empty()) return;
    const float shrink = 1.f / wing.shrink;
    const HalfImage& mask = *mix[0].image;
#pragma omp parallel for schedule(dynamic, 8)
    for (int y = 0; y < H; y++) {
      float* o = s.wing.at(0, y);
      for (int x = 0; x < W; x++, o += 4) {
        float gx = (x + .5f) / step, gy = (y + .5f) / step;
        int a = (int)gx, b = (int)gy;
        float f = gx - a, g = gy - b, w0 = (1 - f) * (1 - g), w1 = f * (1 - g), w2 = (1 - f) * g, w3 = f * g;
        const Node &n0 = grid[(size_t)b * gw + a], &n1 = *(&n0 + 1), &n2_ = *(&n0 + gw), &n3 = *(&n0 + gw + 1);
        float sx = (n0.x * w0 + n1.x * w1 + n2_.x * w2 + n3.x * w3) * shrink;
        float sy = (n0.y * w0 + n1.y * w1 + n2_.y * w2 + n3.y * w3) * shrink;
        if (sx < 2 || sy < 2 || sx > mask.W - 3 || sy > mask.H - 3) continue;
        int ix = (int)sx, iy = (int)sy;
        if (mask.alpha(ix, iy) <= 0 && mask.alpha(ix + 1, iy + 1) <= 0 && mask.alpha(ix - 1, iy - 1) <= 0) continue;
        V3 L = n0.L * w0 + n1.L * w1 + n2_.L * w2 + n3.L * w3, sum(0, 0, 0);
        float clear = n0.T * w0 + n1.T * w1 + n2_.T * w2 + n3.T * w3, alpha = 0, p[4];
        for (size_t k = 0; k < mix.size(); k++) {
          mix[k].image->sample(sx, sy, p);
          if (k == 0) alpha = sat(p[3]);
          sum += V3(p[0], p[1], p[2]) * mix[k].weight;
        }
        o[0] = max(0.f, sum.x) * clear + L.x * alpha;
        o[1] = max(0.f, sum.y) * clear + L.y * alpha;
        o[2] = max(0.f, sum.z) * clear + L.z * alpha;
        o[3] = alpha;
      }
    }
  }

  // ---- 3. what the raindrops see, and the light it throws into the cabin ----
  void lookOutside(Shot& s) const {
    const int N = Dome::N, NB = 96;
    Plate around;
    if (s.airfield) around = plate("fisheye", s.i, 1);
    Plate deck;
    if (s.cloud) {
      deck.W = deck.H = NB;
      deck.d.assign(NB * NB, V3(0, 0, 0));
#pragma omp parallel for schedule(dynamic, 2)
      for (int y = 0; y < NB; y++)
        for (int x = 0; x < NB; x++) {
          float u = (x + .5f) / NB * 2 - 1, v = 1 - (y + .5f) / NB * 2, r = sqrtf(u * u + v * v);
          if (r > 1.02f) continue;
          float th = r * (float)M_PI / 2;
          V3 d(u / (r + 1e-9f) * sinf(th), cosf(th), v / (r + 1e-9f) * sinf(th));
          deck.d[y * NB + x] = look(s.eye, s.air.toWorld(d), noise[(y & 127) * 128 + (x & 127)], s.neutral).L;
        }
    }
    const float ground = OVERCAST * (1 - s.inCloud), open = smooth(13.667f, 14.533f, s.clock);
#pragma omp parallel for schedule(dynamic, 8)
    for (int y = 0; y < N; y++)
      for (int x = 0; x < N; x++) {
        int k = y * N + x;
        float u = (x + .5f) / N, v = (y + .5f) / N;
        V3 far(0, 0, 0), near(0, 0, 0);
        if (s.airfield) {
          far += around.at(u, v) * ground;
          const float a = 2 * u - 1, b = 1 - 2 * v, r = sqrtf(a * a + b * b) + 1e-9f,
                      th = min(r, 1.f) * (float)M_PI / 2;
          if (s.spray.any()) throughSpray(s, V3(a / r * sinf(th), cosf(th), b / r * sinf(th)), .5f, far);
          near += wingOvercast[k] * ground;
        }
        if (s.cloud) {
          far += deck.at(u, v) * s.inCloud;
          near += wingOvercast[k] * s.skylight * (s.inCloud * (1 - open) * 1.5f) + wingSky[k] * (s.inCloud * open) +
                  wingSun[k] * s.sunlight;
        }
        s.dome.m[k] = far * (1 - wingAlpha[k]) + near;
      }
    float px, py;
    if (s.cloud && s.sunThrough > .01f) {
      Dome::locate(s.sun, px, py);
      for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
          int x = (int)px + i, y = (int)py + j;
          if (x >= 0 && y >= 0 && x < N && y < N) s.dome.m[y * N + x] += s.sunlight * (i || j ? .5f : 3.2f);
        }
    }
    s.glow = s.soft = s.dome;
    if (s.airfield) {
      const V3 base(T.at(s.i, RUNWAY_X), 0, 3.7f + s.height);
      for (auto& l : lamps) {
        if (!l.on(s.time)) continue;
        V3 p = s.air.toCabin(l.where(s.time) - base) - s.cam.p;
        float d2 = dot(p, p);
        if (p.y < 1 || d2 > 160000) continue;
        Dome::locate(norm(p), px, py);
        int x = (int)px, y = (int)py;
        if (x < 0 || y < 0 || x >= N || y >= N) continue;
        const V3 L = l.color * (l.glint * facing(l, p, s) * 333.f / d2 * expf(-s.haze * sqrtf(d2)) * ground);
        s.dome.m[y * N + x] += L;
        static const float spread[5] = {1 / 16.f, 4 / 16.f, 6 / 16.f, 4 / 16.f, 1 / 16.f};
        for (int j = max(0, y - 2); j <= min(N - 1, y + 2); j++)
          for (int i = max(0, x - 2); i <= min(N - 1, x + 2); i++)
            s.glow.m[j * N + i] += L * (spread[j - y + 2] * spread[i - x + 2]);
      }
    }
    s.outside = V3(0, 0, 0);
    int n = 0;
    for (int y = 40; y < 216; y += 2)
      for (int x = 40; x < 216; x += 2, n++) s.outside += s.soft.m[y * N + x];
    s.outside = s.outside * (1.f / n);
    s.cabin = V3(.085f, .080f, .073f) * luma(s.outside) + V3(.016f, .0135f, .010f);
    if (s.sunThrough > 0) s.cabin += s.sunlight * .0022f;
  }
  // put the spray in front of what is seen in this direction (cabin frame)
  void throughSpray(const Shot& s, V3 d, float jitter, V3& L) const {
    float through, shade;
    s.spray.look(s.air.toWorld(s.cam.p) + V3(0, 0, Spray::EYE + s.height), s.air.toWorld(d), jitter, through, shade);
    L = L * through + SPRAY * (OVERCAST * shade * (1 - through));
  }

  // What Blender made of the airfield at frame i. Where it skipped frames, its two nearest pictures are blended.
  static Plate plate(const char* kind, int i, float aspect) {
    auto name = [&](int frame) {
      char text[64];
      snprintf(text, sizeof(text), "outside/%s_%04d.f16", kind, frame);
      return work(text);
    };
    const int most = 6;  // frames to look back and ahead
    Plate a, b;
    int before = 0, after = 1;
    while (before <= most && !a.load(name(i - before), aspect)) before++;
    if (before > most) die(name(i));
    if (before == 0) return a;
    while (after <= most && !b.load(name(i + after), aspect)) after++;
    if (after > most) return a;
    float k = before / (float)(before + after);
    for (size_t n = 0; n < a.d.size(); n++) a.d[n] = a.d[n] * (1 - k) + b.d[n] * k;
    return a;
  }
  // headlights and tail lights shine mostly one way; p points from the camera to the lamp, in the cabin frame
  static float facing(const Lamp& l, V3 p, const Shot& s) {
    if (l.beam == 0) return 1;
    V3 toUs = norm(s.air.toWorld(p)) * -1.f, way = norm(V3(l.vx, l.vy, 0)) * l.beam;
    return .05f + .95f * powf(sat(dot(toUs, way)), 2.2f);
  }

  // ---- 4. window surround and cabin wall, at half size, with the right softness for their distance ----
  void drawWindow(Shot& s) {
    const int w = W / 2, h = H / 2;
    surround.sunlight = s.sunlight;
    surround.sun = s.sun;
    surround.light(s.soft, s.cabin);
    Camera c = s.cam;
    c.W = w;
    c.H = h;
    c.fl = s.cam.fl * .5f;
    s.window.init(w, h, 4);
    vector<float> depth((size_t)w * h, 0.f);
    auto shade = [&](float px, float py, float* o, float& away) {
      V3 d = c.ray(px, py), col;
      float t;
      if (!surround.hit(s.cam.p, d, s.soft, col, t)) return false;
      o[0] += col.x;
      o[1] += col.y;
      o[2] += col.z;
      o[3]++;
      away = t * dot(d, s.cam.f);
      return true;
    };
#pragma omp parallel for schedule(dynamic, 4)
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) shade(x + .5f, y + .5f, s.window.at(x, y), depth[(size_t)y * w + x]);
    // four samples wherever something changes from one pixel to the next
    const Image once = s.window;
#pragma omp parallel for schedule(dynamic, 4)
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        const float* m = once.at(x, y);
        bool edge = false;
        for (int j = -1; j <= 1 && !edge; j++)
          for (int i = -1; i <= 1 && !edge; i++) {
            const float* q = once.at(max(0, min(w - 1, x + i)), max(0, min(h - 1, y + j)));
            edge = q[3] != m[3] || fabsf(q[1] - m[1]) > .035f * (q[1] + m[1]);
          }
        if (!edge) continue;
        float* o = s.window.at(x, y);
        o[0] = o[1] = o[2] = o[3] = 0;
        for (int k = 0; k < 4; k++)
          shade(x + .25f + .5f * (k & 1), y + .25f + .5f * (k >> 1), o, depth[(size_t)y * w + x]);
        for (int k = 0; k < 4; k++) o[k] *= .25f;
      }

    float nearest = 1e9, farthest = 0;
    for (float v : depth)
      if (v > 0) {
        nearest = min(nearest, v);
        farthest = max(farthest, v);
      }
    if (farthest <= 0) return;
    float R = max(max(s.blur(1 / nearest), s.blur(1 / farthest)) * .5f, .01f);
    Image level[4];
    level[0] = s.window;
    for (int k = 1; k < 4; k++) lensBlur(s.window, level[k], R * k / 3);
    // let depth bleed outwards, so that blurred edges use the right radius
    Image near;
    near.init(w, h, 2);
    for (size_t k = 0; k < depth.size(); k++)
      if (depth[k] > 0) {
        near.d[k * 2] = 1 / depth[k];
        near.d[k * 2 + 1] = 1;
      }
    gaussian(near, max(1.f, R * .8f));
#pragma omp parallel for
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        const float* n = near.at(x, y);
        float r = n[1] > 1e-4f ? s.blur(n[0] / n[1]) * .5f / R * 3 : 3;
        int a = min(2, (int)r);
        float u = sat(r - a);
        const float *p = level[a].at(x, y), *q = level[a + 1].at(x, y);
        float* o = s.window.at(x, y);
        for (int k = 0; k < 4; k++) o[k] = p[k] * (1 - u) + q[k] * u;
      }
  }

  // ---- 5. everything beyond the wing ----
  void drawCloudDeck(Shot& s) const {
    // half size first; full-size rays only where the picture has detail
    const int w = W / 2, h = H / 2;
    vector<Look> g((size_t)w * h);
    auto hidden = [&](int x, int y) {
      if (s.window.at(x, y)[3] > .9995f) return true;
      float a = 1;
      for (int k = 0; k < 4; k++) a = min(a, s.wing.at(2 * x + (k & 1), 2 * y + (k >> 1))[3]);
      return a > .9985f;
    };
#pragma omp parallel for schedule(dynamic, 4)
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        Look& p = g[(size_t)y * w + x];
        if (hidden(x, y)) {
          p.L = V3(-1, 0, 0);
          p.T = p.d = 0;
        } else {
          p = look(s.eye, s.air.toWorld(s.cam.ray(2 * x + 1, 2 * y + 1)), jitterAt(s.i, x, y), s.neutral);
        }
      }
    for (int pass = 0; pass < 2; pass++)  // grow into hidden cells, so the edge of the wing interpolates cleanly
      for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
          Look& p = g[(size_t)y * w + x];
          if (p.L.x >= 0) continue;
          for (int k = 0; k < 4; k++) {
            int a = x + (k == 0) - (k == 1), b = y + (k == 2) - (k == 3);
            if (a < 0 || b < 0 || a >= w || b >= h || g[(size_t)b * w + a].L.x < 0) continue;
            p = g[(size_t)b * w + a];
            break;
          }
        }
    const float DETAIL = 1.075f;
#pragma omp parallel for schedule(dynamic, 4)
    for (int y = 0; y < H; y++) {
      float* o = s.picture.at(0, y);
      for (int x = 0; x < W; x++, o += 3) {
        if (s.wing.at(x, y)[3] > .9985f) continue;
        float fx = (x + .5f) * .5f - .5f, fy = (y + .5f) * .5f - .5f;
        int a = (int)floorf(fx), b = (int)floorf(fy);
        fx -= a;
        fy -= b;
        int a1 = min(w - 1, a + 1), b1 = min(h - 1, b + 1);
        a = max(0, a);
        b = max(0, b);
        const Look* p[4] = {&g[(size_t)b * w + a], &g[(size_t)b * w + a1], &g[(size_t)b1 * w + a],
                            &g[(size_t)b1 * w + a1]};
        float lo = 1e9, hi = -1e9, tlo = 1e9, thi = -1e9, dlo = 1e9, dhi = -1e9, any = -1;
        for (auto q : p) {
          lo = min(lo, q->L.y + .02f);
          hi = max(hi, q->L.y + .02f);
          tlo = min(tlo, q->T);
          thi = max(thi, q->T);
          dlo = min(dlo, q->d);
          dhi = max(dhi, q->d);
          any = max(any, q->L.x);
        }
        if (any < 0) continue;
        bool distant = dhi > 9000 && dlo < 9e4f;
        V3 L(0, 0, 0);
        if (scale > .4f && (hi > lo * DETAIL || thi - tlo > DETAIL - 1.005f || distant)) {
          static const float ox[3] = {.25f, .75f, .5f}, oy[3] = {.3f, .7f, .5f};
          int n = distant || dhi > 2200 ? 3 : 1;
          for (int q = 0; q < n; q++) {
            float jx = n == 1 ? .5f : ox[q], jy = n == 1 ? .5f : oy[q];
            L += look(s.eye, s.air.toWorld(s.cam.ray(x + jx, y + jy)), jitterAt(s.i, x * 2 + q * 17, y * 2 + q * 31),
                      s.neutral)
                     .L;
          }
          L = L * (1.f / n);
        } else {
          L = p[0]->L * ((1 - fx) * (1 - fy)) + p[1]->L * (fx * (1 - fy)) + p[2]->L * ((1 - fx) * fy) +
              p[3]->L * (fx * fy);
        }
        o[0] = L.x;
        o[1] = L.y;
        o[2] = L.z;
      }
    }
  }

  // It is far out of focus, so one eighth of the size is plenty.
  void drawSpray(Shot& s) const {
    const int k = max(1, (int)roundf(8 * scale)), w = W / k, h = H / k;
    Image small, full;
    small.init(w, h, 2);
#pragma omp parallel for schedule(dynamic, 2)
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        float* o = small.at(x, y);
        s.spray.look(s.air.toWorld(s.cam.p) + V3(0, 0, Spray::EYE + s.height),
                     s.air.toWorld(s.cam.ray((x + .5f) * k, (y + .5f) * k)), jitterAt(s.i, x, y), o[0], o[1]);
        o[1] *= 1 - o[0];
      }
    upsample(small, full, W, H);
#pragma omp parallel for
    for (int y = 0; y < H; y++) {
      float* o = s.picture.at(0, y);
      const float* p = full.at(0, y);
      for (int x = 0; x < W; x++, o += 3, p += 2) {
        o[0] = o[0] * p[0] + SPRAY.x * OVERCAST * p[1];
        o[1] = o[1] * p[0] + SPRAY.y * OVERCAST * p[1];
        o[2] = o[2] * p[0] + SPRAY.z * OVERCAST * p[1];
      }
    }
  }

  void drawBeyond(Shot& s) const {
    s.picture.init(W, H, 3);
    if (s.cloud) drawCloudDeck(s);
    s.sunX = s.sunY = -1e5;
    s.sunOnLens = 0;
    s.cam.project(s.cam.p + s.sun * 100.f, s.sunX, s.sunY);
    if (s.cloud) s.sunOnLens = clouds.march(s.eye, clouds.sd, 60000, .5f).T * s.inCloud;
    if (s.sunOnLens > .001f) {
      float r = .29f * D2R * s.cam.fl;
      int R = (int)(r + 3);
      for (int y = max(0, (int)s.sunY - R); y < min((float)H, s.sunY + R); y++)
        for (int x = max(0, (int)s.sunX - R); x < min((float)W, s.sunX + R); x++) {
          float a = sat(r - hypotf(x + .5f - s.sunX, y + .5f - s.sunY) + .5f) * s.sunOnLens;
          float* o = s.picture.at(x, y);
          o[0] += a * 900;
          o[1] += a * 700;
          o[2] += a * 430;
        }
    }
    if (s.airfield) {
      Plate p = plate("view", s.i, 16 / 9.f);
      const float q = OVERCAST * (1 - s.inCloud), k = FOCAL * W / 3840 / s.cam.fl;
#pragma omp parallel for
      for (int y = 0; y < H; y++) {
        float* o = s.picture.at(0, y);
        for (int x = 0; x < W; x++, o += 3) {
          V3 L = p.at(((x + .5f) / W - .5f) * k + .5f, ((y + .5f) / H - .5f) * k + .5f) * q;
          o[0] = o[0] * s.inCloud + L.x;
          o[1] = o[1] * s.inCloud + L.y;
          o[2] = o[2] * s.inCloud + L.z;
        }
      }
      if (s.spray.any()) drawSpray(s);
    }
#pragma omp parallel for
    for (int y = 0; y < H; y++) {
      float* o = s.picture.at(0, y);
      const float* w = s.wing.at(0, y);
      for (int x = 0; x < W; x++, o += 3, w += 4)
        for (int k = 0; k < 3; k++) o[k] = o[k] * (1 - w[3]) + w[k];
    }
    if (s.farBlur > .35f) {
      Image q;
      lensBlur(s.picture, q, s.farBlur);
      s.picture.d.swap(q.d);
    }
  }

  // ---- 6. lamps: each is a disc the size of the aperture, smeared by its motion during the exposure ----
  void drawLamps(Shot& s) const {
    if (!s.airfield) return;
    const float exposure = 1 / 110.f, r = max(s.farBlur, 1.f * W / 3840);
    const V3 base(T.at(s.i, RUNWAY_X), 0, 3.7f + s.height);
    const float v = T.at(s.i, SPEED), climb = (T.at(min(T.frames - 1, s.i + 1), HEIGHT) - s.height) * FPS;
    for (auto& l : lamps) {
      if (!l.on(s.time)) continue;
      V3 at = l.where(s.time) - base, move = V3(l.vx - v, l.vy, -climb) * (exposure * .5f);
      V3 p0 = s.air.toCabin(at - move), p1 = s.air.toCabin(at + move);
      float x0, y0, x1, y1;
      if (p0.y < 3 || !s.cam.project(p0, x0, y0) || !s.cam.project(p1, x1, y1)) continue;
      if (max(x0, x1) < -r * 2 || min(x0, x1) > W + r * 2 || y0 < -r * 2 || y0 > H + r * 2) continue;
      float d2 = dot(p0, p0);
      float L = l.power * facing(l, p0 - s.cam.p, s) / d2 * s.cam.fl * s.cam.fl / ((float)M_PI * r * r) *
                expf(-s.haze * sqrtf(d2)) * OVERCAST * (1 - s.inCloud);
      if (L < .004f) continue;
      float n = hypotf(x1 - x0, y1 - y0), ex = (x1 - x0) / (n + 1e-6f), ey = (y1 - y0) / (n + 1e-6f);
      int X0 = max(0, (int)(min(x0, x1) - r - 2)), X1 = min(W - 1, (int)(max(x0, x1) + r + 2));
      int Y0 = max(0, (int)(min(y0, y1) - r - 2)), Y1 = min(H - 1, (int)(max(y0, y1) + r + 2));
      for (int y = Y0; y <= Y1; y++)
        for (int x = X0; x <= X1; x++) {
          float qx = x + .5f - x0, qy = y + .5f - y0, a;
          if (n < 1.f) {
            float d = hypotf(qx - ex * n * .5f, qy - ey * n * .5f);
            a = sat(r - d + .6f) * (.88f + .24f * sat((d / r - .6f) / .4f));
          } else {
            float along = qx * ex + qy * ey, side = fabsf(-qx * ey + qy * ex);
            if (side >= r + .5f) continue;
            float c = sqrtf(max(0.f, r * r - side * side)) + .25f;
            float overlap = min(n, along + c) - max(0.f, along - c);
            if (overlap <= 0) continue;
            a = min(1.f, overlap / n) * sat(r + .5f - side);
          }
          a *= 1 - s.wing.at(x, y)[3];
          if (a <= 0) continue;
          float* o = s.picture.at(x, y);
          o[0] += l.color.x * L * a;
          o[1] += l.color.y * L * a;
          o[2] += l.color.z * L * a;
        }
    }
  }

  // the strobe on the wing tip: where it is on screen, and how clearly it is seen
  bool strobeSeen(const Shot& s, float& x, float& y, float& clear, float& power) const {
    if (s.strobe <= 0) return false;
    V3 at = STROBE_AT;
    at.z += s.flex - WING_FLEX;
    if (!s.cam.project(at, x, y)) return false;
    float away = len(at - s.cam.p);
    clear = s.cloud ? powf(clouds.march(s.eye, s.air.toWorld(norm(at - s.cam.p)), away, .5f, .6f).T, s.murk) : 1;
    clear = clear * s.inCloud + expf(-s.haze * away) * (1 - s.inCloud);
    power = (s.cloud ? luma(s.outside) : .8f) * s.strobe;
    return true;
  }
  void drawStrobeDisc(Shot& s) const {
    float x0, y0, clear, power, r = s.farBlur;
    if (r <= 1.5f || !strobeSeen(s, x0, y0, clear, power)) return;
    int R = (int)(r + 3);
    for (int y = max(0, (int)y0 - R); y <= min(H - 1, (int)y0 + R); y++)
      for (int x = max(0, (int)x0 - R); x <= min(W - 1, (int)x0 + R); x++) {
        float d = hypotf(x + .5f - x0, y + .5f - y0);
        float k = sat(r + .6f - d) * (.86f + .28f * sat((d / r - .55f) / .45f)) * 4.2f * clear * power;
        float* o = s.picture.at(x, y);
        o[0] += k * .95f;
        o[1] += k;
        o[2] += k * 1.07f;
      }
  }

  // ---- 7. rain on the glass ----
  void drawRain(Shot& s) {
    rain.advanceTo(s.i);
    s.water.W = W;
    s.water.H = H;
    s.water.C = 4;
    const Water water(rain, s.cam);
    auto outside = [&](V3 d, Water::Kind k) {
      return (k == Water::DROP ? s.dome : k == Water::TRACK ? s.glow : s.soft)(d);
    };
    water.draw(outside, scale > .6f ? 2 : 3, s.water.d, s.cabin,
               metering ? 1 : water.moments(s.focus > 1.5f, s.sunThrough > .05f));
    // the pane is at an angle to the lens, so it is not equally sharp from side to side
    const float pane = PANE_Y - s.cam.p.y;
    auto radius = [&](int x, int y) { return s.blur(s.cam.through(x + .5f, y + .5f).y / pane); };
    float mid = radius(W / 2, H / 2), most = max(mid, max(radius(0, H / 2), radius(W - 1, H / 2)));
    if (most <= .4f) return;
    if (most >= 17 * scale) {
      Image q;
      lensBlur(s.water, q, mid);
      s.water.d.swap(q.d);
      return;
    }
    Image level[4];
    level[0] = s.water;
    for (int k = 1; k < 4; k++) lensBlur(s.water, level[k], most * k / 3);
#pragma omp parallel for
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        float r = radius(x, y) / most * 3;
        int k = min(2, (int)r);
        float f = sat(r - k);
        const float *a = level[k].at(x, y), *b = level[k + 1].at(x, y);
        float* o = s.water.at(x, y);
        for (int c = 0; c < 4; c++) o[c] = a[c] * (1 - f) + b[c] * f;
      }
  }

  // ---- 8. look through it all: water, smudged inner pane, vent hole, window surround ----
  void compose(Shot& s) const {
    const float pane = PANE_Y - s.cam.p.y, inner = pane - .050f;
    const float paneBlur = s.blur(s.cam.f.y / (pane * .97f)), dirtBlur = s.blur(1 / max(.05f, (pane - .052f) / .95f));
    const float sharp = 1 / (1 + dirtBlur * dirtBlur / (90 * scale * scale));
    Image window;
    upsample(s.window, window, W, H);
#pragma omp parallel for
    for (int y = 0; y < H; y++) {
      float* o = s.picture.at(0, y);
      const float *p = s.water.at(0, y), *b = window.at(0, y);
      for (int x = 0; x < W; x++, o += 3, p += 4, b += 4) {
        V3 L = V3(o[0], o[1], o[2]) * (1 - p[3]) + V3(p[0], p[1], p[2]);
        V3 d = s.cam.through(x + .5f, y + .5f);
        float k = inner / d.y, u = (s.cam.p.x + d.x * k) * 1000, v = (s.cam.p.z - WINDOW_Z + d.z * k) * 1000;
        float dirty = .32f;
        if (sharp > .02f) {
          float gx = clampf((u + 140) * 4, 0, 1118), gy = clampf((v + 180) * 4, 0, 1438);
          int a = (int)gx, c = (int)gy;
          float fx = gx - a, fy = gy - c;
          float q = (dirt.at(a, c)[0] * (1 - fx) + dirt.at(a + 1, c)[0] * fx) * (1 - fy) +
                    (dirt.at(a, c + 1)[0] * (1 - fx) + dirt.at(a + 1, c + 1)[0] * fx) * fy;
          dirty = mixf(.32f, q, sharp);
        }
        L = L * (1 - .055f * dirty) + s.outside * (.050f * dirty + .022f);
        if (s.sunThrough > 0) L += s.sunlight * (.0026f * (1 + 1.2f * dirty) * s.inCloud);
        // the small vent hole in the middle pane, with a little condensation around it
        float k2 = (pane - .024f) / d.y;
        float hu = (s.cam.p.x + d.x * k2) * 1000 - 1.5f, hv = (s.cam.p.z - WINDOW_Z + d.z * k2) * 1000 + 128;
        float r = hypotf(hu, hv);
        if (r < 16) {
          float soft = .35f + paneBlur / (33 * scale);
          float ring = smooth(2.1f + soft, 1.7f - soft * .3f, r) *
                       (1 - .75f * smooth(1.25f + soft * .4f, .9f - soft * .2f, r));
          L = L * (1 - .62f * ring * sat(1.3f - soft * .5f));
          float frost = smooth(14.f, 2.f, r) * sharp *
                        (.45f + .55f * n2(hu * .9f, hv * .9f, 301) + .35f * n2(hu * 2.7f, hv * 2.7f, 302));
          L = L * (1 - .20f * sat(frost)) + s.outside * (.22f * sat(frost));
        }
        L = L * (1 - b[3]) + V3(b[0], b[1], b[2]);
        o[0] = L.x;
        o[1] = L.y;
        o[2] = L.z;
      }
    }
    // glow of the strobe in wet air
    float x0, y0, clear, power;
    if (strobeSeen(s, x0, y0, clear, power)) {
      const float fog = sat(1 - clear), degree = 1 / (s.cam.fl * D2R), r = max(s.farBlur, 1.2f * W / 3840);
#pragma omp parallel for
      for (int y = 0; y < H; y++) {
        float* o = s.picture.at(0, y);
        for (int x = 0; x < W; x++, o += 3) {
          float d = hypotf(x + .5f - x0, y + .5f - y0), th = d * degree;
          if (th > 26) continue;
          float core = s.farBlur > 1.5f ? 0 : sat(r + 1.5f - d) * 30.f * clear / (1 + r * r * .02f);
          float g = core + (1.7f * expf(-th / .7f) + .62f * expf(-th / 2.6f) + .20f * expf(-th / 8.f)) * (.10f + fog);
          float k = g * power * (1 - window.at(x, y)[3]);
          o[0] += k * .95f;
          o[1] += k;
          o[2] += k * 1.08f;
        }
      }
    }
  }

  // ---- 9. the lens: bloom, glare around the sun, ghosts mirrored through the centre ----
  void addLens(Shot& s) const {
    // how much of the sun gets past the wing, the window frame and the drops
    float visible = 1;
    if (s.sunOnLens > .001f) {
      float a = 0, n = 0;
      for (int k = 0; k < 24; k++) {
        float r = (k % 4 + .5f) / 4 * 18 * scale, g = k * 2.4f;
        int x = (int)(s.sunX + r * cosf(g)), y = (int)(s.sunY + r * sinf(g));
        if (x < 0 || y < 0 || x >= W || y >= H) continue;
        a += (1 - s.wing.at(x, y)[3]) * (1 - s.window.at(min(W / 2 - 1, x / 2), min(H / 2 - 1, y / 2))[3]) *
             (1 - .5f * s.water.at(x, y)[3]);
        n++;
      }
      visible = n > 0 ? a / n : .55f;
    }
    const float sun = s.sunOnLens * visible;
    Image a, b, c;
    halve(s.picture, a);
    halve(a, b);
    halve(b, c);
    for (auto& v : c.d) v = min(v, 60.f);
    Image tight = c, wide = c, glow;
    gaussian(tight, max(1.f, 14 * scale));
    gaussian(wide, max(1.f, 46 * scale));
    for (size_t k = 0; k < c.d.size(); k++) c.d[k] = tight.d[k] * .035f + wide.d[k] * .030f;
    upsample(c, glow, W, H);
    const float gx = W - s.sunX, gy = H - s.sunY, degree = 1 / (s.cam.fl * D2R), gr = 17 * scale;
    const V3 E = SUNLIGHT * sun;
#pragma omp parallel for
    for (int y = 0; y < H; y++) {
      float* o = s.picture.at(0, y);
      const float* p = glow.at(0, y);
      for (int x = 0; x < W; x++, o += 3, p += 3) {
        for (int k = 0; k < 3; k++) o[k] = o[k] * .935f + p[k];
        if (sun <= .001f) continue;
        float dx = x + .5f - s.sunX, dy = y + .5f - s.sunY, th = hypotf(dx, dy) * degree, an = atan2f(dy, dx);
        float rays = 1 + (.30f * n2(an * 4.6f + 20, 3.3f, 401) + .18f * n2(an * 13 + 50, 7.7f, 402)) * sat(th / 2);
        float smear = (dx * .46f + dy * .888f) * degree, across = (dx * .888f - dy * .46f) * degree;  // wiped glass
        float G = 1.7f * expf(-th / .60f) + .034f * expf(-fabsf(across) / .28f) * expf(-fabsf(smear) / 7.5f) +
                  .23f * expf(-th / 1.6f) * rays + .034f * expf(-th / 5.5f) * rays + .0065f * expf(-th / 20.f);
        o[0] += E.x * G;
        o[1] += E.y * G * 1.10f;
        o[2] += E.z * G * 1.45f;
        float d1 = hypotf(x + .5f - gx, y + .5f - gy) / gr;
        if (d1 < 2.2f) {
          float k = smooth(1.35f, .55f, d1) * .42f * sun;
          o[0] += k * .55f;
          o[1] += k * 3.1f;
          o[2] += k * 1.9f;
        }
        float hx = W * .5f + (gx - W * .5f) * .46f, hy = H * .5f + (gy - H * .5f) * .46f;
        float d2 = hypotf(x + .5f - hx, y + .5f - hy) / (gr * 3.4f);
        if (d2 < 1.1f) {
          float k = smooth(1.05f, .8f, d2) * .050f * sun;
          o[0] += k * 3.f;
          o[1] += k * 1.5f;
          o[2] += k * 2.6f;
        }
      }
    }
  }

  void meter(Shot& s) {  // centre-weighted, in stops
    double sum = 0, weight = 0;
    int st = max(1, W / 240);
    for (int y = st / 2; y < H; y += st)
      for (int x = st / 2; x < W; x += st) {
        const float* o = s.picture.at(x, y);
        float l = .2126f * o[0] + .7152f * o[1] + .0722f * o[2];
        float a = (x / (float)W - .46f) / .42f, b = (y / (float)H - .5f) / .42f, k = expf(-(a * a + b * b)) + .12f;
        sum += k * log2(min(l, 30.f) + .004f);
        weight += k;
      }
    reading = sum / weight;
    readingColor = s.outside;
  }

  // ---- 10. the sensor and the phone's processing: exposure, white balance, local tone mapping, grain ----
  void develop(Shot& s, vector<uint8_t>& out) const {
    const int i = s.i;
    const float ev = exposure.empty() ? powf(2.f, -reading - 1.9f) : exposure[i];
    // edge-aware brightness of the surroundings (a guided filter at one eighth size)
    Image a, b, c, base;
    halve(s.picture, a);
    halve(a, b);
    halve(b, c);
    base.init(c.W, c.H, 1);
    for (int k = 0; k < c.W * c.H; k++)
      base.d[k] = log2f((.2126f * c.d[k * 3] + .7152f * c.d[k * 3 + 1] + .0722f * c.d[k * 3 + 2]) * ev + .003f);
    {
      Image I = base, m = base, v = base;
      for (auto& q : v.d) q *= q;
      const float r = max(1.f, 24 * scale);
      gaussian(m, r);
      gaussian(v, r);
      Image ga = base, gb = base;
      for (size_t k = 0; k < ga.d.size(); k++) {
        float var = max(0.f, v.d[k] - m.d[k] * m.d[k]), g = var / (var + .9f);
        ga.d[k] = g;
        gb.d[k] = m.d[k] * (1 - g);
      }
      gaussian(ga, r);
      gaussian(gb, r);
      for (size_t k = 0; k < base.d.size(); k++) base.d[k] = ga.d[k] * I.d[k] + gb.d[k];
    }
    Image local;
    upsample(base, local, W, H);
    out.resize((size_t)W * H * 3);
    const float dim = 1 - smooth(9.f, 15.5f, s.clock);  // rainy half: more contrast, more grain
    Development d{ev, 1, 1, 1, .30f + .22f * dim, .0070f * (.55f + .60f * dim)};
    if (!white.empty()) {
      d.red = white[i * 3];
      d.green = white[i * 3 + 1];
      d.blue = white[i * 3 + 2];
    }
#pragma omp parallel
    {
      vector<float> noise(W * 5);
#pragma omp for schedule(static)
      for (int y = 0; y < H; y++) {
        Rng dice((uint64_t)((int64_t)(i - clockZero) * 100003 + y * 7919 + 17));
        float fine = 0, coarse = 0;
        for (int x = 0; x < W; x++) {
          noise[x] = fine = .35f * fine + (dice.f() + dice.f() + dice.f() - 1.5f);
          noise[W + x] = coarse = .75f * coarse + (dice.f() + dice.f() - 1.f);
          for (int c = 2; c < 5; c++) noise[c * W + x] = dice.f();
        }
        developRow(s.picture.at(0, y), local.at(0, y), noise.data(), &out[(size_t)y * W * 3], W,
                   ((y + .5f) / H - .5f) * .5625f, d);
      }
    }
  }

  // Two seconds of film, encoded by ffmpeg. The file only gets its name once it is complete, and one that is already
  // there is kept, so a render can be stopped at any time and picked up again.
  bool segment(int first, int end, const string& folder, const string& name) {
    char text[1200], number[16];
    snprintf(number, sizeof(number), "-%04d.mp4", first);
    const string done = folder + "/" + name + number, part = folder + "/part-" + name + number;
    if (access(done.c_str(), F_OK) == 0) return true;
    snprintf(
        text, sizeof(text),
        "ffmpeg -v error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r %d -i - -c:v libx264 -preset veryfast -crf 20.5 "
        "-profile:v high -vf scale=out_color_matrix=bt709:out_range=tv,format=yuv420p -colorspace bt709 "
        "-color_primaries bt709 -color_trc bt709 -color_range tv '%s'",
        W, H, FPS, part.c_str());
    FILE* encoder = popen(text, "w");
    if (!encoder) return false;
    const double start = now();
    vector<uint8_t> out;
    for (int i = first; i < end; i++) {
      frame(i, out);
      if (fwrite(out.data(), 1, out.size(), encoder) != out.size()) break;
    }
    if (pclose(encoder) != 0 || rename(part.c_str(), done.c_str()) != 0) return false;
    printf("Film: seconds %-3d to %-3d %*.0f s\n", first / FPS, end / FPS, 24, now() - start);
    fflush(stdout);
    return true;
  }

  void frame(int i, vector<uint8_t>& out) {
    double t[12];
    int n = 0;
    Shot s;
    t[n++] = now();
    begin(s, i);
    drawWing(s);
    t[n++] = now();
    lookOutside(s);
    drawWindow(s);
    t[n++] = now();
    drawBeyond(s);
    drawLamps(s);
    drawStrobeDisc(s);
    t[n++] = now();
    drawRain(s);
    t[n++] = now();
    compose(s);
    addLens(s);
    meter(s);
    t[n++] = now();
    if (!metering) develop(s, out);
    t[n++] = now();
    fprintf(stderr, "frame %d  wing %.2f  window %.2f  beyond %.2f  rain %.2f  lens %.2f  develop %.2f  = %.2f s\n",
            i, t[1] - t[0], t[2] - t[1], t[3] - t[2], t[4] - t[3], t[5] - t[4], t[6] - t[5], t[6] - t[0]);
  }
};

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr,
            "usage: film <scale> still <name%%04d.ppm> <frame...> | segments <folder> <name> | water <first> <end> | "
            "meter | check\n");
    return 1;
  }
  Film film;
  const string mode = argv[2];
  if (mode == "water" || mode == "check") {  // these need only the timeline and the rain
    Timeline T;
    T.load();
    Rain rain;
    rain.init(T);
    if (mode == "check") {
      uint64_t all = 0;
      for (int i = 0; i < T.frames; i++) {
        rain.advanceTo(i);
        all = all * 31 + rain.fingerprint();
      }
      const bool same = all == Rain::OF_THE_FILM;
      printf("%s\n", same ? "The raindrops are those of the film, from the first frame to the last."
                          : "These raindrops are not those of the film.");
      if (!same) printf("fingerprint %llx\n", (unsigned long long)all);
      return same ? 0 : 1;
    }
    for (int i = atoi(argv[3]); i < min(atoi(argv[4]), T.frames); i++) {
      char name[64];
      snprintf(name, sizeof(name), "viewport/water_%04d.bin", i);
      rain.advanceTo(i);
      Water(rain, cameraAt(T, i, 3840, 2160)).save(work(name));
    }
    return 0;
  }
  film.metering = mode == "meter";
  film.load(atof(argv[1]));
  vector<uint8_t> out;
  if (mode == "still") {
    for (int k = 4; k < argc; k++) {
      film.frame(atoi(argv[k]), out);
      char name[400];
      snprintf(name, sizeof(name), argv[3], atoi(argv[k]));
      FILE* f = fopen(name, "wb");
      if (!f) die(name);
      fprintf(f, "P6\n%d %d\n255\n", film.W, film.H);
      fwrite(out.data(), 1, out.size(), f);
      fclose(f);
    }
  } else if (mode == "segments") {
    for (int a = 0; a < film.T.frames; a += 2 * FPS)
      if (!film.segment(a, min(a + 2 * FPS, film.T.frames), argv[3], argv[4])) return 1;
  } else if (mode == "meter") {
    vector<float> v;
    for (int i = 0; i < film.T.frames; i++) {
      film.frame(i, out);
      v.insert(v.end(), {film.reading, film.readingColor.x, film.readingColor.y, film.readingColor.z});
    }
    savebin(work("readings.f32"), v.data(), v.size() * 4);
  }
}
