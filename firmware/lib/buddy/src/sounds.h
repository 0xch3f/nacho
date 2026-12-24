// Nacho's voice, baked by tools/make_sounds.py. Indexed by Sfx.
#pragma once
#include <cstddef>
#include <cstdint>
struct Sound { const int16_t* d; size_t n; };
constexpr uint32_t SOUND_HZ = 20000;
extern const Sound SOUNDS[];
