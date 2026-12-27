// Runs the rain that rain.h describes.
//
// Every drop depends on the ones before it, so a difference in the last digit of one number gives entirely different
// drops half a minute later. A compiler is normally free to round sums in the way that suits the processor, and that
// is all it takes. So here every rounding is spelled out: muladd(a, x, b) is a x + b rounded once, dividing by a
// constant is written as a multiplication, exp and the like come from same.h, and the Makefile has the compiler take
// each line as it stands. The drops are then those of the film on any computer. "./render.sh check" puts that to the
// test.
#include "rain.h"

#ifdef __FAST_MATH__
#error "Build this file the way the Makefile does, without -ffast-math."
#endif

static float square(float x) { return x * x; }
static float volumeOf(float radius) { return radius * CAP * square(radius); }
static float radiusOf(float volume) { return same::cbrt(volume * (1 / CAP)); }
// 0 up to 0, 1 from 1, and smooth in between. The second one gives 1 minus that, times something.
static float ease(float x) { return square(sat(x)) * (3 - 2 * sat(x)); }
static float easeOff(float x, float times = 1) { return muladd(-square(sat(x)), (3 - 2 * sat(x)) * times, 1); }

// The same noise as n2.
static float noise(float x, float y, uint32_t seed) {
  const int i = (int)floorf(x), j = (int)floorf(y);
  const float fx = x - i, fy = y - j;
  struct Slope {
    float a, b;
    float from(float other) const { return a - other + b; }
  };
  auto corner = [&](int right, int up, int behind) {
    const uint32_t h = hash3(wrapi(i + right, 4096), wrapi(j + up, 4096), behind, seed);
    const float x = fx - right, y = fy - up, z = .5f - behind;
    const int g = h & 15;
    const float a = g < 8 ? x : y, b = g < 4 ? y : g == 12 || g == 14 ? x : z;
    return Slope{g & 1 ? -a : a, g & 2 ? -b : b};
  };
  auto blend = [](float t) { return t * muladd(t, muladd(t, 6, -15), 10) * square(t); };
  const float across = blend(fx), along = blend(fy);
  float side[2];
  for (int z = 0; z < 2; z++) {
    const float a = corner(0, 0, z).from(0), low = muladd(across, corner(1, 0, z).from(a), a);
    const float b = corner(0, 1, z).from(0), rise = muladd(across, corner(1, 1, z).from(b), b - low);
    side[z] = z ? muladd(along, rise, low - side[0]) : muladd(along, rise, low);
  }
  return muladd(side[1], .5f, side[0]);
}

// value of the timeline at this moment; holds the first and last frame outside the film
float Rain::now(Column c) const {
  const double x = t * FPS;
  if (x <= 0) return T->at(0, c);
  if (x >= T->frames - 1) return T->at(T->frames - 1, c);
  const int i = (int)x;
  return muladd((float)(x - i), T->at(i + 1, c) - T->at(i, c), T->at(i, c));
}

float Rain::lognormal(float median, float sigma) {
  const float a = r.f() + 1e-7f, b = r.f();
  return same::exp(sigma * (sqrtf(-2 * same::log(a)) * same::cos(6.2831853f * b))) * median;
}

Drop Rain::make(float u, float v, float radius) {
  Drop d;
  d.u = u;
  d.v = v;
  d.r = radius;
  d.age = 9;
  const float k = sat((radius - .15f) * (1 / 1.2f));
  d.a2 = muladd(k, .13f, .02f) * (r.f() * 2 - 1);
  d.p2 = r.f() * 6.283f;
  d.a3 = muladd(k, .075f, .012f) * (r.f() * 2 - 1);
  d.p3 = r.f() * 6.283f;
  d.contact = muladd(r.f(), 34, 38) * D2R;
  d.dir = 0;
  d.stretch = muladd(r.f(), .10f * k, 1);
  return d;
}

// a drop, with one or two lobes on the bigger ones so they are not perfect circles
void Rain::splat(float u, float v, float radius, float age, float stretch, float dir) {
  Drop d = make(u, v, radius);
  d.age = age;
  if (stretch > 1) {
    d.stretch = stretch;
    d.dir = dir;
  }
  drops.push_back(d);
  if (radius <= .38f || r.f() >= .55f) return;
  const int k = 1 + (r.f() < .4f);
  for (int i = 0; i < k; i++) {
    const float a = r.f() * 6.283f, q = radius * muladd(r.f(), .35f, .55f);
    const float up = muladd(r.f(), .35f, .55f), v2 = radius * same::sin(a);
    const float over = same::cos(a) * muladd(r.f(), .45f, .55f), u2 = radius * 1.25f;
    // the drops that are there from the start were rounded once more
    Drop e = age > 0 ? make(u + over * u2, v + up * v2, q) : make(muladd(over, u2, u), muladd(up, v2, v), q);
    e.age = age;
    e.contact = d.contact * muladd(r.f(), .25f, .85f);
    drops.push_back(e);
  }
}

