// What surrounds the wing at five moments of the cloud act, in the cabin frame: a full sphere of sky and cloud for
// each. Blender lights the wing with these. Writes work/wing/around_0.f32 to around_4.f32, 1024 x 512.
#include "../film/camera.h"

static const float FLIGHT_X = 3766, FLIGHT_Y = 7223;  // as in film.cpp
static const float MOMENTS[5] = {14.5f, 16.f, 19.f, 23.f, 26.8333f};

int main() {
  const int W = 1024, H = 512, CLOCK_ZERO = 1158;
  Clouds clouds;
  clouds.load();
  Timeline T;
  T.load();
  for (int k = 0; k < 5; k++) {
    double t0 = now();
    int i = CLOCK_ZERO + (int)roundf(MOMENTS[k] * FPS);
    Axes air = attitude(T.at(i, PITCH), T.at(i, ROLL), T.at(i, HEADING));
    V3 at(FLIGHT_X + T.at(i, CLOUD_X), FLIGHT_Y + T.at(i, CLOUD_Y), T.at(i, CLOUD_Z));
    vector<float> out((size_t)W * H * 3);
#pragma omp parallel for schedule(dynamic, 2)
    for (int y = 0; y < H; y++) {
      Rng g(y * 31 + 7);
      for (int x = 0; x < W; x++) {
        V3 sum(0, 0, 0);
        for (int s = 0; s < 3; s++) {
          float az = (.5f - (x + g.f()) / W) * 2 * M_PI, el = (.5f - (y + g.f()) / H) * M_PI;
          V3 d = air.toWorld(V3(cosf(el) * cosf(az), cosf(el) * sinf(az), sinf(el)));
          auto R = clouds.march(at, d, 80000, g.f(), 1.8f);
          V3 sky = clouds.skyc(d.z < .002f ? norm(V3(d.x, d.y, .002f)) : d);
          V3 horizon = clouds.skyc(norm(V3(d.x, d.y, .012f)));
          V3 clear(expf(-6e-6f * R.depth), expf(-1.05e-5f * R.depth), expf(-2.0e-5f * R.depth));
          sum += R.L * clear + horizon * (V3(1, 1, 1) - clear) * (1 - R.T) + sky * R.T;
        }
        float* p = &out[((size_t)y * W + x) * 3];
        p[0] = sum.x / 3;
        p[1] = sum.y / 3;
        p[2] = sum.z / 3;
      }
    }
    savebin(work("wing/around_" + std::to_string(k) + ".f32"), out.data(), out.size() * 4);
    printf("surroundings %d of 5, %.0f s\n", k + 1, now() - t0);
  }
}
