// The buddies are terminal cursors with eyes. Personality comes from movement, not decoration.
#pragma once
#include "gfx.h"

// The whole palette: buddies are orange, words are white, side notes are grey.
// Values are ones the 16-bit screen can show exactly, so the greys stay neutral.
static const gfx::RGB BG = {8, 8, 8}, FG = {255, 255, 255}, DIM = {181, 182, 181}, FAINT = {57, 56, 57}, PET = {255, 170, 24};

enum class Species : uint8_t { Block, Hollow, Twin };  // Claude, Codex, Gemini
enum class Pose : uint8_t { Idle, Work, Ask, Done, Fail, Sleep, Listen, Think, Read };

struct PetLook { Species species; float wide, tall; };  // agents of one kind differ in build, not colour

struct PetFrame {
  float x, y;         // where it stands
  float size;         // height in pixels
  Pose pose;
  float t;            // seconds, free running
  float poseT;        // seconds since the pose began
  float room = 0;     // how far it may roam either side while working
  float lookX = 0, lookY = 0;  // gaze, -1..1
  float phase = 0;    // keeps neighbours out of step
  float dizzy = 0;    // 0..1 after being shaken
  float level = 0;    // 0..1 mic level while listening
  float kick = 0;     // 0..1 extra hop
  int kids = 0;       // helpers tagging along
  bool question = false;  // Ask: "?" instead of "!"
  bool fresh = true;      // Done: not noticed yet
};

PetLook lookFor(const std::string& provider, int variant);
void drawPet(gfx::Canvas& c, const PetLook& look, const PetFrame& f);