// Every runner gets a character of its own: how wide its track is, how it narrows, how much it weaves.
void Rain::run(float u, float v, float volume, float speed) {
  Runner h;
  h.u = u;
  h.v = v;
  h.volume = volume;
  h.speed = speed;
  h.seed = r.f() * 1000;
  h.contact = muladd(r.f(), 32, 34) * D2R;
  h.slim = clampf(lognormal(.38f, .45f), .14f, .90f);
  const float q = 5 * r.f();
  h.taper = muladd(q, r.f(), 1.1f);
  h.weave = muladd(r.f(), 1.3f, .35f);
  h.lives = clampf(lognormal(1, .5f), .35f, 3.f);
  h.since = 0;
  h.next = 1 + 2 * r.f();
  h.pinch = .6f;
  h.travelled = h.node = 0;
  h.track = std::make_shared<Track>();
  tracks.push_back(h.track);
  runners.push_back(h);
}

void Rain::init(const Timeline& timeline) {
  T = &timeline;
  for (int i = 0; i < 90000; i++) {
    const float u = muladd(r.f(), 270, -135), v = muladd(r.f(), 360, -180);
    const float density =
        muladd(noise(u * (1 / 38.f), v * (1 / 38.f), 91), .9f, .4f * noise(u * (1 / 11.f), v * (1 / 11.f), 92)) + .5f;
    if (r.f() > density) continue;
    const float q = r.f();
    const float radius = q < .72f    ? lognormal(.085f, .35f)
                         : q < .935f ? lognormal(.19f, .40f)
                         : q < .986f ? lognormal(.46f, .36f)
                                     : lognormal(1.05f, .28f);
    splat(u, v, clampf(radius, .045f, 1.9f), 9);
  }
  for (auto& k : leaks) k.until = START;
  while (t < 0) step(1 / 60.f);
}

void Rain::advanceTo(int f) {
  for (int k = frame + 1; k <= f; k++) {
    const double until = k / (double)FPS;
    while (t < until - 1e-6) step((float)min(1 / 120., until - t));
    t = until;
  }
  frame = max(frame, f);
}

uint64_t Rain::fingerprint() const {
  uint64_t sum = r.s;
  for (const Drop& d : drops)
    for (float x : {d.u, d.v, d.r}) sum = (sum ^ same::bits<uint32_t>(x)) * 0x100000001b3;
  return sum;
}

int Rain::cellAt(float u, float v) {
  const int a = (int)((u + 140) / 4), b = (int)((v + 184) / 4);
  return a < 0 || b < 0 || a >= CU || b >= CV ? -1 : b * CU + a;
}

void Rain::hash() {
  cell.assign(CU * CV, -1);
  chain.assign(drops.size(), -1);
  for (size_t i = 0; i < drops.size(); i++) {
    const int c = cellAt(drops[i].u, drops[i].v);
    if (c < 0) continue;
    chain[i] = cell[c];
    cell[c] = i;
  }
}

void Rain::step(float dt) {
  t += dt;
  const float air = now(AIRSPEED), aoa = now(AOA) * D2R, clock = now(CLOCK);
  fall = now(RAINFALL);
  wind = square(air) * square(1 / 65.f);
  if (clock > 14) wind *= easeOff((clock - 14) * .25f, .55f);
  parked = same::exp(-9 * wind);
  blown = sat(wind * 1.6f);
  // aft with the wind, down with gravity, and up a little when the nose is up
  heading = same::atan2(muladd(same::sin(aoa), wind, -.0733f), same::cos(aoa) * wind);
  letGo = min(1.85f, .64f * same::pow(max(wind, .02f), -.6f));
  held = ease((clock - 1) * .125f);  // as the rain thins out in the cloud, what is left has found places that hold it
  letGo *= muladd(held, 2.6f, 1);

  hash();
  dead.assign(drops.size(), 0);
  const size_t before = drops.size();
  land(dt);
  arrive(dt, clock);

  // heavy drops let go
  for (size_t i = 0; i < before; i++) {
    const Drop& d = drops[i];
    if (d.r <= letGo * muladd(d.p2, .5f / 6.283f, .8f) || d.age <= muladd(blown, .03f - .15f, .15f)) continue;
    if (r.f() >= dt * muladd(blown, 5, 2.6f)) continue;
    run(d.u, d.v, volumeOf(d.r));
    dead[i] = 1;
  }
  for (size_t i = 0; i < runners.size(); i++) move(runners[i], dt);
  meet();
  settle(before);
  dry(dt, clock);
}

