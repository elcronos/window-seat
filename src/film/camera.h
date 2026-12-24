#pragma once
// The timeline, the attitude of the aircraft, and the phone's camera.
#include "../clouds/clouds.h"

// One entry per name in COLUMNS in timeline.py, in the same order.
enum Column {
  RUNWAY_X,
  SPEED,
  HEIGHT,
  PITCH,
  ROLL,
  CLOUD_Z,
  HEADING,
  CLOUD_X,
  CLOUD_Y,
  FLEX,
  CAM_X,
  YAW,
  AIM,
  CANT,
  CAM_Y,
  CAM_Z,
  FOCUS,
  IN_CLOUD,
  BUMPS,
  ON_RUNWAY,
  STROBE,
  CLOCK,
  AIRSPEED,
  RAINFALL,
  AOA,
  HAZE,
  MURK,
  COLUMNS
};

static const int FPS = 30;
static const float D2R = M_PI / 180;

struct Timeline {
  int frames = 0;
  vector<float> table;

  void load() {
    string path = work("timeline.f32");
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) die(path);
    fseek(f, 0, SEEK_END);
    table.resize(ftell(f) / 4);
    rewind(f);
    if (fread(table.data(), 4, table.size(), f) != table.size()) die(path);
    fclose(f);
    frames = table.size() / COLUMNS;
  }
  float at(int frame, Column c) const { return table[(size_t)frame * COLUMNS + c]; }
  int frameAtClock(float seconds) const { return (int)lroundf((seconds - at(0, CLOCK)) * FPS); }
  // value at a time in seconds; holds the first and last frame outside the film
  float at(double seconds, Column c) const {
    double x = seconds * FPS;
    if (x <= 0) return at(0, c);
    if (x >= frames - 1) return at(frames - 1, c);
    int i = (int)x;
    return mixf(at(i, c), at(i + 1, c), (float)(x - i));
  }
};

// Axes of the aircraft in the world: X forward, Y out of the left window, Z up.
// Positive heading turns left, positive roll drops the left wing.
struct Axes {
  V3 X, Y, Z;
  V3 toWorld(V3 v) const { return X * v.x + Y * v.y + Z * v.z; }
  V3 toCabin(V3 v) const { return V3(dot(v, X), dot(v, Y), dot(v, Z)); }
};

static inline Axes attitude(float pitch, float roll, float heading) {
  float p = pitch * D2R, r = roll * D2R, h = heading * D2R;
  Axes a;
  a.X = V3(cosf(p) * cosf(h), cosf(p) * sinf(h), sinf(p));
  V3 y(-sinf(h), cosf(h), 0), z = cross(a.X, y);
  a.Y = y * cosf(r) - z * sinf(r);
  a.Z = cross(a.X, a.Y);
  return a;
}

// Camera in the cabin frame. ray() goes from a pixel into the scene, project() comes back.
struct Camera {
  V3 p, f, r, u;
  float fl;  // focal length in pixels
  int W, H;

  V3 through(float px, float py) const { return f + r * ((px - W * .5f) / fl) + u * ((H * .5f - py) / fl); }
  V3 ray(float px, float py) const { return norm(through(px, py)); }
  bool project(V3 q, float& x, float& y) const {
    V3 d = q - p;
    float z = dot(d, f);
    if (z < 1e-4f) return false;
    x = W * .5f + fl * dot(d, r) / z;
    y = H * .5f - fl * dot(d, u) / z;
    return true;
  }
};

static const float FOCAL = 3080.f;      // pixels at 3840 wide: 64 degrees across, a phone's main camera shooting 4K
static const float APERTURE = .00385f;  // metres
static const float PANE_Y = 1.930f;     // outer pane, metres from the cabin origin
static const float WINDOW_Z = .55f;     // height of the window's centre

static inline Camera cameraAt(const Timeline& T, int i, int W, int H) {
  Camera c;
  c.W = W;
  c.H = H;
  c.fl = FOCAL * W / 3840.f;
  float yaw = T.at(i, YAW) * D2R, aim = T.at(i, AIM) * D2R, cant = T.at(i, CANT) * D2R;
  c.f = V3(cosf(yaw) * cosf(aim), sinf(yaw) * cosf(aim), sinf(aim));
  V3 r = norm(cross(c.f, V3(0, 0, 1))), u = cross(r, c.f);
  c.r = r * cosf(cant) + u * sinf(cant);
  c.u = u * cosf(cant) - r * sinf(cant);
  c.p = V3(T.at(i, CAM_X), T.at(i, CAM_Y), T.at(i, CAM_Z));
  return c;
}
