#include "pet.h"
#include <algorithm>
using namespace gfx;

static float hash(float n) { float v = sinf(n * 12.9898f) * 43758.547f; return v - floorf(v); }

PetLook lookFor(const std::string& p, int v) {
  static const float build[][2] = {{1, 1}, {1.22f, .80f}, {.82f, 1.10f}, {1.05f, .68f}, {.9f, .9f}, {1.3f, .95f}};
  const float* b = build[v % 6];
  return {p == "codex" ? Species::Hollow : p == "gemini" ? Species::Twin : Species::Block, b[0], b[1]};
}

namespace {
constexpr float PI_ = 3.14159265f;

struct Body {  // a box that can lean, squash and spin; u and v run -1..1 across it
  float cx, cy, hw, hh, ang;
  void at(float u, float v, float& x, float& y) const {
    float a = u * hw, b = v * hh, c = cosf(ang), s = sinf(ang);
    x = cx + a * c - b * s; y = cy + a * s + b * c;
  }
};

enum class Eye { Open, Wide, Happy, Shut, Cross, Dizzy };

void eye(Canvas& c, const Body& b, float u, float v, float h, Eye e, RGB col, float t) {
  float x, y, w = std::max(.9f, h * .052f), H = std::max(1.5f, h * .105f), th = std::max(.7f, h * .026f);
  b.at(u, v, x, y);
  float cs = cosf(b.ang), sn = sinf(b.ang);
  auto line = [&](float x0, float y0, float x1, float y1) { c.capsule(x + x0 * cs - y0 * sn, y + x0 * sn + y0 * cs, x + x1 * cs - y1 * sn, y + x1 * sn + y1 * cs, th, th, col); };
  float r = w * 1.35f;
  switch (e) {
    case Eye::Open: c.box(x, y, w, H, w * .9f, b.ang, col); break;
    case Eye::Wide: c.box(x, y, w * 1.25f, H * 1.2f, w * 1.1f, b.ang, col); break;
    case Eye::Shut: line(-r * .8f, 0, r * .8f, 0); break;
    case Eye::Happy: line(-r, r * .55f, 0, -r * .55f); line(0, -r * .55f, r, r * .55f); break;
    case Eye::Cross: line(-r, -r, r, r); line(r, -r, -r, r); break;
    case Eye::Dizzy: c.box(x + cosf(t * 11) * w * 1.3f, y + sinf(t * 11) * w * 1.3f, w, w, w, 0, col); break;
  }
}
}  // namespace

