#pragma once
#include "../firmware/lib/buddy/src/gfx.h"
#ifndef HD
#define HD 8
#endif
namespace gfx {
struct BigGlyph { uint32_t off; int16_t w, h, x, y; };
struct BigFont { const Font* base; const uint8_t* data; const BigGlyph* g; };
extern const BigFont BIG[];
}  // namespace gfx
