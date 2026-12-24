// Renders each screen with realistic content, for checking layout.
#include "../firmware/lib/buddy/src/ui.h"
#include <cstdio>
#include <cstring>
struct H : Host { void send(const std::string& l) override { fprintf(stderr, "-> %s\n", l.c_str()); } void sfx(Sfx) override {} void micStart() override {} void micStop() override {} void volume(int) override {} };
static std::vector<uint16_t> all; static int shots = 0;
static uint16_t A[240 * 135];
static void shot(Ui& u) { gfx::Canvas c(A, 240, 135); u.draw(c); all.insert(all.end(), A, A + 240 * 135); shots++; }
int main() {
  H h; Ui u(h); uint32_t t = 1000;
  auto run = [&](int ms) { for (int i = 0; i < ms; i += 33) { t += 33; u.tick(t); } };
  auto msg = [&](const std::string& s) { u.onLine(s.data(), s.size()); };
  auto key = [&](char c) { u.key({KeyCode::Char, c, true}); u.key({KeyCode::Char, c, false}); };
  u.setBattery(76); run(1500); shot(u); run(1800); shot(u);
  u.setLink(1); msg(R"~({"t":"state","now":1798070400,"tz":0,"agents":[]})~"); run(300); 
  auto st = [&](const char* a, const char* b, const char* c) { char s[900]; snprintf(s, sizeof s, R"~({"t":"state","now":1798070400,"tz":0,"agents":[{"id":"1","p":"claude","n":"my-app","s":"%s","a":"Editing login.ts","m":"Login works on mobile now","v":0,"k":2,"say":2},{"id":"2","p":"claude","n":"blog","s":"%s","a":"npm run build","m":"Build is green, 12 pages","v":1,"r":1,"say":2},{"id":"3","p":"codex","n":"chess-bot","s":"%s","a":"Reading","m":"API Error: rate limit reached","v":2,"say":1}]})~", a, b, c); msg(s); };
  st("work", "work", "work"); run(900); shot(u);
  st("work", "done", "fail"); run(900); shot(u);
  msg(R"~({"t":"ask","id":"a","ag":"1","kind":"approve","title":"Run a command?","body":"rm -rf .build && swift build -c release 2>&1 | tail -20","ok":true})~"); run(900); shot(u);
  key('y'); run(200);
  msg(R"~({"t":"ask","id":"b","ag":"1","kind":"approve","title":"Run a command?","body":"find . -name '*.png' -newer README.md -exec cp {} ../out/ \\; && for f in ../out/*.png; do sips -Z 256 \"$f\"; done && git add -A && git commit -m 'sprites' && git push origin main --force-with-lease && echo finished","ok":true})~"); run(900); shot(u);
  key('y'); key('y'); run(900); key('n'); run(2600);
  msg(R"~({"t":"ask","id":"c","ag":"2","kind":"choice","title":"Question","body":"Which hosting should the blog use for the first release?","opts":[["Cloudflare Pages (Recommended)","Free, fast, and deploys on every push"],["GitHub Pages","Simplest, already has the repo"],["Self-host","Most control, most upkeep"]],"ok":true})~"); run(900); shot(u); key('.'); run(500); for (int i = 0; i < 20; i++) { gfx::Canvas c(A,240,135); u.draw(c);} shot(u);
  key('1'); run(3000);
  u.key({KeyCode::Enter, 0, true}); for (const char* p = "also add tests for the empty state and run them before you finish"; *p; p++) key(*p); run(500); shot(u); u.key({KeyCode::Esc, 0, true});
  run(100); u.key({KeyCode::Talk, 0, true}); for (int i = 0; i < 60; i++) { t += 45; u.tick(t); u.micLevel(.15f + .5f * fabsf(sinf(i * .5f) * sinf(i * .13f)), true); } shot(u); u.key({KeyCode::Talk, 0, false}); run(400); shot(u); u.key({KeyCode::Esc, 0, true});
  auto look = [&] { run(700); for (int i = 0; i < 30; i++) { t += 33; u.tick(t); gfx::Canvas c(A, 240, 135); u.draw(c); } shot(u); };
  st("work", "done", "fail"); run(3000); look(); key('r'); look();
  msg(R"~({"t":"text","ag":"2","body":"The build is green and all 12 pages came out.\n\nWhat changed\n\n- The header no longer jumps when the font loads, because its size is now reserved up front\n- Images are 40% smaller\n\nTo see it, run:\n\tnpm run build\n\tnpx serve dist --listen 4000 --single --no-clipboard\n\n1. Open the home page\n2. Click any post and check that the date is right\n\n- index.html\n  Before: 210 KB\n  After: 96 KB\n\nWant me to publish it?"})~"); look();
  key('.'); look(); key('.'); key('.'); look(); for (int i = 0; i < 9; i++) key('.'); look();
  msg(R"~({"t":"ask","id":"z","ag":"1","kind":"approve","title":"Run a command?","body":"ls","ok":true})~"); run(3000); look(); msg(R"~({"t":"unask","id":"z"})~"); u.key({KeyCode::Esc, 0, true});
  key('a'); look(); msg(R"~({"t":"dirs","agents":[["claude","Claude Code"]],"list":[["d1","blog","~/blog"],["d2","chess-bot","~/chess-bot"],["d3","weather-app","~/weather-app"],["d4","notes","~/Desktop/notes"],["d5","dotfiles","~/dotfiles"]]})~"); look(); key('.'); key('.'); look(); key('2'); look();
  for (const char* p = "fix the failing tests"; *p; p++) key(*p); look(); u.key({KeyCode::Talk, 0, true}); u.micLevel(.4f, true); look(); u.key({KeyCode::Talk, 0, false}); u.key({KeyCode::Esc, 0, true}); u.key({KeyCode::Esc, 0, true}); u.key({KeyCode::Esc, 0, true});
  for (int p : {0, 43, 100}) { u.setUpdate(p); look(); } u.setUpdate(-1); u.key({KeyCode::Tab, 0, true}); look(); key('x');
  st("work", "work", "work"); run(1000); for (int i = 0; i < 14; i++) { run(10000); st("work", "work", "work"); }
  st("done", "done", "fail"); run(200); msg(R"~({"t":"ask","id":"d","ag":"3","kind":"approve","title":"Run a command?","body":"ls","ok":true})~"); run(500); key('x'); run(1200); shot(u);
  key('x'); run(500); key('n'); run(3000); u.key({KeyCode::Tab, 0, true}); run(300); shot(u);
  key('x'); run(300); msg(R"~({"t":"ask","id":"e","ag":"2","kind":"choice","multi":true,"title":"Question","body":"What should I test?","opts":[["Empty state",""],["Long names",""],["Offline",""]],"ok":true})~"); run(900); key('1'); key('3'); run(300); shot(u);
  u.key({KeyCode::Esc, 0, true}); run(560); shot(u);
  for (int i = 0; i < 100; i++) { t += 20; u.tick(t); u.motion(0, 0, i < 10 ? 1 : -1); } run(5000); shot(u);
  int cols = 3, rows = (shots + 2) / 3; printf("P6 %d %d 255\n", 240 * cols, 135 * rows);
  for (int y = 0; y < 135 * rows; y++) for (int x = 0; x < 240 * cols; x++) { int s = y / 135 * cols + x / 240; auto q = gfx::unpack(s < shots ? all[s * 240 * 135 + y % 135 * 240 + x % 240] : 0); fputc(q.r, stdout); fputc(q.g, stdout); fputc(q.b, stdout); }
}
