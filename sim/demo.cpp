// A scripted tour, written to stdout as raw 1920x1080 rgb565 frames. Built and run by tools/make_demo.py.
//   build/demo                          20 fps, for the README's GIF
//   build/demo <sounds.txt> <voice.txt> 60 fps and a longer tour; logs "frame sound" lines
#include <cstdio>
#include <vector>
#include "../firmware/lib/buddy/src/ui.h"
#include "gfx_hd.h"
static int frame = 0; static bool showing = true; static FILE* cues = nullptr;
struct H : Host { void send(const std::string&) override {} void sfx(Sfx s) override { if (cues && showing) fprintf(cues, "%d %d\n", frame, (int)s); } void micStart() override {} void micStop() override {} void volume(int) override {} };
int main(int argc, char** argv) {
  static uint16_t A[240 * 135 * HD * HD]; H h; Ui u(h); uint32_t t = 1000; u.setBattery(82);
  const bool full = argc > 2; const int fps = full ? 60 : 20; int step = 0;
  std::vector<float> voice; size_t said = 0;  // loudness of the spoken clip, one value per frame
  if (full) { cues = fopen(argv[1], "w"); FILE* f = fopen(argv[2], "r"); float v; while (f && fscanf(f, "%f", &v) == 1) voice.push_back(v); if (f) fclose(f); }
  float gx = 0, gz = 1; bool shaking = false;
  auto msg = [&](const std::string& s) { u.onLine(s.data(), s.size()); };
  auto run = [&](float sec, bool show = true) {
    showing = show;
    for (int i = 0; i < sec * fps; i++) {
      step++; t += step * 1000 / fps - (step - 1) * 1000 / fps; u.setLink(2); u.tick(t); u.motion(gx, 0, shaking ? (i / 3 % 2 ? 2.4f : .1f) : gz);
      if (u.recording()) u.micLevel(!full ? .1f + .6f * fabsf(sinf(t * .011f) * sinf(t * .0037f)) : said < voice.size() ? voice[said++] : 0, true);
      if (!show) continue;
      gfx::Canvas c(A, 240, 135); u.draw(c); frame++;
      float l = u.backlight();
      if (l < .99f) for (auto& p : A) { auto q = gfx::unpack(p); p = gfx::pack({uint8_t(q.r * l), uint8_t(q.g * l), uint8_t(q.b * l)}); }
      fwrite(A, 2, sizeof A / 2, stdout);
    }
    showing = true;
  };
  auto st = [&](const char* a, const char* b, const char* c, int kids) { char s[900]; snprintf(s, sizeof s, R"~({"t":"state","now":1798054200,"tz":0,"agents":[{"id":"1","p":"claude","n":"my-app","s":"%s","a":"Editing login.ts","m":"Login works on mobile now","v":0,"k":%d,"say":2},{"id":"2","p":"codex","n":"chess-bot","s":"%s","a":"$ npm test","m":"All 42 tests pass","v":1,"say":2},{"id":"3","p":"gemini","n":"blog","s":"%s","a":"Reading index.md","m":"Couldn't reach the server","v":2,"say":2}]})~", a, kids, b, c); msg(s); };
  auto key = [&](char c) { u.key({KeyCode::Char, c, true}); u.key({KeyCode::Char, c, false}); };
  run(2.6);
  st("work", "work", "work", 2); run(2.4);
  st("work", "done", "work", 2); run(2); st("work", "work", "work", 2); run(.5);
  msg(R"~({"t":"ask","id":"a","ag":"2","kind":"approve","title":"Run a command?","body":"npm install && npm run build"})~"); run(2); key('y'); run(.8);
  msg(R"~({"t":"ask","id":"b","ag":"1","kind":"choice","title":"Question","body":"Where should the site live?","opts":[["Cloudflare Pages","Recommended. Deploys on every push"],["GitHub Pages","Already has the repo"],["Self-host","Most control"]]})~"); run(1.4); key('.'); run(1.1); key('1'); run(.6);
  if (full) { msg(R"~({"t":"ask","id":"c","ag":"3","kind":"approve","title":"Run a command?","body":"git push --force"})~"); run(2); key('n'); run(1.2); st("work", "work", "fail", 2); run(2.4); st("work", "work", "work", 2); key('/'); run(.8); }
  u.key({KeyCode::Talk, 0, true}); if (cues) fprintf(cues, "%d voice\n", frame);
  run(full ? voice.size() / (float)fps + .3f : 2.2f); u.key({KeyCode::Talk, 0, false}); run(.7); msg(R"~({"t":"heard","id":1,"text":"Also add tests for the empty state."})~"); run(1.5); u.key({KeyCode::Enter, 0, true}); run(full ? 1 : .4);
  for (int i = 0; i < 26; i++) { run(5, false); st("work", "work", "work", 0); }
  showing = false; st("done", "done", "fail", 0); run(.2f, false); gx = .6f; gz = .8f; run(2.8); gx = 0; gz = 1; key('x'); run(2);
  if (full) { shaking = true; run(.6); shaking = false; run(2.2); gz = -1; run(4.2); gz = 1; run(2.4); }
  if (cues) fclose(cues);
}
