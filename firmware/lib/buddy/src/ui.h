// Everything the buddy shows and decides. Hardware and transport live behind Host.
#pragma once
#include <deque>
#include <string>
#include <vector>
#include "gfx.h"
#include "pet.h"

enum class Sfx : uint8_t { Ask, Done, Fail, Tap, Sent, Deny, RecOn, RecOff, Nap, Wake, Dizzy };

struct Host {
  virtual void send(const std::string& line) = 0;  // one JSON object, no newline
  virtual void sfx(Sfx s) = 0;
  virtual void micStart() = 0;
  virtual void micStop() = 0;                      // must flush audio before returning
  virtual void volume(int v) = 0;                  // 0..3, persisted by the host
};

enum class KeyCode : uint8_t { Char, Enter, Del, Esc, Tab, Talk };
struct KeyEvent { KeyCode code; char ch; bool down; };

struct Agent {
  std::string id, provider, name, state, act, msg;
  int variant = 0, kids = 0, say = 0;  // say: 0 unreachable, 1 only while working, 2 any time
  bool reply = false;                  // it has said something that can be read in full
  uint32_t since = 0;                  // ms when the state last changed
  bool seen = true;
};
struct Option { std::string label, desc; bool on = false; };
struct Ask {
  std::string id, agent, kind, title, body;
  std::vector<Option> opts;
  bool multi = false, ok = true, cut = false;
  int i = 1, of = 1;
};

class Ui {
 public:
  explicit Ui(Host& h) : host(h) {}
  void onLine(const char* s, size_t n);
  void key(const KeyEvent& k);
  void motion(float ax, float ay, float az);       // in g
  void micLevel(float v, bool live);               // live: real samples are arriving
  void setLink(int kind) { link = kind; }          // 0 none, 1 usb, 2 wifi
  void setBattery(int pct) { battery = pct; }
  void setVolume(int v) { vol = v; }
  void setUpdate(int pct);                         // new firmware arriving; -1 when it isn't
  void tick(uint32_t ms);
  void draw(gfx::Canvas& c);

  float backlight() const { return light; }        // 0..1
  gfx::RGB led() const;
  bool napping() const { return nap; }
  bool recording() const { return mode == Mode::Talk; }

  enum class Mode : uint8_t { Crew, Ask, Compose, Talk, Hearing, Recap, Help, Read, Pick };
  Mode mode = Mode::Crew;
  std::deque<Ask> asks;
  std::vector<Agent> agents;
  std::string draft;
  int readAt() const { return readTo; }            // how far down the reply, in pixels

 private:
  Host& host;
  uint32_t now = 0, modeAt = 0, touchAt = 0, askAt = 0, askCue = 0, toastAt = 0, napAt = 0, clockAt = 0, linkAt = 0, dizzyAt = 0, talkAt = 0, typedAt = 0, bootAt = 0;
  double epoch = 0; long tz = 0;
  int link = 0, battery = -1, vol = 2;
  size_t typedLen = 0;
  bool nap = false, micLive = false, toastOk = true;
  float light = 1, level = 0, gx = 0, gy = 0, gz = 1, fx = 0, fy = 0, fz = 1, shake = 0;
  bool haveG = false; uint32_t downMs = 0, motionAt = 0;
  std::string sel, toastText, target;  // target: agent the draft goes to
  std::string replyAsk;                // ask the draft answers, if any
  int scroll = 0, lines = 0, page = 1, hl = -1, heardId = 0;
  float bars[40] = {0}; int barN = 0; uint32_t barAt = 0;
  struct News { std::string agent, name, kind, text; };
  std::vector<News> news;
  // Reading a whole reply. Stays set while you answer from the page, so cancelling returns to it.
  struct Row { std::string s; bool code; int y; };
  std::string readId; std::vector<Row> rows;
  int readH = 0, readTo = 0, held = 0, update = -1; float readPos = 0; uint32_t heldAt = 0;

  // Starting a new agent. `picking` stays set while its first message is written, so cancelling returns to the list.
  Ask projects; std::vector<std::string> dirIds; std::vector<Option> kinds;   // kinds: which agents there are; id in label
  bool picking = false; int kind = 0, dir = -1;

  Agent* find(const std::string& id);
  Agent* selected();
  void go(Mode m);
  void home();
  void back();                         // from writing: to the page being read, or home
  void read(const std::string& id);
  void choose(int i);                  // a project for the new agent
  std::string to(int w);               // who the words being written are for
  void layOut(const std::string& body);
  void scrollBy(int px);
  Agent* reachable();                  // who a new message would go to, or nullptr after saying why not
  void touch();
  bool recapDue();
  void toast(const std::string& s, bool ok = true);
  void noteNews(const Agent& a, const char* kind);
  void move(int d);
  void answer(const std::string& extraJson);
  void openComposer(const std::string& agentId, const std::string& askId);
  void startTalk();
  void stopTalk(bool cancel);
  void sendDraft();
  bool canReply(const Ask& a) const { return a.ok; }

  void drawCrew(gfx::Canvas& c);
  void drawAsk(gfx::Canvas& c);
  void drawChoice(gfx::Canvas& c, Ask& a);
  void drawCompose(gfx::Canvas& c);
  void drawTalk(gfx::Canvas& c);
  void drawRecap(gfx::Canvas& c);
  void drawHelp(gfx::Canvas& c);
  void drawRead(gfx::Canvas& c);
  void drawPick(gfx::Canvas& c);
  void drawUpdate(gfx::Canvas& c);
  void drawStatus(gfx::Canvas& c);
  void drawToast(gfx::Canvas& c);
  PetFrame frameFor(const Agent& a, float x, float y, float size, int idx);
};

std::string jsonStr(const std::string& s);  // quoted and escaped
std::vector<std::string> wrap(const gfx::Font& f, const std::string& s, int w);
