// Contact sheet: every kind of buddy (rows) at moments through every pose (columns).
#include <cstdio>
#include <vector>
#include "../firmware/lib/buddy/src/pet.h"
int main() {
  const int CW = 120, CH = 90, NX = 12, NY = 3; std::vector<uint16_t> b(CW * NX * CH * NY); gfx::Canvas c(b.data(), CW * NX, CH * NY);
  c.rect(0, 0, c.w, c.h, BG);
  const char* P[] = {"claude", "codex", "gemini"};
  struct { Pose p; float t, pt; } S[] = {{Pose::Idle, 1.5f, 9}, {Pose::Work, 1.7f, 9}, {Pose::Ask, .2f, 3}, {Pose::Done, 1, .22f}, {Pose::Done, 2, 2}, {Pose::Fail, 1, .3f}, {Pose::Fail, 2, 3}, {Pose::Sleep, 3, 9}, {Pose::Listen, 1, 3}, {Pose::Think, 1, 3}, {Pose::Read, 1, 3}, {Pose::Idle, 1.1f, 3}};
  for (int j = 0; j < NY; j++) for (int i = 0; i < NX; i++) {
    PetFrame f{}; f.x = i * CW + 60; f.y = j * CH + 78; f.size = 44; f.pose = S[i].p; f.t = S[i].t; f.poseT = S[i].pt; f.room = 52; f.level = .8f; f.question = j == 1; f.fresh = true; f.kids = i == 1 ? j : 0; f.dizzy = i == 11; f.lookX = .5f;
    c.rect(i * CW + 6, j * CH + 78, CW - 12, 1, FAINT); drawPet(c, lookFor(P[j], i == 0 ? j : 0), f);
  }
  printf("P6 %d %d 255\n", c.w, c.h); for (auto p : b) { auto q = gfx::unpack(p); putchar(q.r); putchar(q.g); putchar(q.b); }
}
