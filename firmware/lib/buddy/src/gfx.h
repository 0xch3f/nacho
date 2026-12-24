// Tiny software renderer. No hardware dependencies: runs on the device and in the simulator.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string>

namespace gfx {

struct RGB { uint8_t r, g, b; };
inline RGB hex(uint32_t c) { return {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; }
inline RGB mix(RGB a, RGB b, float t) {
  if (t <= 0) return a;
  if (t >= 1) return b;
  int k = int(t * 256);
  return {uint8_t(a.r + (((b.r - a.r) * k) >> 8)), uint8_t(a.g + (((b.g - a.g) * k) >> 8)), uint8_t(a.b + (((b.b - a.b) * k) >> 8))};
}
inline uint16_t pack(RGB c) { return uint16_t((c.r >> 3) << 11 | (c.g >> 2) << 5 | (c.b >> 3)); }
inline RGB unpack(uint16_t p) {
  uint8_t r = p >> 11, g = (p >> 5) & 63, b = p & 31;
  return {uint8_t(r << 3 | r >> 2), uint8_t(g << 2 | g >> 4), uint8_t(b << 3 | b >> 2)};
}
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float ease(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

struct Glyph { uint32_t off; uint8_t w, h; int8_t x, y; uint16_t adv16; };
struct Font { const uint8_t* data; const Glyph* g; uint8_t ascent, line; };
extern const Font fTitle, fBody, fSmall, fMono;

struct Canvas {
  uint16_t* px;
  int w, h;
  int cx0 = 0, cy0 = 0, cx1, cy1;  // clip
  Canvas(uint16_t* p, int w_, int h_) : px(p), w(w_), h(h_), cx1(w_), cy1(h_) {}

  void clip(int x, int y, int cw, int ch);
  void noClip() { cx0 = cy0 = 0; cx1 = w; cy1 = h; }
  inline bool in(int x, int y) const { return x >= cx0 && y >= cy0 && x < cx1 && y < cy1; }
  inline void set(int x, int y, RGB c) { if (in(x, y)) px[y * w + x] = pack(c); }
  inline void blend(int x, int y, RGB c, float a) {
    if (!in(x, y) || a <= 0.02f) return;
    uint16_t& p = px[y * w + x];
    p = a >= 0.98f ? pack(c) : pack(mix(unpack(p), c, a));
  }
  void rect(int x, int y, int rw, int rh, RGB c, float a = 1);
  void box(float cx, float cy, float hw, float hh, float r, float ang, RGB c, float a = 1);  // rounded, rotated about its centre
  void capsule(float x0, float y0, float x1, float y1, float r0, float r1, RGB c, float a = 1);

  int text(const Font& f, int x, int y, const std::string& s, RGB c, float a = 1);  // y = top; returns end x
  int textC(const Font& f, int cx, int y, const std::string& s, RGB c, float a = 1);
};

int textW(const Font& f, const std::string& s);
std::string fit(const Font& f, const std::string& s, int maxW);  // shortens with an ellipsis
}  // namespace gfx
