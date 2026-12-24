// The buddy without the hardware. Speaks the device protocol on stdin/stdout and takes
// commands from the file named in $SIM_CTL, one per line:
//   key y | enter | esc | tab | type some words | talk clip.raw | motion x y z | shot out.ppm
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include "../firmware/lib/buddy/src/b64.h"
#include "../firmware/lib/buddy/src/ui.h"

static uint32_t ms() { static auto t0 = std::chrono::steady_clock::now(); return 1000 + std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); }
static std::vector<int16_t> clip; static size_t at = 0; static bool mic = false; static uint32_t micT = 0;
struct H : Host {
  void send(const std::string& l) override { std::string s = l + "\n"; if (write(1, s.data(), s.size()) < 0) exit(0); if (l.find("\"pcm\"") == std::string::npos) fprintf(stderr, "device> %s\n", l.c_str()); }
  void sfx(Sfx s) override { static const char* n[] = {"ask", "done", "fail", "tap", "sent", "deny", "recon", "recoff", "nap", "wake", "dizzy"}; fprintf(stderr, "sound: %s\n", n[(int)s]); }
  void pump(bool all) { while (at < clip.size() && (all || ms() - micT > at / 16)) { size_t n = std::min<size_t>(1024, clip.size() - at); send("{\"t\":\"pcm\",\"d\":\"" + b64((uint8_t*)&clip[at], n * 2) + "\"}"); at += n; } }
  void micStart() override { mic = true; at = 0; micT = ms(); }
  void micStop() override { pump(true); mic = false; }
  void volume(int) override {}
};
int main() {
  H h; Ui u(h); u.setLink(1); u.setBattery(80);
  static uint16_t A[240 * 135]; gfx::Canvas c(A, 240, 135);
  fcntl(0, F_SETFL, O_NONBLOCK);
  std::string in, ctl = getenv("SIM_CTL") ? getenv("SIM_CTL") : ""; size_t ctlPos = 0; bool talking = false;
  while (true) {
    pollfd p{0, POLLIN, 0}; poll(&p, 1, 25);
    char b[65536]; ssize_t n = read(0, b, sizeof b);
    if (n == 0) return 0;
    if (n > 0) in.append(b, n);
    for (size_t e; (e = in.find('\n')) != std::string::npos; in.erase(0, e + 1)) {
      if (in.compare(0, 9, "{\"t\":\"hi\"") == 0) h.send("{\"t\":\"hello\",\"app\":\"nacho\",\"v\":1,\"id\":\"sim\",\"fw\":\"sim\",\"wifi\":false}");
      else u.onLine(in.data(), e);
    }
    u.tick(ms());
    if (mic) { u.micLevel(.3f, true); h.pump(false); }
    if (talking && at >= clip.size() && ms() - micT > clip.size() / 16 + 200) { u.key({KeyCode::Talk, 0, false}); talking = false; }
    u.draw(c);
    if (ctl.empty()) continue;
    std::ifstream f(ctl); f.seekg(ctlPos); std::string l;
    while (std::getline(f, l)) {
      ctlPos += l.size() + 1;
      auto ch = [&](char q) { u.key({KeyCode::Char, q, true}); u.key({KeyCode::Char, q, false}); };
      auto kc = [&](KeyCode k) { u.key({k, 0, true}); u.key({k, 0, false}); };
      if (l.rfind("key ", 0) == 0) ch(l[4]); else if (l == "enter") kc(KeyCode::Enter); else if (l == "esc") kc(KeyCode::Esc); else if (l == "tab") kc(KeyCode::Tab);
      else if (l.rfind("type ", 0) == 0) for (char q : l.substr(5)) ch(q);
      else if (l.rfind("talk ", 0) == 0) { std::ifstream w(l.substr(5), std::ios::binary); std::string d((std::istreambuf_iterator<char>(w)), {}); clip.assign((int16_t*)d.data(), (int16_t*)d.data() + d.size() / 2); u.key({KeyCode::Talk, 0, true}); talking = u.recording(); }
      else if (l.rfind("motion ", 0) == 0) { float x, y, z; if (sscanf(l.c_str() + 7, "%f %f %f", &x, &y, &z) == 3) for (int i = 0; i < 60; i++) { usleep(20000); u.tick(ms()); u.motion(x, y, z); } }
      else if (l.rfind("shot ", 0) == 0) { u.draw(c); FILE* o = fopen(l.substr(5).c_str(), "wb"); fprintf(o, "P6 240 135 255\n"); for (auto q : A) { auto r = gfx::unpack(q); fputc(r.r, o); fputc(r.g, o); fputc(r.b, o); } fclose(o); }
    }
  }
}