// new raindrops, the bigger ones with a few satellites
void Rain::land(float dt) {
  const float expect = fall * (muladd(blown, 1.1f, .9f * held) + 1) * (520 * dt);
  const int landing = (int)expect + (r.f() < expect - (int)expect);
  for (int i = 0; i < landing; i++) {
    const float u = muladd(r.f(), 270, -135), v = muladd(r.f(), 360, -180), q = r.f();
    float radius = q < .70f                          ? lognormal(.13f, .42f)
                   : q < muladd(-blown, .06f, .945f) ? lognormal(.36f, .36f)
                                                     : lognormal(.92f, .25f);
    radius = clampf(radius, .05f, 1.7f) * muladd(-blown, .22f, 1);
    if (radius > letGo * (1 + r.f()) && r.f() < blown) {  // too heavy for this wind: it never comes to rest
      run(u, v, volumeOf(radius), 400 * wind);
      continue;
    }
    splat(u, v, radius, 0, 1 + muladd(r.f(), .9f, .25f) * sat(muladd(wind, 1.6f, .12f)), -heading);
    if (radius > .5f)
      for (int k = 0; k < 4; k++) {
        const float s = radius * muladd(r.f(), 2.2f, 1.5f), b = r.f() * 6.283f,
                    q = radius * muladd(r.f(), .16f, .10f);
        const float c = same::cos(b), still = c * s, inWind = muladd(fabsf(c), -1.6f * s, -still);
        Drop e = make(muladd(blown, inWind, still + u), muladd(same::sin(b), s, v), q);
        e.age = 0;
        drops.push_back(e);
      }
  }
}

// water from outside the window: down from the roof when parked, out of the seal at the front edge at speed
void Rain::arrive(float dt, float clock) {
  for (auto& k : leaks) {
    if (t >= k.until) {
      k.v = muladd(r.f(), 350, -175);
      k.rate = lognormal(3.2f, .9f);
      k.until = t + .8f + 5 * r.f();
    }
    const float rate = min(k.rate, 12.f), push = same::pow(wind, .8f);
    const float often = clock > 12 ? dt * muladd(rate, fall * push, .02f * easeOff((clock - 17) * (1 / 5.f)))
                                   : dt * fall * (rate * push);
    if (r.f() >= often) continue;
    const float usual = muladd(sat((wind - .15f) * (1 / .7f)), .74f - 1.45f, 1.45f);
    const float a = clampf(lognormal(usual, .30f), .35f, 2.2f);
    run(134, muladd(r.f() - .5f, 1.2f, k.v), volumeOf(a), 200 * wind);
  }
  if (r.f() < 2.8f * dt * (fall * parked)) {
    const float u = -128 + 256 * r.f(), a = clampf(lognormal(1.75f, .20f), 1.4f, 2.5f);
    run(u, 178, volumeOf(a));
  }
}