void drawPet(Canvas& c, const PetLook& k, const PetFrame& f) {
  float t = f.t + f.phase, h = f.size * k.tall, w = f.size * .64f * k.wide, x = f.x;
  float sy = 1 + .018f * sinf(t * 2.4f), hop = 0, ang = 0, lx = f.lookX, ly = f.lookY;
  bool blink = fmodf(t, 3.9f) < .12f || (fmodf(t, 3.9f) > .26f && fmodf(t, 3.9f) < .36f && hash(floorf(t / 3.9f)) > .65f);
  Eye e = Eye::Open;
  RGB col = PET;
  float gone = 0;                       // how far through a carriage return

  switch (f.pose) {
    case Pose::Idle: {
      float q = fmodf(t, 7.3f);
      if (q < .42f) hop = sinf(q / .42f * PI_) * .16f; else if (q < .54f) sy = .90f;
      break;
    }
    case Pose::Work: {                  // types its way along the line, then snaps back
      float T = 3.4f + .8f * hash(f.phase), q = fmodf(t, T) / T, p;
      if (q < .90f) {
        float n = 13, s = q / .90f * n, i = floorf(s), r = s - i;
        p = (i + ease(r * 2.4f)) / n; sy = 1 - .06f * sinf(clampf(r * 2.4f, 0, 1) * PI_); hop = .035f * sinf(clampf(r * 2.4f, 0, 1) * PI_);
        lx = .75f; ly = .25f;
      } else { gone = (q - .90f) / .10f; p = 1 - ease(gone); sy = 1 - .20f * sinf(gone * PI_); lx = -1; ly = 0; }
      float half = w * .5f, left = f.x - f.room, x0 = left + half;
      x = x0 + (2 * f.room - w) * p;
      if (f.room <= half) x = f.x;
      float n0 = floorf(t / T), X = left, end = x - half - 4, Y = f.y - h * .52f;   // what it has written so far
      for (int i = 0; i < 24 && X < end; i++) {
        float L = 3 + floorf(hash(n0 * 7 + i) * 4) * 3;
        c.box((X + std::min(X + L, end)) / 2, Y, (std::min(X + L, end) - X) / 2, 1.1f, 1, 0, DIM, 1 - gone);
        X += L + 4;
      }
      for (int m = 0; m < std::min(f.kids, 3); m++) {                                // helpers scurry along behind
        float mh = std::max(6.f, f.size * .20f), mx = x - half - 7 - m * (mh + 2), up = fabsf(sinf(t * 9 + m * 1.1f)) * mh * .45f;
        if (mx < left + mh * .3f) mx = left + mh * .3f + m * 2;
        c.box(mx, f.y - mh * .5f - up, mh * .36f, mh * .5f, 1, 0, PET);
        for (int s = -1; s <= 1; s += 2) c.box(mx + .5f + s * mh * .15f, f.y - mh * .62f - up, .55f, 1, .3f, 0, BG);
      }
      break;
    }
    case Pose::Ask: {
      float q = fmodf(f.t, .92f) / .92f;
      hop = q < .5f ? sinf(q * 2 * PI_) * .26f : 0; sy = q < .5f ? 1.05f : 1 - .13f * sinf((q - .5f) * 2 * PI_) * (1 - q) * 2;
      e = Eye::Wide; lx = ly = 0; break;
    }
    case Pose::Done:
      if (f.poseT < .62f) { float q = f.poseT / .62f; hop = sinf(q * PI_) * .62f; ang = ease(q) * 2 * PI_; }   // a flip
      else if (f.poseT < .78f) sy = .80f;
      if (f.poseT < 4 || fmodf(t, 5) < 1.2f) e = Eye::Happy;
      break;
    case Pose::Fail: {                  // keels over
      float q = clampf(f.poseT / .55f, 0, 1); q = q < .7f ? (q / .7f) * (q / .7f) : 1 - .10f * sinf((q - .7f) / .3f * PI_);
      ang = q * PI_ / 2; e = Eye::Cross; sy = 1;
      if (fmodf(t, 4.7f) < .14f) hop = .03f;
      break;
    }
    case Pose::Sleep: {                 // settles into an underscore, and peeks now and then
      float q = fmodf(t, 11), up = q < 1.5f && f.poseT > 4 ? ease(q * 5) * ease((1.5f - q) * 5) : 0;
      sy = 1 + (.13f + .40f * up - 1) * ease(f.poseT * 2.2f);
      if (up < .1f) { float g = .5f + .5f * sinf(t * 2.6f); col = mix(FAINT, PET, ease(g * 1.4f)); }
      lx = q < .75f ? -1 : 1; break;
    }
    case Pose::Listen: sy = 1 + .42f * f.level; e = Eye::Wide; lx = 0; ly = -.2f; ang = .03f * sinf(t * 2); break;
    case Pose::Think: lx = sinf(t * 2.2f); ly = -1; sy = 1 + .03f * sinf(t * 7); break;
    case Pose::Read: ly = f.lookY ? f.lookY : .5f; lx = -.3f + .6f * sinf(t * 1.6f); break;
  }
  if (f.dizzy > .02f) { ang += .34f * f.dizzy * sinf(f.t * 13); e = Eye::Dizzy; }
  hop += f.kick * .28f;
  if (blink && (e == Eye::Open || e == Eye::Wide)) e = Eye::Shut;

  float hh = h * .5f * sy, hw = w * .5f / sqrtf(clampf(sy, .5f, 1.6f)), stand = f.pose == Pose::Done ? hh : fabsf(cosf(ang)) * hh + fabsf(sinf(ang)) * hw;
  float face = std::min(h, w * 1.6f), r = std::max(1.f, f.size * .055f), lean = f.pose == Pose::Done || f.pose == Pose::Fail ? 0 : ang * hh;
  bool flat = hh < f.size * .13f;       // too thin for a face
  int parts = k.species == Species::Twin ? 2 : 1;
  for (int i = 0; i < parts; i++) {
    float side = parts == 2 ? (i ? 1.f : -1.f) : 0, beat = parts == 2 ? sinf(t * 2.4f + i * 1.9f) * .02f : 0;
    float off = side * hw * .56f, hw1 = parts == 2 ? hw * .44f : hw, s = f.pose == Pose::Ask && i ? hop * .55f : hop + beat * (f.pose != Pose::Fail);
    Body b{x + off * cosf(ang) + lean, f.y - stand - std::max(0.f, s) * f.size + off * sinf(ang), hw1, hh, ang};
    c.box(b.cx, b.cy, b.hw, b.hh, std::min(r, b.hh), ang, col);
    RGB ink = BG;
    if (k.species == Species::Hollow && !flat) {
      float th = std::max(1.5f, f.size * .062f);
      c.box(b.cx, b.cy, b.hw - th, b.hh - th, std::max(.5f, r - th * .5f), ang, BG); ink = col;
    }
    if (flat) continue;
    bool hollow = k.species == Species::Hollow;
    float v = -.30f + ly * .13f, g = lx * (hollow ? .15f : .20f), gap = hollow ? .37f : .42f;
    if (parts == 2) eye(c, b, lx * .22f, v, face, e, ink, f.t);
    else for (int q = -1; q <= 1; q += 2) eye(c, b, q * gap + g, v, face, e, ink, f.t);
  }

  float top = f.y - 2 * hh - hop * f.size;
  if (f.pose == Pose::Ask) c.textC(f.size > 38 ? fTitle : fBody, (int)x, (int)(top - (f.size > 38 ? 25 : 20)), f.question ? "?" : "!", FG);
  if (f.pose == Pose::Done && f.fresh && f.poseT > .8f) {   // tick, drawn stroke by stroke
    float q = clampf((f.poseT - .8f) * 5, 0, 2), z = std::max(3.f, f.size * .10f), X = x - z * .3f, Y = f.y - h - z * 1.6f;
    c.capsule(X - z, Y, X - z + z * std::min(q, 1.f), Y + z * std::min(q, 1.f), 1, 1, PET);
    if (q > 1) c.capsule(X, Y + z, X + z * 1.8f * (q - 1), Y + z - z * 2 * (q - 1), 1, 1, PET);
  }
  if (f.pose == Pose::Think) for (int i = 0; i < 3; i++) c.box(x + (i - 1) * 7, top - 9 - 2.5f * std::max(0.f, sinf(f.t * 7 - i * .9f)), 1.5f, 1.5f, .8f, 0, PET);
}
