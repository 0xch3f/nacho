#include "ui.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
using namespace gfx;

static constexpr uint32_t AWAY_MS = 120000, GUARD_MS = 450;

std::string jsonStr(const std::string& s) {
  std::string o = "\"";
  for (char ch : s) {
    if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
    else if (ch == '\n') o += "\\n";
    else if ((uint8_t)ch < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", ch); o += b; }
    else o += ch;
  }
  return o + "\"";
}

std::vector<std::string> wrap(const Font& f, const std::string& s, int w) {
  std::vector<std::string> out;
  std::string line;
  int lineW = 0;  // in 1/16 px, so wrapping stays linear in the text length
  auto cw = [&](char ch) { uint8_t c = ch; return (int)f.g[c >= 32 && c < 127 ? c - 32 : '?' - 32].adv16; };
  for (size_t i = 0; i < s.size(); i++) {
    char ch = s[i];
    if (ch == '\n') { out.push_back(line); line.clear(); lineW = 0; continue; }
    if (lineW + cw(ch) > w * 16 && !line.empty()) {
      size_t sp = line.rfind(' ');
      if (ch == ' ') { out.push_back(line); line.clear(); lineW = 0; continue; }
      if (sp != std::string::npos && sp > 0 && sp + 1 > line.size() / 3) {
        std::string rest = line.substr(sp + 1);
        out.push_back(line.substr(0, sp)); line = rest;
      } else { out.push_back(line); line.clear(); }
      lineW = 0; for (char q : line) lineW += cw(q);
    }
    line += ch; lineW += cw(ch);
  }
  out.push_back(line);
  return out;
}

// ---------------------------------------------------------------- state

Agent* Ui::find(const std::string& id) { for (auto& a : agents) if (a.id == id) return &a; return nullptr; }
Agent* Ui::selected() { Agent* a = find(sel); return a ? a : agents.empty() ? nullptr : &agents[0]; }
void Ui::go(Mode m) { mode = m; modeAt = now; }
void Ui::toast(const std::string& s, bool ok) { toastText = s; toastAt = now ? now : 1; toastOk = ok; }

void Ui::home() {
  readId.clear(); std::vector<Row>().swap(rows); held = 0; picking = false; dir = -1;
  if (!asks.empty()) { scroll = 0; hl = -1; askAt = now; toastAt = 0; sel = asks.front().agent; go(Mode::Ask); }
  else go(Mode::Crew);
}

void Ui::back() { replyAsk.clear(); draft.clear(); dir = -1; if (picking) { scroll = 0; go(Mode::Pick); } else if (readId.empty()) home(); else go(Mode::Read); }

void Ui::choose(int i) { dir = hl = i; target.clear(); replyAsk.clear(); draft.clear(); host.sfx(Sfx::Tap); go(Mode::Compose); }
std::string Ui::to(int w) {
  if (dir >= 0) return "New agent in " + fit(fSmall, projects.opts[dir].label, w - textW(fSmall, "New agent in "));
  Agent* g = find(target); return "To " + fit(fSmall, g ? g->name : "agent", w - textW(fSmall, "To "));
}

// ---------------------------------------------------------------- reading a reply

static constexpr int READ_TOP = 24, READ_BAR = 116, READ_LH = 15;

void Ui::read(const std::string& id) {
  readId = sel = id; readTo = 0; readPos = 0; held = 0; std::vector<Row>().swap(rows);
  if (Agent* a = find(id)) a->seen = true;
  host.send("{\"t\":\"read\",\"ag\":" + jsonStr(id) + "}");
  go(Mode::Read);
}

void Ui::layOut(const std::string& body) {  // once, when it arrives: long replies are too slow to wrap for every frame
  rows.clear(); readTo = 0; readPos = 0;
  int y = 4;
  for (size_t i = 0; i <= body.size();) {
    size_t e = body.find('\n', i); if (e == std::string::npos) e = body.size();
    std::string p = body.substr(i, e - i); i = e + 1;
    if (p.empty()) { y += 8; continue; }
    bool code = p[0] == '\t';
    if (code) p.erase(0, 1);
    size_t in = p.find_first_not_of(' ');                      // list items hang under their own text
    if (in == std::string::npos) in = 0;
    if (!code) {
      size_t k = in; while (k < p.size() && p[k] >= '0' && p[k] <= '9') k++;
      if (p.compare(in, 2, "- ") == 0) in += 2;
      else if (k > in && k - in < 4 && p.compare(k, 2, ". ") == 0) in = k + 2;
    }
    in = std::min<size_t>(in, 10);
    const Font& f = code ? fSmall : fBody;
    std::string lead = p.substr(0, in);
    for (auto& l : wrap(f, p.substr(in), 218 - (code ? 8 : 0) - textW(f, lead))) {
      rows.push_back({lead + l, code, y}); y += READ_LH; lead.assign(in, ' ');
    }
  }
  readH = y + 4;
}

void Ui::scrollBy(int px) {
  int last = std::max(0, readH - (READ_BAR - READ_TOP));
  int want = std::max(0, std::min(last, readTo + px));
  if (want > 0 && want < last) {                               // stop with a whole line at the top
    int snap = px > 0 ? last : 0;
    for (auto& r : rows) { int y = r.y - 4; if (px > 0 ? y >= want && y < snap : y <= want && y > snap) snap = y; }
    want = snap;
  }
  readTo = want;
}

void Ui::setUpdate(int pct) {
  if (pct >= 0 && update < 0) { if (mode == Mode::Talk) stopTalk(true); touchAt = now; }
  update = pct;
}

void Ui::noteNews(const Agent& a, const char* kind) {
  for (size_t i = 0; i < news.size(); i++) if (news[i].agent == a.id) { news.erase(news.begin() + i); break; }
  news.push_back({a.id, a.name, kind, a.msg});
  if (news.size() > 5) news.erase(news.begin());
}

bool Ui::recapDue() { return now - touchAt >= AWAY_MS && !news.empty() && (mode == Mode::Crew || mode == Mode::Ask); }
void Ui::touch() {
  bool due = recapDue();
  touchAt = now;
  if (due) { host.sfx(Sfx::Wake); go(Mode::Recap); }
  else if (mode != Mode::Recap) news.clear();
}

void Ui::onLine(const char* s, size_t n) {
  JsonDocument d;
  if (deserializeJson(d, s, n)) return;
  linkAt = now;
  std::string t = d["t"] | "";
  auto str = [](JsonVariantConst v) { return std::string(v | ""); };
  if (t == "state") {
    epoch = d["now"] | 0.0; tz = d["tz"] | 0L; clockAt = now;
    std::vector<Agent> next;
    for (JsonObjectConst o : d["agents"].as<JsonArrayConst>()) {
      Agent a;
      a.id = str(o["id"]); a.provider = str(o["p"]); a.name = str(o["n"]); a.state = str(o["s"]); a.act = str(o["a"]); a.msg = str(o["m"]);
      a.variant = o["v"] | 0; a.kids = o["k"] | 0; a.say = o["say"] | 0; a.reply = o["r"] | 0;
      uint32_t age = (o["age"] | 0u) * 1000u;
      Agent* old = find(a.id);
      if (!old || old->state != a.state) {
        a.since = now - std::min(age, now);
        bool notable = a.state == "done" || a.state == "fail";
        if (old && notable) {
          a.seen = false;
          noteNews(a, a.state.c_str());
          if (!nap) host.sfx(a.state == "done" ? Sfx::Done : Sfx::Fail);
          if (mode == Mode::Crew && now - touchAt > 20000) sel = a.id;
          if (mode == Mode::Read && a.id == readId) toast("It said something new: R");
        }
      } else { a.since = old->since; a.seen = old->seen; }
      next.push_back(a);
    }
    agents.swap(next);
    for (size_t i = 0; i < news.size();) { if (!find(news[i].agent)) news.erase(news.begin() + i); else i++; }
  } else if (t == "ask") {
    Ask a;
    a.id = str(d["id"]); a.agent = str(d["ag"]); a.kind = str(d["kind"]); a.title = str(d["title"]); a.body = str(d["body"]);
    a.multi = d["multi"] | false; a.ok = d["ok"] | true; a.cut = d["cut"] | false; a.i = d["i"] | 1; a.of = d["of"] | 1;
    for (JsonArrayConst o : d["opts"].as<JsonArrayConst>()) a.opts.push_back({str(o[0]), str(o[1]), false});
    for (auto& q : asks) if (q.id == a.id) return;  // resent after a reconnect
    asks.push_back(a);
    if (Agent* g = find(a.agent)) { std::string m = g->msg; g->msg = a.title; noteNews(*g, "ask"); g->msg = m; }
    if (!nap) host.sfx(Sfx::Ask);
    askCue = now;
    if (mode == Mode::Crew || mode == Mode::Help) home();
    else if (mode == Mode::Read || mode == Mode::Pick) { Agent* g = find(a.agent); toast((g ? g->name : "An agent") + " needs you"); }
  } else if (t == "dirs") {
    if (mode != Mode::Pick || !projects.opts.empty()) return;
    for (JsonArrayConst o : d["agents"].as<JsonArrayConst>()) kinds.push_back({str(o[0]), str(o[1])});
    for (JsonArrayConst o : d["list"].as<JsonArrayConst>()) { dirIds.push_back(str(o[0])); projects.opts.push_back({str(o[1]), str(o[2])}); }
    if (projects.opts.empty() || kinds.empty()) { std::string e = str(d["err"]); home(); toast(e.empty() ? "No projects yet" : e, false); }
    else { hl = 0; modeAt = now; }
  } else if (t == "focus") {
    std::string id = str(d["ag"]);
    if (find(id) && mode == Mode::Crew) { sel = id; host.sfx(Sfx::Wake); }
  } else if (t == "text") {
    if (readId.empty() || str(d["ag"]) != readId || !rows.empty()) return;
    std::string body = str(d["body"]);
    if (!body.empty()) layOut(body);
    else if (mode == Mode::Read) { home(); toast("Nothing to read yet", false); }
  } else if (t == "unask") {
    std::string id = str(d["id"]);
    bool front = !asks.empty() && asks.front().id == id;
    for (size_t i = 0; i < asks.size(); i++) if (asks[i].id == id) {
      for (size_t k = 0; k < news.size();) { if (news[k].agent == asks[i].agent && news[k].kind == "ask") news.erase(news.begin() + k); else k++; }
      asks.erase(asks.begin() + i); break;
    }
    if (id == replyAsk && !id.empty()) {  // it was answered on the Mac while a reply was being written
      if (mode == Mode::Talk) stopTalk(true);
      replyAsk.clear(); draft.clear();
      if (mode != Mode::Recap) home();
      toast("Answered on your Mac");
    } else if (front && mode == Mode::Ask) { home(); toast("Answered on your Mac"); }
  } else if (t == "heard") {
    if (mode != Mode::Hearing || (d["id"] | 0) != heardId) return;
    std::string x = str(d["text"]);
    if (x.empty()) { toast(d["err"] | "Didn't catch that", false); if (draft.empty()) back(); else go(Mode::Compose); return; }
    if (!draft.empty() && draft.back() != ' ') draft += ' ';
    draft += x; go(Mode::Compose);
  } else if (t == "note") {
    toast(str(d["text"]), d["ok"] | true);
  }
}

// ---------------------------------------------------------------- input

void Ui::move(int d) {
  if (agents.empty()) return;
  int i = 0, n = agents.size();
  for (int k = 0; k < n; k++) if (agents[k].id == selected()->id) i = k;
  sel = agents[(i + d + n) % n].id;
  host.sfx(Sfx::Tap);
}

void Ui::answer(const std::string& extra) {
  if (asks.empty()) return;
  host.send("{\"t\":\"answer\",\"id\":" + jsonStr(asks.front().id) + "," + extra + "}");
  std::string ag = asks.front().agent;
  for (size_t k = 0; k < news.size();) { if (news[k].agent == ag && news[k].kind == "ask") news.erase(news.begin() + k); else k++; }
  asks.pop_front(); replyAsk.clear(); draft.clear();
  home();
}

Agent* Ui::reachable() {
  Agent* a = readId.empty() ? selected() : find(readId);   // from a page, only ever the one who wrote it
  if (!a) { toast(readId.empty() ? "No agent to talk to" : "That agent has gone", false); return nullptr; }
  if (!a->say || (a->say == 1 && a->state != "work")) { toast("Can't reach it while it's idle", false); return nullptr; }
  return a;
}

void Ui::openComposer(const std::string& agentId, const std::string& askId) { target = agentId; replyAsk = askId; go(Mode::Compose); }

void Ui::startTalk() {
  if (mode == Mode::Talk || mode == Mode::Hearing) return;
  if (link == 0) { toast("Not connected to your Mac", false); return; }
  if (mode != Mode::Compose) {
    if (mode == Mode::Pick && (projects.opts.empty() || hl < 0)) return;
    draft.clear();
    if (mode == Mode::Pick) { dir = hl; target.clear(); replyAsk.clear(); }
    else if (mode == Mode::Ask && !asks.empty()) {
      if (!asks.front().ok) { toast("Answer this one on your Mac", false); return; }
      target = asks.front().agent; replyAsk = asks.front().id;
    } else {
      Agent* a = reachable();
      if (!a) return;
      target = a->id; replyAsk.clear();
    }
  }
  micLive = false; level = 0; barN = 0; memset(bars, 0, sizeof bars);
  heardId++; talkAt = now;
  host.sfx(Sfx::RecOn);
  host.send("{\"t\":\"rec\",\"s\":\"start\",\"id\":" + std::to_string(heardId) + "}");
  host.micStart();
  go(Mode::Talk);
}

void Ui::stopTalk(bool cancel) {
  host.micStop();
  bool tooShort = now - talkAt < 350 || !micLive;
  if (tooShort || cancel) {
    host.send("{\"t\":\"rec\",\"s\":\"cancel\",\"id\":" + std::to_string(heardId) + "}");
    if (!cancel) toast("Hold it while you talk", false);
    if (draft.empty()) back(); else go(Mode::Compose);
    return;
  }
  host.send("{\"t\":\"rec\",\"s\":\"stop\",\"id\":" + std::to_string(heardId) + "}");
  host.sfx(Sfx::RecOff);
  go(Mode::Hearing);
}

void Ui::sendDraft() {
  size_t a = draft.find_first_not_of(" "), b = draft.find_last_not_of(" ");
  if (dir >= 0) {                                              // a new agent; with nothing written it opens and waits
    if (now - modeAt < GUARD_MS) return;
    host.sfx(Sfx::Sent);
    host.send("{\"t\":\"start\",\"p\":" + jsonStr(kinds[kind].label) + ",\"dir\":" + jsonStr(dirIds[dir]) + ",\"text\":" + jsonStr(a == std::string::npos ? "" : draft.substr(a, b - a + 1)) + "}");
    draft.clear(); home();
    return;
  }
  if (a == std::string::npos) return;
  std::string x = draft.substr(a, b - a + 1);
  host.sfx(Sfx::Sent);
  if (!replyAsk.empty()) {
    if (!asks.empty() && asks.front().id == replyAsk) { answer("\"text\":" + jsonStr(x)); if (mode != Mode::Ask) toast("Sent"); }
    else { replyAsk.clear(); draft.clear(); home(); }
    return;
  }
  host.send("{\"t\":\"say\",\"ag\":" + jsonStr(target) + ",\"text\":" + jsonStr(x) + "}");
  draft.clear(); home();
}

void Ui::key(const KeyEvent& k) {
  if (!k.down) {
    if (k.code == KeyCode::Talk || (k.code == KeyCode::Char && k.ch == ' ')) { if (mode == Mode::Talk) stopTalk(false); }
    if (k.code == KeyCode::Char && (k.ch == ';' || k.ch == '.')) held = 0;
    return;
  }
  if (nap || update >= 0) return;
  bool wasRecap = mode == Mode::Recap;
  touch();
  if (mode == Mode::Recap) {
    if (wasRecap && now - modeAt > GUARD_MS) { news.clear(); for (auto& a : agents) a.seen = true; host.sfx(Sfx::Tap); home(); }
    return;  // the key that woke it up does nothing else
  }
  char ch = k.code == KeyCode::Char ? k.ch : 0, lo = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;

  if (mode == Mode::Talk) { if (k.code == KeyCode::Esc) stopTalk(true); return; }
  if (mode == Mode::Hearing) { if (k.code == KeyCode::Esc) { heardId++; if (draft.empty()) back(); else go(Mode::Compose); } return; }
  if (k.code == KeyCode::Talk) { startTalk(); return; }

  if (mode == Mode::Compose) {
    if (k.code == KeyCode::Enter) sendDraft();
    else if (k.code == KeyCode::Esc) back();
    else if (k.code == KeyCode::Del) { if (!draft.empty()) draft.pop_back(); }
    else if (ch >= 32 && draft.size() < 600) draft += ch;
    return;
  }
  if (ch == ' ') { startTalk(); return; }
  if (ch == '-' || ch == '=') { vol = std::max(0, std::min(3, vol + (ch == '=' ? 1 : -1))); host.volume(vol); host.sfx(Sfx::Tap); toast(vol ? "Volume " + std::to_string(vol) : "Muted"); return; }

  if (mode == Mode::Help) { go(Mode::Crew); home(); return; }

  if (mode == Mode::Pick) {
    int n = projects.opts.size();
    if (k.code == KeyCode::Esc) home();
    else if (!n || now - modeAt < 200) return;
    else if (ch >= '1' && ch <= '9') { if (ch - '1' < n) choose(ch - '1'); }
    else if (k.code == KeyCode::Enter) choose(hl);
    else if (ch == '.' || ch == '/') { hl = std::min(n - 1, hl + 1); host.sfx(Sfx::Tap); }
    else if (ch == ';' || ch == ',') { hl = std::max(0, hl - 1); host.sfx(Sfx::Tap); }
    else if (k.code == KeyCode::Tab && kinds.size() > 1) { kind = (kind + 1) % kinds.size(); host.sfx(Sfx::Tap); }
    return;
  }

  if (mode == Mode::Read) {
    if (k.code == KeyCode::Esc) home();
    else if (lo == 'r') read(readId);
    else if (ch == ';' || ch == '.') { held = ch == '.' ? 1 : -1; heldAt = now + 320; scrollBy(held * READ_LH * 3); }
    else if (ch == ',' || ch == '/') scrollBy((ch == '/' ? 1 : -1) * READ_LH * 5);  // never past a line you haven't seen
    else if (k.code == KeyCode::Enter || lo == 't') { if (Agent* a = reachable()) { draft.clear(); openComposer(a->id, ""); } }
    return;
  }

  if (mode == Mode::Ask && !asks.empty()) {
    if (now - askAt < GUARD_MS) return;  // it only just appeared: don't take a stray key as an answer
    Ask& a = asks.front();
    if (k.code == KeyCode::Esc) { go(Mode::Crew); return; }  // look away; it stays pending
    bool more = scroll + page < lines;
    if (!a.ok) { if (ch == ';') scroll = std::max(0, scroll - 1); if (ch == '.' && more) scroll++; return; }
    if (lo == 't') { draft.clear(); openComposer(a.agent, a.id); return; }
    if (a.kind == "choice") {
      int n = a.opts.size(), pick = ch >= '1' && ch <= '9' ? ch - '1' : -1;
      if (ch == '.') { hl = std::min(n - 1, hl + 1); host.sfx(Sfx::Tap); }
      else if (ch == ';') { hl = std::max(-1, hl - 1); host.sfx(Sfx::Tap); }
      if (pick >= n) return;
      if (a.multi) {
        if (pick >= 0) { hl = pick; a.opts[pick].on = !a.opts[pick].on; host.sfx(Sfx::Tap); }
        if (k.code == KeyCode::Enter) {
          std::string v;
          for (int i = 0; i < n; i++) if (a.opts[i].on) v += (v.empty() ? "" : ",") + std::to_string(i);
          if (v.empty()) { toast("Pick at least one", false); return; }
          host.sfx(Sfx::Sent); answer("\"pick\":[" + v + "]");
        }
      } else {
        if (k.code == KeyCode::Enter) pick = hl;
        if (pick >= 0) { host.sfx(Sfx::Sent); answer("\"pick\":[" + std::to_string(pick) + "]"); }
      }
      return;
    }
    if (ch == ';') scroll = std::max(0, scroll - 1);
    else if (ch == '.') { if (more) scroll++; }
    else if (lo == 'y') {
      if (more) { scroll = std::min(lines - page, scroll + page); askAt = now; host.sfx(Sfx::Tap); return; }  // read all of it first
      if (a.cut) { toast("Too long: approve on your Mac", false); return; }
      host.sfx(Sfx::Tap); answer("\"v\":\"allow\""); if (mode != Mode::Ask) toast("Allowed");
    } else if (lo == 'n') { host.sfx(Sfx::Tap); answer("\"v\":\"deny\""); if (mode != Mode::Ask) toast("Denied"); }
    return;
  }

  // Crew
  if (ch == ',' || ch == ';') move(-1);
  else if (ch == '/' || ch == '.') move(1);
  else if (k.code == KeyCode::Tab || lo == 'h') go(Mode::Help);
  else if (k.code == KeyCode::Enter || lo == 't') {
    if (!asks.empty()) { home(); return; }
    if (agents.empty()) return;
    if (Agent* a = reachable()) { draft.clear(); openComposer(a->id, ""); }
  } else if (lo == 'a') {
    if (!link) { toast("Not connected to your Mac", false); return; }
    projects = Ask(); projects.body = "Where should it work?"; dirIds.clear(); kinds.clear(); kind = 0; dir = hl = -1; scroll = 0; picking = true;
    host.sfx(Sfx::Tap); host.send("{\"t\":\"dirs\"}"); go(Mode::Pick);
  } else if (lo == 'r') {
    Agent* a = selected();
    if (!a) return;
    if (a->reply) read(a->id); else toast("Nothing to read yet", false);
  }
}

void Ui::micLevel(float v, bool live) {
  if (live && !micLive) micLive = true;
  level = std::max(v, level * .75f);
}

void Ui::motion(float ax, float ay, float az) {
  float dt = motionAt ? std::min(.1f, (now - motionAt) / 1000.f) : .02f;
  motionAt = now;
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  if (mag < .05f) return;  // sensor missing
  if (!haveG) { gx = fx = ax; gy = fy = ay; gz = fz = az; haveG = true; }
  float kf = dt / (.08f + dt), ks = dt / (1.6f + dt);
  fx += (ax - fx) * kf; fy += (ay - fy) * kf; fz += (az - fz) * kf;
  gx += (fx - gx) * ks; gy += (fy - gy) * ks; gz += (fz - gz) * ks;
  // Shake: sustained strong jolts
  shake = shake * (1 - dt * 2.2f) + (fabsf(mag - 1) > .7f ? dt * 6 : 0);
  if (shake > 1.1f && now - dizzyAt > 3500 && !nap) { dizzyAt = now; shake = 0; touch(); host.sfx(Sfx::Dizzy); }
  // Picked up, or the fridge door swung: the direction of gravity moved
  float dot = (fx * gx + fy * gy + fz * gz) / (sqrtf(fx * fx + fy * fy + fz * fz) * sqrtf(gx * gx + gy * gy + gz * gz) + 1e-6f);
  bool moved = dot < .985f;  // about 10 degrees
  // Face down on the desk: nap
  bool down = fz < -.78f && fabsf(fx) < .45f && fabsf(fy) < .45f;
  if (down != nap) {
    downMs += (uint32_t)(dt * 1000);
    if (downMs > (down ? 900u : 350u)) {
      downMs = 0;
      if (down) { if (mode == Mode::Talk) stopTalk(true); nap = true; napAt = now; host.sfx(Sfx::Nap); }
      else { nap = false; if (recapDue()) touch(); else { touchAt = now; host.sfx(Sfx::Wake); } }
      return;
    }
  } else downMs = 0;
  if (moved && !nap && !down) {
    if (recapDue()) touch(); else touchAt = now;
  }
}

RGB Ui::led() const {  // always Nacho's own orange; how bright it is says the rest
  if (nap) return {0, 0, 0};
  float t = now / 1000.f, k = light > .5f ? .16f : .07f;                          // a steady glow, softer when the screen dims
  for (auto& a : agents) if (!a.seen && now - a.since < 12000) k = .30f + .20f * sinf(t * 3);
  if (!asks.empty()) k = .55f + .45f * sinf(t * 6);
  if (mode == Mode::Talk) k = micLive ? .6f : .1f;
  return {uint8_t(90 * k), uint8_t(36 * k), 0};                                   // an LED needs far less green than a screen for the same orange
}

void Ui::tick(uint32_t ms) {
  now = ms;
  if (!bootAt) bootAt = now ? now : 1;
  if (link && linkAt && now - linkAt > 20000) link = 0;
  if (!link && (!asks.empty() || !agents.empty()) && linkAt && now - linkAt > 20000) {  // stale answers would go nowhere
    asks.clear(); agents.clear(); news.clear();
    if (mode == Mode::Talk) stopTalk(true);
    replyAsk.clear(); draft.clear(); home();
  }
  if (mode == Mode::Hearing && now - modeAt > 45000) { toast("No answer from your Mac", false); if (draft.empty()) back(); else go(Mode::Compose); }
  if (mode == Mode::Talk && now - talkAt > 60000) stopTalk(false);
  if (mode == Mode::Crew && now - touchAt < 60000)
    for (auto& a : agents) if (!a.seen && now - a.since > 6000 && now - touchAt < now - a.since) a.seen = true;  // you touched it after it finished
  if (!asks.empty() && !nap && askCue && now - askCue > 60000) { host.sfx(Sfx::Ask); askCue = 0; }  // one reminder
  if (mode == Mode::Crew && !asks.empty() && now - touchAt > 15000) home();                       // you looked away; bring it back
  if (mode == Mode::Talk && now - barAt > 45) { barAt = now; memmove(bars, bars + 1, sizeof(bars) - sizeof(float)); bars[39] = level; level *= .6f; }

  if (mode == Mode::Read) {
    if (held && (int32_t)(now - heldAt) > 0) { heldAt = now + 70; scrollBy(held * READ_LH); }
    if (rows.empty() && now - modeAt > 8000) { home(); toast("No answer from your Mac", false); }
    if (now - touchAt > 300000) home();                            // put down half-read: back to watching
  }

  if (mode == Mode::Pick) {
    if (projects.opts.empty() && now - modeAt > 8000) { home(); toast("No answer from your Mac", false); }
    else if (now - touchAt > 90000) home();
  }

  uint32_t idle = now - touchAt;
  bool busy = false, fresh = false;
  for (auto& a : agents) { busy |= a.state == "work"; fresh |= !a.seen && now - a.since < 30000; }
  float want = update >= 0 || (mode == Mode::Read && idle < 180000) ? 1 : nap ? (now - napAt < 1800 ? .5f : 0)
             : mode == Mode::Talk || mode == Mode::Hearing || mode == Mode::Compose || idle < 45000 || fresh ? 1
             : !asks.empty() ? (now - askCue < 60000 && askCue ? 1.f : .55f) : busy || idle < 300000 ? .32f : .07f;
  light += (want - light) * .12f;
  if (want == 0 && light < .02f) light = 0;
}

// ---------------------------------------------------------------- drawing
// White words, orange buddies, black behind. No boxes. Everything sits on a thin line.

static int chip(Canvas& c, int x, int y, const std::string& k, const std::string& label, RGB bg) {  // the main action; returns the next x
  std::string s = k + " " + label;
  int w = textW(fSmall, s) + 12;
  c.box(x + w / 2.f, y + 8, w / 2.f, 8, 3, 0, bg);
  c.text(fSmall, x + 6, y, s, BG);
  return x + w + 10;
}
static int hint(Canvas& c, int x, int y, const std::string& k, const std::string& label) {
  return c.text(fSmall, c.text(fSmall, x, y, k, FG) + 5, y, label, DIM) + 12;
}
static void ground(Canvas& c, int y) { c.rect(8, y, c.w - 16, 1, FAINT); }
static void tickMark(Canvas& c, float x, float y, RGB col) { c.capsule(x, y + 4, x + 3, y + 7, 1, 1, col); c.capsule(x + 3, y + 7, x + 9, y, 1, 1, col); }

PetFrame Ui::frameFor(const Agent& a, float x, float y, float size, int idx) {
  PetFrame f;
  f.x = x; f.y = y; f.size = size; f.t = now / 1000.f; f.poseT = (now - (nap ? napAt : a.since)) / 1000.f; f.phase = idx * 2.37f; f.fresh = !a.seen; f.kids = a.kids;
  float s = (now - a.since) / 1000.f;
  bool asking = false;
  for (auto& q : asks) if (q.agent == a.id) { asking = true; f.question = q.kind == "choice"; }
  f.pose = nap ? Pose::Sleep : asking || a.state == "ask" ? Pose::Ask : a.state == "work" ? Pose::Work : a.state == "fail" ? Pose::Fail
         : a.state == "done" ? (a.seen && s > 600 ? Pose::Sleep : Pose::Done) : s > 600 ? Pose::Sleep : Pose::Idle;
  f.dizzy = dizzyAt && now - dizzyAt < 1800 ? 1 - (now - dizzyAt) / 1800.f : 0;
  float t = f.t * .35f + idx * 1.3f, seg = floorf(t);
  auto h = [](float n) { float v = sinf(n * 91.7f) * 43758.5f; return v - floorf(v); };
  float k = ease((t - seg) * 5);
  f.lookX = (h(seg - 1) * (1 - k) + h(seg) * k) * 2 - 1; f.lookY = (h(seg + 40) - .5f) * .6f;
  return f;
}

void Ui::drawStatus(Canvas& c) {  // the time, and on the right only what is worth knowing
  if (epoch > 0) {
    double e = epoch + (now - clockAt) / 1000.0 + tz;
    int m = (int)((long long)(e / 60) % 1440), hh = m / 60 % 12;
    char b[12]; snprintf(b, sizeof b, "%d:%02d", hh ? hh : 12, m % 60);
    c.text(fSmall, 8, 3, b, DIM);
  }
  std::string s = vol == 0 ? "muted" : "";
  if (link == 0) s += s.empty() ? "offline" : "  offline";
  if (battery >= 0) s += (s.empty() ? "" : "  ") + std::to_string(battery) + "%";
  c.text(fSmall, c.w - 8 - textW(fSmall, s), 3, s, battery >= 0 && battery < 20 ? FG : DIM);
}

void Ui::drawCrew(Canvas& c) {
  int n = agents.size();
  const int gy = 91, ny = 97, ay = 114;
  ground(c, gy);
  if (!n && !nap && now - bootAt < 2600) {  // hello: a flip, then the name types itself
    float s = (now - bootAt) / 1000.f;
    PetFrame f; f.x = 120; f.y = gy; f.size = 50; f.t = now / 1000.f; f.poseT = s; f.pose = Pose::Done; f.fresh = false;
    drawPet(c, lookFor("claude", 0), f);
    const std::string name = "Nacho";
    int typed = (int)clampf((s - .7f) * 9, 0, name.size()), x = 120 - textW(fTitle, name) / 2;
    x = c.text(fTitle, x, 101, name.substr(0, typed), FG);
    if (s > .7f && now / 300 % 2) c.rect(x + 2, 104, 8, 15, FG);
    return;
  }
  drawStatus(c);
  if (!n) {
    PetFrame f; f.x = 120; f.y = gy; f.size = 50; f.t = now / 1000.f; f.poseT = 9; f.pose = Pose::Sleep;
    drawPet(c, lookFor("claude", 0), f);
    c.textC(fBody, 120, ny, link ? "All quiet" : "Looking for your Mac", FG);
    c.textC(fSmall, 120, ay, link ? "Press A to start an agent" : "On your Mac: nacho run", FG);
    return;
  }
  Agent* s = selected();
  int si = 0;
  for (int i = 0; i < n; i++) if (agents[i].id == s->id) si = i;
  int show = std::min(n, 6), first = std::max(0, std::min(si - show / 2, n - show));
  static const float SZ[] = {0, 50, 46, 40, 34, 28, 24};
  float slot = 224.f / show, size = SZ[show];
  for (int i = 0; i < show; i++) {
    Agent& a = agents[first + i];
    float x = 8 + slot * (i + .5f);
    if (a.id == s->id && n > 1) c.rect((int)(x - slot / 2 + 4), gy, (int)slot - 8, 2, FG);  // the lit stretch of line is the one you're on
    PetFrame f = frameFor(a, x, gy, size, a.variant + first + i);
    f.room = slot / 2 - 5;
    drawPet(c, lookFor(a.provider, a.variant), f);
  }
  bool work = s->state == "work", done = s->state == "done", fail = s->state == "fail", ask = s->state == "ask";
  for (auto& q : asks) ask |= q.agent == s->id;
  std::string tag = ask ? "Needs you" : work ? "Working" : done ? "Done" : fail ? "Failed" : "Idle";
  bool readable = !ask && (done || fail) && s->reply;
  if (n > show) tag += "  " + std::to_string(si + 1) + "/" + std::to_string(n);
  int rw = textW(fSmall, tag);
  if (readable) { int w = textW(fSmall, "R") + 5 + textW(fSmall, "Read"); hint(c, 232 - w, ny + 1, "R", "Read"); rw += w + 10; c.text(fSmall, 232 - rw, ny + 1, tag, DIM); }
  else c.text(fSmall, 232 - rw, ny + 1, tag, ask ? FG : DIM);
  c.text(fBody, 8, ny, fit(fBody, s->name, 212 - rw), FG);
  std::string line = ask ? "Waiting for your answer" : work ? (s->act.empty() ? "Thinking" : s->act) : done || fail ? s->msg : "Ready";
  c.text(fSmall, 8, ay, fit(fSmall, line, 224), FG);
}

void Ui::drawAsk(Canvas& c) {
  Ask& a = asks.front();
  if (a.kind == "choice") { drawChoice(c, a); return; }
  Agent* g = find(a.agent);
  const int gy = 41;
  float age = (now - modeAt) / 1000.f;
  std::string head = fit(fTitle, a.title, 190);
  size_t typed = std::min(head.size(), (size_t)(age * 45));  // types itself in
  int tx = c.text(fTitle, 8, 2, head.substr(0, typed), FG);
  if (typed < head.size()) c.rect(tx + 1, 5, 8, 15, FG);
  int nx = c.text(fSmall, 8, 22, fit(fSmall, g ? g->name : "", 120), DIM);
  if (asks.size() > 1) c.text(fSmall, nx + 10, 22, "+" + std::to_string(asks.size() - 1) + " waiting", FG);
  ground(c, gy);
  PetFrame f; f.x = 217; f.y = gy; f.size = 26; f.pose = Pose::Read; f.t = now / 1000.f; f.kick = age < .5f ? sinf(age / .5f * 3.14f) : 0;
  drawPet(c, lookFor(g ? g->provider : "claude", g ? g->variant : 0), f);

  auto L = wrap(fMono, a.body, 214);
  const int lh = 14, y0 = 44; page = 5; lines = L.size();
  scroll = std::max(0, std::min(scroll, lines - page));
  bool more = scroll + page < lines;
  for (int i = 0; i < page && scroll + i < lines; i++) c.text(fMono, 8, y0 + i * lh, L[scroll + i], FG);
  if (lines > page) {  // scrollbar
    float H = page * lh - 6, hh = std::max(8.f, H * page / lines), yy = y0 + 4 + (H - hh) * scroll / (lines - page);
    c.rect(230, y0 + 4, 2, (int)H, FAINT); c.rect(230, (int)yy, 2, (int)hh, FG);
  }
  int x = 8, y = 117;
  if (!a.ok) { c.text(fSmall, x, y, "Answer this one on your Mac", DIM); return; }
  if (more) x = chip(c, x, y, "Y", "Read on", FG);          // orange only once Y really means yes
  else if (a.cut) x = c.text(fSmall, x, y, "Too long: approve on Mac", DIM) + 12;
  else x = chip(c, x, y, "Y", "Allow", PET);
  x = hint(c, x, y, "N", "Deny");
  if (!a.cut) hint(c, x, y, "Space", "Say why");
}

void Ui::drawChoice(Canvas& c, Ask& a) {
  Agent* g = find(a.agent);
  const int top = 23;
  std::string head = a.of > 1 ? std::to_string(a.i) + " of " + std::to_string(a.of) : "";
  if (a.multi) head += head.empty() ? "Pick any + Enter" : ", pick any + Enter";
  if (picking && kinds.size() > 1) hint(c, 206 - textW(fSmall, "Tab") - 5 - textW(fSmall, kinds[kind].desc), 4, "Tab", kinds[kind].desc);
  int nx = c.text(fSmall, 8, 4, fit(fSmall, picking ? "New agent" : g ? g->name : "", 90), DIM);
  c.text(fSmall, nx + 10, 4, fit(fSmall, head, 188 - nx), FG);
  ground(c, top - 1);
  PetFrame f; f.x = 222; f.y = top - 1; f.size = 17; f.pose = Pose::Read; f.t = now / 1000.f;
  drawPet(c, lookFor(picking && !kinds.empty() ? kinds[kind].label : g ? g->provider : "claude", g ? g->variant : 0), f);
  auto Q = wrap(fBody, a.body, 222);
  // Lay the column out first so the highlighted row can be scrolled into view.
  int y = Q.size() * 15 + 6, hy0 = 0, hy1 = 0;
  std::vector<int> ys;
  std::vector<std::string> D, T;
  for (size_t i = 0; i < a.opts.size(); i++) {
    ys.push_back(y);
    int h = 18;
    if ((int)i == hl) {
      T = wrap(fBody, a.opts[i].label, 192); h += (T.size() - 1) * 16;
      if (!a.opts[i].desc.empty()) { D = wrap(fSmall, a.opts[i].desc, 192); h += D.size() * 13 + 3; }
      hy0 = y; hy1 = y + h;
    }
    y += h;
  }
  int view = c.h - top - 4, want = hl < 0 ? 0 : std::max(0, std::min(hy0 - 4, y - view));
  if (hl >= 0 && hy1 - want > view) want = hy1 - view;
  if (hl >= 0 && hy1 <= view) want = 0;
  if (want > 0 && want < (int)Q.size() * 15) want = (want + 14) / 15 * 15 + 4;  // never leave half a line of the question
  scroll += (want - scroll) > 0 ? std::max(1, (want - scroll) / 3) : (want - scroll) < 0 ? std::min(-1, (want - scroll) / 3) : 0;
  c.clip(0, top, c.w, c.h - top);
  int oy = top + 2 - scroll;
  for (size_t i = 0; i < Q.size(); i++) c.text(fBody, 8, oy + i * 15, Q[i], FG);
  for (size_t i = 0; i < a.opts.size(); i++) {
    int Y = oy + ys[i];
    bool h = (int)i == hl, on = a.opts[i].on;
    int th = h ? (T.size() - 1) * 16 : 0, H = 18 + th + (h && !D.empty() ? D.size() * 13 + 3 : 0);
    if (h) c.box(120, Y + H / 2.f, 116, H / 2.f, 3, 0, FG);
    c.text(fBody, 10, Y, std::to_string(i + 1), h ? BG : on ? FG : DIM);
    if (on) tickMark(c, 219, Y + 5, h ? BG : PET);
    if (h) for (size_t q = 0; q < T.size(); q++) c.text(fBody, 26, Y + q * 16, T[q], BG);
    else c.text(fBody, 26, Y, fit(fBody, a.opts[i].label, on ? 186 : 204), FG);
    if (h) for (size_t q = 0; q < D.size(); q++) c.text(fSmall, 26, Y + 16 + th + q * 13, D[q], mix(FG, BG, .68f));
  }
  c.noClip();
  if (y - scroll > view + 3) for (int i = 0; i < 16; i++) c.rect(0, c.h - 16 + i, c.w, 1, BG, i / 15.f);  // fades out where there is more
}

void Ui::drawPick(Canvas& c) {
  if (!projects.opts.empty()) { drawChoice(c, projects); return; }
  c.text(fSmall, 8, 4, "New agent", DIM); ground(c, 22);
  c.text(fBody, 8, 28, "Getting your projects", DIM);
}

void Ui::drawCompose(Canvas& c) {
  Agent* g = find(target);
  bool deny = false;
  for (auto& q : asks) if (q.id == replyAsk) deny = q.kind != "choice";
  if (draft.size() != typedLen) { typedLen = draft.size(); typedAt = now; }
  c.text(fSmall, 8, 4, fit(fSmall, !replyAsk.empty() ? (deny ? "Deny, and say why" : "Your answer") : to(224), 224), DIM);
  ground(c, 22);
  auto L = wrap(fBody, draft, 196);
  const int y0 = 27, lh = 17;
  int first = std::max(0, (int)L.size() - 5), last = L.size() - 1 - first;
  if (!first) c.text(fBody, 8, y0, ">", DIM);
  for (size_t i = first; i < L.size(); i++) c.text(fBody, 22, y0 + (i - first) * lh, L[i], FG);
  float cx = 22 + textW(fBody, L.back()) + 7;
  if (draft.empty()) c.text(fBody, 40, y0, "Type, or hold G0 and talk", DIM);
  const std::string prov = dir >= 0 ? kinds[kind].label : g ? g->provider : "claude";
  PetFrame f; f.x = cx; f.y = y0 + last * lh + 16; f.size = 15; f.pose = Pose::Read; f.t = now / 1000.f; f.lookY = 0;  // the text cursor is the buddy
  f.kick = typedAt && now - typedAt < 160 ? sinf((now - typedAt) / 160.f * 3.14f) : 0;
  drawPet(c, lookFor(prov, 0), f);
  hint(c, chip(c, 8, 117, "Enter", dir >= 0 ? (draft.empty() ? "Blank session" : "Start") : deny ? "Deny + send" : "Send", FG), 117, "Esc", "Cancel");
}

void Ui::drawTalk(Canvas& c) {
  Agent* g = find(target);
  bool talk = mode == Mode::Talk;
  const int gy = 103;
  ground(c, gy);
  PetFrame f; f.x = 120; f.y = gy; f.size = 48; f.t = now / 1000.f; f.poseT = (now - modeAt) / 1000.f; f.level = clampf(level * 1.6f, 0, 1);
  f.pose = talk ? Pose::Listen : Pose::Think;
  drawPet(c, lookFor(g ? g->provider : "claude", g ? g->variant : 0), f);
  c.textC(fBody, 120, 3, !talk ? "Writing it down" : micLive ? "Speak now" : "One sec\u2026", talk && !micLive ? DIM : FG);
  if (talk) for (int i = 0; i < 18; i++) {  // your voice, rippling outwards from the buddy
    float h = 1 + clampf(bars[39 - i] * 1.6f, 0, 1) * 21, a = 1 - i / 20.f;
    for (int s = -1; s <= 1; s += 2) c.box(120 + s * (30 + i * 4.6f), 76, 1, h, 1, 0, micLive ? FG : FAINT, a);
  }
  c.textC(fSmall, 120, 113, talk ? (dir >= 0 ? to(224) : to(108) + ". Let go when done") : std::string("Esc to cancel"), DIM);
}

void Ui::drawRecap(Canvas& c) {
  std::string head = "While you were away";
  c.text(fTitle, 8, 3, head.substr(0, (now - modeAt) * 45 / 1000), FG);
  int rows = std::min<int>(news.size(), 3);
  for (int i = 0; i < rows; i++) {
    auto& q = news[news.size() - 1 - i];
    int y = 32 + i * 34, bx = (int)((1 - ease((now - modeAt) / 260.f - .6f - i * .45f)) * 240);
    bool ask = q.kind == "ask", fail = q.kind == "fail";
    Agent* g = find(q.agent);
    PetFrame f; f.x = bx + 20; f.y = y + 28; f.size = 23; f.t = now / 1000.f; f.poseT = fail ? 9 : 2; f.phase = i; f.fresh = false;
    f.pose = fail ? Pose::Fail : ask ? Pose::Idle : Pose::Done;
    drawPet(c, lookFor(g ? g->provider : "claude", g ? g->variant : 0), f);
    std::string tag = ask ? "Needs you" : fail ? "Failed" : "Done";
    int tw = textW(fSmall, tag);
    c.text(fSmall, bx + 232 - tw, y, tag, ask ? FG : DIM);
    c.text(fBody, bx + 42, y - 1, fit(fBody, q.name, 182 - tw), FG);
    c.text(fSmall, bx + 42, y + 14, fit(fSmall, q.text.empty() ? "Finished" : q.text, 190), FG);
  }
}

void Ui::drawHelp(Canvas& c) {
  c.text(fTitle, 8, 3, "Keys", FG);
  static const char* K[][2] = {{"Space", "Hold to talk, or hold G0"}, {"Enter", "Type a message"}, {"A", "Start a new agent"}, {", /", "Pick an agent"}, {"Y N", "Allow or deny"}, {"R", "Read its last reply"}, {"1-9", "Answer a question"}, {"- =", "Volume"}};
  for (int i = 0; i < 8; i++) { c.text(fSmall, 8, 26 + i * 13, K[i][0], FG); c.text(fSmall, 56, 26 + i * 13, K[i][1], DIM); }
}

void Ui::drawRead(Canvas& c) {
  Agent* g = find(readId);
  float d = readTo - readPos; readPos += fabsf(d) < 1 ? d : d * .4f;
  int last = std::max(0, readH - (READ_BAR - READ_TOP)), off = (int)lroundf(readPos);
  if (rows.empty()) c.text(fBody, 8, READ_TOP + 4, "Getting it", DIM);
  c.clip(0, READ_TOP, c.w, c.h - READ_TOP);
  bool keys = readTo <= 0 || readTo >= last, still = fabsf(readTo - readPos) < 1;
  for (auto& r : rows) {
    int y = READ_TOP + r.y - off;
    if (still && (y < READ_TOP || y + READ_LH > (keys ? READ_BAR : c.h) + 1)) continue;  // no half lines once it settles
    if (y <= READ_TOP - READ_LH) continue;
    if (y >= c.h) break;
    if (r.code) c.rect(8, y, 1, READ_LH, DIM);
    c.text(r.code ? fSmall : fBody, r.code ? 16 : 8, y, r.s, FG);
  }
  c.noClip();
  if (last) {
    float H = READ_BAR - READ_TOP - 8, h = std::max(8.f, H * H / readH);
    c.rect(233, READ_TOP + 4, 2, (int)H, FAINT); c.rect(233, READ_TOP + 4 + (int)((H - h) * readPos / last), 2, (int)h, FG);
  }
  if (keys) {                             // the keys, at either end; in between the words get the room
    c.rect(0, READ_BAR, c.w, c.h - READ_BAR, BG);
    int x = 8;
    if (g && g->say) x = hint(c, hint(c, x, 118, "Space", "Talk"), 118, "Enter", "Type");
    hint(c, x, 118, "Esc", "Back");
  }
  if (asks.empty()) c.text(fSmall, 8, 4, fit(fSmall, g ? g->name : "This agent has gone", 190), DIM);
  else { Agent* q = find(asks.front().agent); hint(c, 8, 4, "Esc", fit(fSmall, (q ? q->name : "An agent") + " needs you", 160)); }
  ground(c, READ_TOP - 2);
  PetFrame f; f.x = 222; f.y = READ_TOP - 2; f.size = 17; f.pose = Pose::Read; f.t = now / 1000.f;
  drawPet(c, lookFor(g ? g->provider : "claude", g ? g->variant : 0), f);
}

void Ui::drawUpdate(Canvas& c) {
  const int gy = 84;
  c.rect(20, gy, 200, 1, FAINT); c.rect(20, gy, 2 * update, 2, FG);
  PetFrame f; f.x = 20 + 2 * update; f.y = gy; f.size = 40; f.t = now / 1000.f; f.poseT = f.t; f.pose = Pose::Read; f.lookX = .6f;
  f.x = clampf(f.x, 34, 206);
  drawPet(c, lookFor("claude", 0), f);
  c.textC(fBody, 120, 93, update >= 100 ? "Restarting" : "Updating " + std::to_string(update) + "%", FG);
  c.textC(fSmall, 120, 113, "Leave me switched on", DIM);
}

void Ui::drawToast(Canvas& c) {
  if (!toastAt || now - toastAt > 2400) return;
  float age = now - toastAt, a = std::min(1.f, std::min(age / 120.f, (2400 - age) / 200.f));
  std::string s = fit(fSmall, toastText, 206);
  float w = textW(fSmall, s) + 16, x = 120 + (toastOk || age > 400 ? 0 : 4 * sinf(age * .05f) * (1 - age / 400)), y = -11 + 22 * a;  // a "no" shakes its head
  c.box(x, y, w / 2 + 2, 11, 5, 0, BG);
  c.box(x, y, w / 2, 9, 4, 0, FG);
  c.textC(fSmall, (int)x, (int)y - 8, s, BG);
}

void Ui::draw(Canvas& c) {
  c.noClip();
  c.rect(0, 0, c.w, c.h, BG);
  if (update >= 0) { drawUpdate(c); return; }
  if (mode == Mode::Ask && asks.empty()) go(Mode::Crew);
  if (nap) { drawCrew(c); return; }
  switch (mode) {
    case Mode::Crew: drawCrew(c); break;
    case Mode::Ask: drawAsk(c); break;
    case Mode::Compose: drawCompose(c); break;
    case Mode::Talk: case Mode::Hearing: drawTalk(c); break;
    case Mode::Recap: drawRecap(c); break;
    case Mode::Help: drawHelp(c); break;
    case Mode::Read: drawRead(c); break;
    case Mode::Pick: drawPick(c); break;
  }
  drawToast(c);
}