void Rain::move(Runner& h, float dt) {
  float size = radiusOf(h.volume);
  // The glass holds some places more than others, and the air near it is never steady.
  const float grip =
      muladd(noise(h.u * (1 / 2.1f), h.v * (1 / 2.1f), 18), .4f, noise(h.u * (1 / 6.5f), h.v * (1 / 6.5f), 17));
  const float gust = muladd(noise((float)t * 5, h.seed, 19), .55f, .35f * noise((float)t * 17, h.seed, 20)) + 1;
  // gravity moves the bigger drops, and more slowly where the glass holds them
  const float creep = same::pow(max(0.f, size - .42f), 1.15f);
  const float loose = muladd(muladd(grip, .9f, .5f), 1.25f, .12f);
  float want = loose < .06f ? parked * (34 * .06f) * creep : min(loose, 1.7f) * creep * (34 * parked);
  // the wind moves them all, once it is strong enough for their size
  const float blow = 2000 * size * (sqrtf(sqrtf(size)) * max(0.f, wind - .10f / size));
  want = muladd(clampf(muladd(grip, 1.1f, .75f), .10f, 1.9f), blow, want);
  want = min(want * gust, 3000.f);
  const float lagParked = muladd(size, .02f, .045f), lagBlown = muladd(size + 1, .012f, -lagParked);
  h.speed = muladd(want - h.speed, 1 - same::exp(-dt / muladd(blown, lagBlown, lagParked)), h.speed);

  const float way = h.speed * dt;
  const int steps = 1 + (int)(way / muladd(size, .35f, .05f));
  const float ds = way / steps, calm = h.weave * muladd(blown, .26f - 1.35f, 1.35f);
  for (int k = 1; k <= steps && h.volume > 0; k++) {
    const double when = t - dt + dt * (k / (double)steps);
    const float large = noise(h.u * (1 / 8.5f), h.v * (1 / 5.f), 23);
    const float middle = noise(h.u * (1 / 2.8f), muladd(h.v, 1 / 2.6f, h.seed), 24);
    const float small = noise(muladd(h.u, 1 / 1.3f, h.seed), h.v * (1 / 1.3f), 25);
    const float a = muladd(muladd(small, .12f, muladd(large, .42f, .24f * middle)), calm, heading);
    const float c = same::cos(a), s = same::sin(a);
    h.u -= c * ds;
    h.v += s * ds;
    h.since += ds;
    h.travelled += ds;
    sweep(h, size, c, s);
    size = radiusOf(h.volume);
    if (h.travelled - h.node > muladd(size, .30f, .12f) || h.track->p.empty()) layNode(h, size, when);
    if (h.since > h.next) leaveBead(h, size, a);
    h.past.push_back({when, h.u, h.v, size, h.speed});
  }
  h.volume *= muladd(-dt, .10f, 1);
  size_t old = 0;
  while (old + 2 < h.past.size() && h.past[old + 1].t < t - 1.2f * SHUTTER) old++;
  h.past.erase(h.past.begin(), h.past.begin() + old);
}

// Take in everything in the way. Two drops that join meet in the middle, so a runner jerks towards what it hits.
// c and s are the cosine and sine of its direction.
void Rain::sweep(Runner& h, float size, float c, float s) {
  const int R = (int)ceilf((size + 2) / 4), ca = (int)((h.u + 140) / 4), cb = (int)((h.v + 184) / 4);
  for (int b = max(0, cb - R); b <= min(CV - 1, cb + R); b++)
    for (int a = max(0, ca - R); a <= min(CU - 1, ca + R); a++)
      for (int i = cell[b * CU + a]; i >= 0; i = chain[i]) {
        if (dead[i]) continue;
        const float x = drops[i].u - h.u, y = drops[i].v - h.v, rs = drops[i].r;
        if (drops[i].age < .3f && muladd(c, -x, s * y) < 0) continue;  // a bead it has just left behind
        if (muladd(x, x, y * y) >= square(muladd(rs, .55f, .98f * size))) continue;
        const float add = volumeOf(rs), w = .8f * add / (h.volume + add);
        h.u = muladd(x, w, h.u);
        h.v = muladd(y, w, h.v);
        h.volume += add;
        dead[i] = 1;
      }
}

void Rain::layNode(Runner& h, float size, double when) {
  const float s = h.travelled;
  const float ragged = muladd(noise(s * (1 / 7.f), h.seed, 31), .55f, .35f * noise(s * (1 / 1.9f), h.seed, 32));
  const float width = h.slim * muladd(blown, .80f - 1.15f, 1.15f) * (size * max(.25f, 1 + ragged));
  // halfway between two beads the water pinches off first
  const float half = same::sin((float)M_PI * sat(h.since / h.next));
  const float lasts = muladd(blown, .46f - 1.5f, 1.5f) * h.lives *
                      (muladd(-square(half), h.pinch, 1) * max(.3f, muladd(noise(s / 4, h.seed, 33), .5f, 1)));
  const float steep = same::tan(muladd(h.contact, 14, 15) * (.5f * D2R));
  h.track->p.push_back({h.u, h.v, width, steep, lasts, when});
  h.volume = muladd(h.node - s, square(width) * (.35f * steep), h.volume);
  h.node = s;
}

void Rain::leaveBead(Runner& h, float size, float a) {
  h.since = 0;
  h.next = .5f * (size + 1) * clampf(lognormal(muladd(blown, 3.4f - 2.2f, 2.2f), .8f), .8f, 20.f);
  h.pinch = muladd(r.f(), .60f, .30f);
  const auto& p = h.track->p;
  if (p.size() < 4) return;
  const auto& at = p[p.size() - 4];
  const float part = r.f() < .25f ? muladd(r.f(), .14f, .22f) : muladd(r.f(), .13f, .09f);
  const float bead = clampf(size * muladd(blown, .8f - 1, 1) * part, .055f, .36f);
  Drop d = make(at.u, muladd(r.f() - .5f, .8f * at.width, at.v), bead);
  d.age = 0;
  d.stretch = muladd(r.f(), 1.4f, 1.3f);
  d.dir = -a;
  h.volume = muladd(-CAP * bead, square(bead), h.volume);
  drops.push_back(d);
  if (r.f() < .4f) {
    const float v = muladd(r.f() - .5f, 1.3f * size, at.v), u = muladd(size, r.f() - .5f, at.u);
    Drop e = make(u, v, max(.05f, bead * .45f));
    e.age = 0;
    drops.push_back(e);
  }
}

