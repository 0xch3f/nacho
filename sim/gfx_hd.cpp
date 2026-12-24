// Drop-in replacement for gfx.cpp that draws every shape and letter HD times larger, for video.
// Canvas keeps its 240x135 coordinates; its buffer must be HD times that each way.
#include "gfx_hd.h"
#include <algorithm>
namespace gfx {
static inline int fl(float v) { return (int)floorf(v); }
static inline void put(Canvas& c, int x, int y, RGB col, float a) {  // x and y in large pixels
  if (a <= .004f) return;
  uint16_t& p = c.px[y * c.w * HD + x];
  p = a >= .996f ? pack(col) : pack(mix(unpack(p), col, a));
}

void Canvas::clip(int x, int y, int cw, int ch) {
  cx0 = std::max(0, x); cy0 = std::max(0, y); cx1 = std::min(w, x + cw); cy1 = std::min(h, y + ch);
}
void Canvas::rect(int x, int y, int rw, int rh, RGB c, float a) {
  int x0 = std::max(x, cx0) * HD, x1 = std::min(x + rw, cx1) * HD, y1 = std::min(y + rh, cy1) * HD;
  for (int j = std::max(y, cy0) * HD; j < y1; j++)
    for (int i = x0; i < x1; i++) put(*this, i, j, c, a);
}
void Canvas::box(float cx, float cy, float hw, float hh, float r, float ang, RGB c, float a) {
  if (hw <= 0 || hh <= 0) return;
  cx *= HD; cy *= HD; hw *= HD; hh *= HD; r *= HD;
  r = std::min(r, std::min(hw, hh));
  float cs = cosf(ang), sn = sinf(ang), ex = fabsf(cs) * hw + fabsf(sn) * hh + 1, ey = fabsf(sn) * hw + fabsf(cs) * hh + 1;
  for (int j = std::max(fl(cy - ey), cy0 * HD); j <= std::min(fl(cy + ey), cy1 * HD - 1); j++)
    for (int i = std::max(fl(cx - ex), cx0 * HD); i <= std::min(fl(cx + ex), cx1 * HD - 1); i++) {
      float px_ = i + .5f - cx, py = j + .5f - cy;
      float dx = fabsf(px_ * cs + py * sn) - hw + r, dy = fabsf(py * cs - px_ * sn) - hh + r;
      float d = dx > 0 && dy > 0 ? r - sqrtf(dx * dx + dy * dy) : r - std::max(dx, dy);
      if (d > -.5f) put(*this, i, j, c, a * std::min(d + .5f, 1.f));
    }
}
void Canvas::capsule(float x0, float y0, float x1, float y1, float r0, float r1, RGB c, float a) {
  x0 *= HD; y0 *= HD; x1 *= HD; y1 *= HD; r0 *= HD; r1 *= HD;
  float dx = x1 - x0, dy = y1 - y0, L = dx * dx + dy * dy + 1e-6f, m = std::max(r0, r1) + 1;
  for (int j = std::max(fl(std::min(y0, y1) - m), cy0 * HD); j <= std::min(fl(std::max(y0, y1) + m), cy1 * HD - 1); j++)
    for (int i = std::max(fl(std::min(x0, x1) - m), cx0 * HD); i <= std::min(fl(std::max(x0, x1) + m), cx1 * HD - 1); i++) {
      float px_ = i + .5f - x0, py = j + .5f - y0, t = clampf((px_ * dx + py * dy) / L, 0, 1);
      float ex = px_ - dx * t, ey = py - dy * t, d = r0 + (r1 - r0) * t - sqrtf(ex * ex + ey * ey) + .5f;
      if (d > 0) put(*this, i, j, c, a * std::min(d, 1.f));
    }
}

static inline int idx(const std::string& s, size_t& i) {  // ASCII plus the ellipsis; anything else becomes '?'
  uint8_t c = s[i];
  if (c < 128) return c >= 32 && c < 127 ? c - 32 : '?' - 32;
  bool ell = c == 0xE2 && i + 2 < s.size() && (uint8_t)s[i + 1] == 0x80 && (uint8_t)s[i + 2] == 0xA6;
  while (i + 1 < s.size() && ((uint8_t)s[i + 1] & 0xC0) == 0x80) i++;
  return ell ? 95 : '?' - 32;
}
int Canvas::text(const Font& f, int x, int y, const std::string& s, RGB c, float a) {
  const BigFont* bf = BIG;
  while (bf->base != &f) bf++;
  int X = x * 16;
  for (size_t i = 0; i < s.size(); i++) {
    int id = idx(s, i);
    const BigGlyph& g = bf->g[id];
    int gx = X * HD / 16 + g.x, gy = y * HD + g.y;
    for (int j = 0, k = 0; j < g.h; j++)
      for (int q = 0; q < g.w; q++, k++) {
        int px_ = gx + q, py = gy + j;
        if (px_ >= cx0 * HD && px_ < cx1 * HD && py >= cy0 * HD && py < cy1 * HD) put(*this, px_, py, c, a * bf->data[g.off + k] / 255.f);
      }
    X += f.g[id].adv16;
  }
  return (X + 8) / 16;
}
int textW(const Font& f, const std::string& s) {
  int X = 0;
  for (size_t i = 0; i < s.size(); i++) X += f.g[idx(s, i)].adv16;
  return (X + 8) / 16;
}
int Canvas::textC(const Font& f, int cx, int y, const std::string& s, RGB c, float a) { return text(f, cx - textW(f, s) / 2, y, s, c, a); }
std::string fit(const Font& f, const std::string& s, int maxW) {
  if (textW(f, s) <= maxW) return s;
  std::string r = s;
  while (!r.empty() && textW(f, r + "\u2026") > maxW) r.pop_back();
  while (!r.empty() && r.back() == ' ') r.pop_back();
  return r + "\u2026";
}
}  // namespace gfx
