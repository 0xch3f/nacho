// Checks the rules that keep a stray key or a hidden command from being approved.
#include <algorithm>
#include <cstdio>
#include "../firmware/lib/buddy/src/b64.h"
#include "../firmware/lib/buddy/src/ui.h"
struct H : Host {
  std::vector<std::string> out; std::vector<Sfx> snd; bool mic = false;
  void send(const std::string& l) override { out.push_back(l); }
  void sfx(Sfx s) override { snd.push_back(s); }
  void micStart() override { mic = true; } void micStop() override { mic = false; } void volume(int) override {}
};
static uint16_t A[240 * 135]; static int fails = 0;
#define CHECK(x) do { if (!(x)) { fails++; printf("FAIL %s:%d %s\n", name, __LINE__, #x); } } while (0)
struct Rig {
  H h; Ui u{h}; uint32_t t = 1000; int link = 1;
  Rig() { u.setLink(1); u.tick(t); agents("work"); }
  void run(int ms) { for (int i = 0; i < ms; i += 20) { t += 20; u.setLink(link); u.tick(t); if (i % 100 == 0) { gfx::Canvas c(A, 240, 135); u.draw(c); } } }
  void msg(const std::string& s) { u.onLine(s.data(), s.size()); }
  void agents(const char* s) { msg(std::string(R"~({"t":"state","now":1798092000,"tz":0,"agents":[{"id":"1","p":"claude","n":"blog","s":")~") + s + R"~(","m":"Built","r":1,"say":2}]})~"); }
  void text(int n) { std::string b; for (int i = 0; i < n; i++) b += "Line number " + std::to_string(i) + "\\n"; msg(R"~({"t":"text","ag":"1","body":")~" + b + "\"}"); }
  void press(KeyCode c) { u.key({c, 0, true}); u.key({c, 0, false}); }
  void idle(int s, const char* st) { for (int i = 0; i < s; i += 5) { run(5000); agents(st); } }
  void ask(const char* id, const std::string& body, const char* extra = "") { msg(std::string(R"~({"t":"ask","id":")~") + id + R"~(","ag":"1","kind":"approve","title":"Run a command?","body":")~" + body + "\"" + extra + "}"); }
  void key(char c) { u.key({KeyCode::Char, c, true}); u.key({KeyCode::Char, c, false}); }
  void hold(float x, float y, float z, int ms) { for (int i = 0; i < ms; i += 20) { t += 20; u.tick(t); u.motion(x, y, z); } }
  int allows() { int n = 0; for (auto& l : h.out) n += l.find("\"allow\"") != std::string::npos; return n; }
  bool sent(const char* s) { for (auto& l : h.out) if (l.find(s) != std::string::npos) return true; return false; }
};
int main() {
  const std::string LONG(420, 'x');
  { const char* name = "stray key"; Rig r; r.ask("a", "ls"); r.run(100); r.key('y'); CHECK(r.allows() == 0); r.run(500); r.key('y'); CHECK(r.allows() == 1); }
  { const char* name = "long command"; Rig r; r.ask("a", LONG); r.run(600); r.key('y'); r.key('y'); r.key('y'); CHECK(r.allows() == 0);
    int presses = 1; while (!r.allows() && presses < 20) { r.run(600); r.key('y'); presses++; } CHECK(r.allows() == 1); CHECK(presses >= 3); }
  { const char* name = "yes and no just tick"; for (char k : {'y', 'n'}) { Rig r; r.ask("a", "ls"); r.run(600); r.h.snd.clear(); r.key(k); CHECK(r.h.snd == std::vector<Sfx>{Sfx::Tap}); } }
  { const char* name = "too long"; Rig r; r.ask("a", "ls", ",\"cut\":true"); r.run(600); r.key('y'); r.run(600); r.key('y'); CHECK(r.allows() == 0); r.key('n'); CHECK(r.sent("\"deny\"")); }
  { const char* name = "next in queue"; Rig r; r.ask("a", "ls"); r.ask("b", "rm x"); r.run(600); r.key('y'); r.key('y'); CHECK(r.allows() == 1); CHECK(r.u.asks.size() == 1); }
  { const char* name = "enter is not yes"; Rig r; r.ask("a", "ls"); r.run(600); r.u.key({KeyCode::Enter, 0, true}); CHECK(r.allows() == 0); }
  { const char* name = "typing is not interrupted"; Rig r; r.u.key({KeyCode::Enter, 0, true}); r.key('h'); r.ask("a", "ls"); r.run(600); r.key('y'); CHECK(r.allows() == 0); CHECK(r.u.draft == "hy"); }
  { const char* name = "agent answers on Mac only"; Rig r; r.ask("a", "ls", ",\"ok\":false"); r.run(600); r.key('y'); r.key('n'); CHECK(r.h.out.empty()); }
  { const char* name = "recap on pickup"; Rig r; r.hold(0, 0, 1, 500); r.idle(150, "work"); r.agents("done"); r.run(300); r.hold(0, 0, 1, 300); CHECK(r.u.mode == Ui::Mode::Crew); r.hold(.6f, 0, .8f, 600); CHECK(r.u.mode == Ui::Mode::Recap); r.run(600); r.key('x'); CHECK(r.u.mode == Ui::Mode::Crew); }
  { const char* name = "desk bumps are not a pickup"; Rig r; r.hold(0, 0, 1, 500); r.idle(150, "work"); r.agents("done"); r.run(300); for (int i = 0; i < 40; i++) { r.hold(.15f, 0, 1.1f, 20); r.hold(-.1f, 0, .95f, 40); } CHECK(r.u.mode == Ui::Mode::Crew); }
  { const char* name = "waking key does not answer"; Rig r; r.idle(150, "work"); r.ask("a", "ls"); r.run(600); r.key('y'); CHECK(r.allows() == 0); CHECK(r.u.mode == Ui::Mode::Recap); r.run(600); r.key('y'); CHECK(r.allows() == 0); CHECK(r.u.mode == Ui::Mode::Ask); r.run(600); r.key('y'); CHECK(r.allows() == 1); }
  { const char* name = "face down nap"; Rig r; r.hold(0, 0, 1, 300); r.hold(0, 0, -1, 1800); CHECK(r.u.napping()); r.h.snd.clear(); r.ask("a", "ls"); r.run(3000); CHECK(r.h.snd.empty()); CHECK(r.u.backlight() == 0); r.key('y'); CHECK(r.allows() == 0); r.hold(0, 0, 1, 900); CHECK(!r.u.napping()); r.run(700); CHECK(r.u.mode == Ui::Mode::Ask); }
  { const char* name = "answered on Mac while replying"; Rig r; r.ask("a", "ls"); r.run(600); r.key('t'); r.key('n'); r.msg(R"~({"t":"unask","id":"a"})~"); CHECK(r.u.mode == Ui::Mode::Crew); CHECK(r.u.draft.empty()); }
  { const char* name = "lost connection"; Rig r; r.ask("a", "ls"); r.link = 0; r.run(21000); CHECK(r.u.asks.empty()); CHECK(r.u.agents.empty()); }
  { const char* name = "short tap on talk"; Rig r; r.u.key({KeyCode::Talk, 0, true}); CHECK(r.h.mic); r.run(100); r.u.key({KeyCode::Talk, 0, false}); CHECK(!r.h.mic); CHECK(r.sent("cancel")); CHECK(r.u.mode == Ui::Mode::Crew); }
  { const char* name = "bad input"; Rig r; r.msg("{"); r.msg("{\"t\":\"ask\"}"); r.msg("{\"t\":\"state\",\"agents\":7}"); r.msg("[]"); r.run(600); r.key('y'); CHECK(true); }
  { const char* name = "the light is orange, awake or asking, and off in a nap"; Rig r; auto orange = [&] { auto c = r.u.led(); return c.g > 0 && c.r >= 2 * c.g && c.r <= 3 * c.g && c.b == 0; };
    r.run(500); CHECK(orange()); int quiet = r.u.led().r; r.ask("a", "ls"); int top = 0; for (int i = 0; i < 60; i++) { r.run(20); if (r.u.led().g) CHECK(orange()); top = std::max(top, (int)r.u.led().r); } CHECK(top > 3 * quiet);
    r.hold(0, 0, 1, 300); r.hold(0, 0, -1, 1800); CHECK(r.u.led().r == 0); }
  using M = Ui::Mode;
  { const char* name = "read, answer, come back"; Rig r; r.key('r'); CHECK(r.sent("\"read\"")); CHECK(r.u.mode == M::Read); r.text(60); r.run(100); r.key('.'); int at = r.u.readAt(); CHECK(at > 0);
    r.press(KeyCode::Enter); CHECK(r.u.mode == M::Compose); r.key('r'); r.press(KeyCode::Esc); CHECK(r.u.mode == M::Read); CHECK(r.u.readAt() == at); CHECK(r.u.draft.empty());
    r.press(KeyCode::Enter); r.key('k'); r.press(KeyCode::Enter); CHECK(r.sent("\"say\"")); CHECK(r.u.mode == M::Crew);
    r.key('r'); r.text(3); r.u.key({KeyCode::Char, ' ', true}); CHECK(r.u.mode == M::Talk); r.run(100); r.u.key({KeyCode::Char, ' ', false}); CHECK(r.u.mode == M::Read); }
  { const char* name = "scrolling stops at both ends"; Rig r; r.key('r'); r.text(60); r.key(';'); CHECK(r.u.readAt() == 0); r.u.key({KeyCode::Char, '.', true}); r.run(9000); int end = r.u.readAt(); CHECK(end > 700); r.run(500); CHECK(r.u.readAt() == end);
    r.u.key({KeyCode::Char, '.', false}); r.key(';'); r.run(1000); CHECK(r.u.readAt() < end && r.u.readAt() >= end - 60); r.key('r'); r.text(2); r.key('.'); CHECK(r.u.readAt() == 0); }
  { const char* name = "a request waits until you stop reading"; Rig r; r.key('r'); r.text(60); r.run(600); r.h.snd.clear(); r.ask("a", "ls"); CHECK(r.u.mode == M::Read); CHECK(r.h.snd == std::vector<Sfx>{Sfx::Ask});
    r.run(16000); r.key('y'); CHECK(r.allows() == 0); CHECK(r.u.mode == M::Read); r.press(KeyCode::Esc); CHECK(r.u.mode == M::Ask); r.key('y'); CHECK(r.allows() == 0); r.run(600); r.key('y'); CHECK(r.allows() == 1); }
  { const char* name = "answers only reach whoever wrote the page"; Rig r; r.key('r'); r.text(3); r.msg(R"~({"t":"state","agents":[{"id":"2","p":"claude","n":"other","s":"done","say":2}]})~"); r.press(KeyCode::Enter); CHECK(r.u.mode == M::Read); r.u.key({KeyCode::Char, ' ', true}); CHECK(!r.h.mic); CHECK(r.u.mode == M::Read); }
  { const char* name = "nothing to read, or no reply"; Rig r; r.key('r'); r.msg(R"~({"t":"text","ag":"1","body":""})~"); CHECK(r.u.mode == M::Crew); r.key('r'); r.agents("work"); r.run(9000); CHECK(r.u.mode == M::Crew); r.text(5); CHECK(r.u.mode == M::Crew); }
  { const char* name = "left open"; Rig r; r.key('r'); r.text(60); for (int i = 0; i < 64; i++) { r.run(5000); r.agents("work"); } CHECK(r.u.mode == M::Crew); r.key('r'); r.text(60); r.link = 0; r.run(21000); CHECK(r.u.mode == M::Crew); }
  { const char* name = "keys rest during an update"; Rig r; r.ask("a", "ls"); r.run(600); r.u.setUpdate(40); r.run(200); r.key('y'); CHECK(r.allows() == 0); r.u.setUpdate(-1); r.key('y'); CHECK(r.allows() == 1); }
  const char* DIRS = R"~({"t":"dirs","agents":[["claude","Claude Code"]],"list":[["d1","blog","~/blog"],["d2","app","~/app"]]})~";
  { const char* name = "start an agent"; Rig r; r.key('a'); CHECK(r.sent("\"dirs\"")); CHECK(r.u.mode == M::Pick); r.key('1'); CHECK(r.u.mode == M::Pick); r.msg(DIRS); r.run(300); r.key('9'); CHECK(r.u.mode == M::Pick); r.key('2'); CHECK(r.u.mode == M::Compose);
    r.press(KeyCode::Enter); CHECK(!r.sent("\"start\"")); r.key('h'); r.key('i'); r.press(KeyCode::Esc); CHECK(r.u.mode == M::Pick); CHECK(r.u.draft.empty()); r.run(300); r.key('1'); r.key('y'); r.key('o'); r.run(500); r.press(KeyCode::Enter);
    CHECK(r.sent("\"p\":\"claude\",\"dir\":\"d1\",\"text\":\"yo\"")); CHECK(r.u.mode == M::Crew); r.press(KeyCode::Enter); r.key('k'); r.press(KeyCode::Enter); CHECK(r.sent("\"say\",\"ag\":\"1\"")); }
  { const char* name = "blank session"; Rig r; r.key('a'); r.msg(DIRS); r.run(300); r.key('1'); r.run(500); r.press(KeyCode::Enter); CHECK(r.sent("\"dir\":\"d1\",\"text\":\"\"")); CHECK(r.u.mode == M::Crew); }
  { const char* name = "start an agent by voice"; Rig r; r.key('a'); r.msg(DIRS); r.run(300); r.key('.'); r.u.key({KeyCode::Char, ' ', true}); CHECK(r.u.mode == M::Talk); r.u.micLevel(.5f, true); r.run(600); r.u.key({KeyCode::Char, ' ', false}); r.msg(R"~({"t":"heard","id":1,"text":"fix it"})~"); CHECK(r.u.mode == M::Compose); r.run(500); r.press(KeyCode::Enter); CHECK(r.sent("\"dir\":\"d2\",\"text\":\"fix it\"")); }
  { const char* name = "a request does not land in the project list"; Rig r; r.key('a'); r.msg(DIRS); r.run(300); r.ask("a", "ls"); CHECK(r.u.mode == M::Pick); r.key('y'); r.run(600); r.key('y'); CHECK(r.allows() == 0); r.press(KeyCode::Esc); CHECK(r.u.mode == M::Ask); r.run(600); r.key('y'); CHECK(r.allows() == 1); }
  { const char* name = "project list problems"; Rig r; r.key('a'); r.msg(R"~({"t":"dirs","err":"No agent is set up here"})~"); CHECK(r.u.mode == M::Crew); r.msg(DIRS); CHECK(r.u.mode == M::Crew); r.key('a'); r.run(6000); r.agents("work"); r.run(3000); CHECK(r.u.mode == M::Crew); r.key('a'); r.msg(DIRS); r.key('1'); r.link = 0; r.run(21000); CHECK(r.u.mode == M::Crew); r.link = 1; r.agents("done"); r.press(KeyCode::Enter); r.key('k'); r.press(KeyCode::Enter); CHECK(!r.sent("\"start\"")); }
  { const char* name = "base64"; std::string x; for (int i = 0; i < 300; i++) { CHECK(unb64(b64((const uint8_t*)x.data(), x.size()).c_str()) == x); x += (char)(i * 37); } CHECK(unb64("ab*c").empty()); CHECK(unb64("abcde").empty()); }
  printf(fails ? "%d checks failed\n" : "UI: all checks passed\n", fails); return fails > 0;
}