// runners that touch become one, and those that are too small or have left the pane end here. Their tracks stay.
void Rain::meet() {
  for (size_t i = 0; i < runners.size(); i++)
    for (size_t j = i + 1; j < runners.size(); j++) {
      Runner &p = runners[i], &q = runners[j];
      if (p.volume <= 0 || q.volume <= 0) continue;
      const float ri = radiusOf(p.volume), rj = radiusOf(q.volume);
      if (same::hypot(p.u - q.u, p.v - q.v) >= .85f * (ri + rj)) continue;
      Runner &big = ri > rj ? p : q, &small = ri > rj ? q : p;
      big.volume += small.volume;
      small.volume = 0;
    }
  const float least = max(.19f, .50f * parked);
  for (size_t i = 0; i < runners.size();) {
    Runner& h = runners[i];
    const float size = h.volume > 0 ? radiusOf(h.volume) : 0;
    const bool stops = h.volume > 0 && (size < least || (h.speed < 2 && h.travelled > 1));
    if (h.volume > 0 && h.u > -139 && fabsf(h.v) < 184 && !stops) {
      i++;
      continue;
    }
    release(h);
    if (stops) {  // it is a drop again
      Drop d = make(h.u, h.v, size);
      d.stretch = 1.35f;
      d.dir = -heading;
      d.contact = h.contact;
      d.age = .06f;
      drops.push_back(d);
    }
    if (i + 1 < runners.size()) runners[i] = std::move(runners.back());
    runners.pop_back();
  }
}

// The drop was drawn narrowing into its track. Without it, that shape becomes part of the track.
void Rain::release(Runner& h) {
  const float size = h.past.empty() ? 0 : h.past.back().size, reach = h.taper * size, share = 1 / reach;
  float d = 0, u = h.u, v = h.v;
  auto& p = h.track->p;
  for (size_t i = p.size(); i-- > 0;) {
    d += same::hypot(p[i].u - u, p[i].v - v);
    u = p[i].u;
    v = p[i].v;
    if (d > reach) break;
    p[i].width = max(p[i].width, narrowing(d * share, size, p[i].width));
  }
}

// new drops merge with what they land on
void Rain::settle(size_t before) {
  for (size_t i = before; i < drops.size(); i++) {
    const int c = cellAt(drops[i].u, drops[i].v);
    if (c < 0) continue;
    for (int j = cell[c]; j >= 0; j = chain[j]) {
      if (dead[j]) continue;
      Drop &a = drops[i], &b = drops[j];
      const float x = b.u - a.u, y = b.v - a.v;
      if (muladd(x, x, y * y) >= square((b.r + a.r) * .8f)) continue;
      const float vb = volumeOf(b.r), both = muladd(square(a.r), a.r * CAP, vb), w = vb / both;
      a.u = muladd(x, w, a.u);
      a.v = muladd(y, w, a.v);
      a.r = radiusOf(both);
      a.stretch = muladd(1 - w, a.stretch - 1, 1);
      dead[j] = 1;
    }
  }
}

// drop what is gone from the lists; above the clouds the glass slowly dries
void Rain::dry(float dt, float clock) {
  const float shrink = clock > 15 ? muladd(-dt, .030f, 1) : 1;
  dead.resize(drops.size(), 0);
  size_t n = 0;
  for (size_t i = 0; i < drops.size(); i++)
    if (!dead[i] && drops[i].u > -139) {
      drops[n] = drops[i];
      drops[n].age += dt;
      drops[n].r *= shrink;
      if (drops[n].r > .05f) n++;
    }
  drops.resize(n);
  for (auto& k : tracks) {
    size_t old = 0;
    while (old < k->p.size() && k->p[old].laid + k->p[old].lasts < t - SHUTTER) old++;
    if (old > 200 || old == k->p.size()) k->p.erase(k->p.begin(), k->p.begin() + old);
  }
  n = 0;
  for (auto& k : tracks)
    if (k.use_count() > 1 || !k->p.empty()) tracks[n++] = k;
  tracks.resize(n);
}
