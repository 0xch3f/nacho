// The screens shown in the README, as raw rgb565 frames eight times the size of the real ones. Built and run by tools/make_screens.py.
#include <cstdio>
#include "../firmware/lib/buddy/src/ui.h"
#include "gfx_hd.h"
struct H : Host { void send(const std::string&) override {} void sfx(Sfx) override {} void micStart() override {} void micStop() override {} void volume(int) override {} };
static uint16_t A[240 * 135 * HD * HD];
struct Stage {
  H h; Ui u{h}; uint32_t t = 1000;
  Stage() { u.setBattery(82); }
  void run(int ms) { for (int i = 0; i < ms; i += 33) { t += 33; u.setLink(2); u.tick(t); if (i % 165 == 0) { gfx::Canvas c(A, 240, 135); u.draw(c); } } }
  void msg(const std::string& s) { u.onLine(s.data(), s.size()); }
  void key(char c) { u.key({KeyCode::Char, c, true}); u.key({KeyCode::Char, c, false}); }
  void agents(const char* a, const char* b, const char* d) {
    char s[900]; snprintf(s, sizeof s, R"~({"t":"state","now":1798054200,"tz":0,"agents":[{"id":"1","p":"claude","n":"my-app","s":"%s","a":"Editing login.ts","v":0,"k":2,"say":2},{"id":"2","p":"claude","n":"blog","s":"%s","a":"Reading","m":"The build is green and all 12 pages came out.","v":1,"r":1,"say":2},{"id":"3","p":"codex","n":"chess-bot","s":"%s","a":"$ npm test","v":2,"say":2}]})~", a, b, d); msg(s);
  }
  void shot() { gfx::Canvas c(A, 240, 135); for (int i = 0; i < 20; i++) u.draw(c); fwrite(A, 2, sizeof A / 2, stdout); }
};
int main() {
  { Stage s; s.agents("work", "work", "work"); s.run(1500); s.agents("work", "done", "work"); s.run(1300); s.shot(); }                           // crew
  { Stage s; s.agents("work", "work", "work"); s.msg(R"~({"t":"ask","id":"a","ag":"1","kind":"approve","title":"Run a command?","body":"npm install && npm run build","ok":true})~"); s.run(1500); s.shot(); }   // approve
  { Stage s; s.agents("work", "work", "work"); s.msg(R"~({"t":"ask","id":"a","ag":"2","kind":"choice","title":"Question","body":"Where should the site live?","opts":[["Cloudflare Pages","Recommended. Deploys on every push"],["GitHub Pages","Already has the repo"],["Self-host","Most control"]],"ok":true})~"); s.run(1000); s.key('.'); s.run(900); s.shot(); }  // question
  { Stage s; s.agents("work", "work", "work"); s.run(500); s.u.key({KeyCode::Talk, 0, true}); for (int i = 0; i < 50; i++) { s.t += 45; s.u.tick(s.t); s.u.micLevel(.15f + .5f * fabsf(sinf(i * .5f) * sinf(i * .13f)), true); } s.shot(); }  // talk
  { Stage s; s.agents("work", "work", "work"); s.run(500); s.agents("work", "done", "work"); s.key('/'); s.run(300); s.key('r'); s.msg(R"~({"t":"text","ag":"2","body":"The build is green and all 12 pages came out.\n\nTo see it, run:\n\tnpm run build\n\tnpx serve dist\n\nImages are 40% smaller now, and the header no longer jumps when the font loads.\n\nWant me to publish it?"})~"); s.run(900); s.shot(); }  // read
  { Stage s; s.agents("work", "work", "work"); s.run(500); s.key('a'); s.msg(R"~({"t":"dirs","agents":[["claude","Claude Code"]],"list":[["d1","blog","~/code/blog"],["d2","my-app","~/code/my-app"],["d3","weather-app","~/code/weather-app"],["d4","notes","~/code/notes"]]})~"); s.run(900); s.shot(); }  // start
}
