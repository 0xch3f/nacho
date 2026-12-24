// Cardputer ADV glue: screen, keys, sound, mic, motion, and whichever link is up.
#include <ArduinoJson.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <hal/usb_serial_jtag_ll.h>
#include <b64.h>
#include <ui.h>
#include <sounds.h>
#include "net.h"
#include "ota.h"

#define FW "1.2.1"
SET_LOOP_TASK_STACK_SIZE(16 * 1024);
static constexpr int W = 240, H = 135, LED = 21;
static uint32_t drawUs = 0;           // smoothed cost of one frame, reported to the Mac
static uint16_t *frame;
static uint32_t usbAt = 0;            // last line heard over USB
static Preferences prefs;

static uint32_t wroteAt = 0;          // last line sent over USB

static bool usbUp() { return usbAt && millis() - usbAt < 12000 && Serial; }
static void transmit(const std::string& s) {
  std::string l = s + "\n";
  if (usbUp()) { Serial.write((const uint8_t*)l.data(), l.size()); wroteAt = stamp(millis()); }
  else if (net::up()) net::send(l.data(), l.size());
}

// ------------------------------------------------------------------ sound
static int volume = 2; static bool micOn = false;
static void applyVolume() { static const uint8_t v[] = {0, 90, 165, 250}; M5.Speaker.setVolume(v[volume]); }
static void say(Sfx s) {  // never quite the same pitch twice, like a real animal
  const Sound& v = SOUNDS[(int)s];
  if (v.d && volume && !micOn) M5.Speaker.playRaw(v.d, v.n, SOUND_HZ * (950 + esp_random() % 100) / 1000, false, 1, 0, true);
}

// ------------------------------------------------------------------ mic
// Speaker and mic share the audio codec's clock pins, so only one can run at a time.
static constexpr size_t CHUNK = 1024, RING = 6;
static int16_t pcm[RING][CHUNK];
static uint32_t queued = 0, taken = 0; static bool heardAny = false;
extern Ui ui;
static void takeChunk(const int16_t* d) {
  int32_t mean = 0; for (size_t i = 0; i < CHUNK; i++) mean += d[i]; mean /= (int)CHUNK;
  float sum = 0; int nz = 0;
  for (size_t i = 0; i < CHUNK; i++) { float v = d[i] - mean; sum += v * v; nz += d[i] != 0; }
  if (nz > (int)CHUNK / 8) heardAny = true;                 // the codec sends pure zeros while it warms up
  if (!heardAny) return;
  float rms = sqrtf(sum / CHUNK) / 32768.f;
  ui.micLevel(gfx::clampf((20 * log10f(rms + 1e-6f) + 62) / 44, 0, 1), true);
  transmit("{\"t\":\"pcm\",\"d\":\"" + b64((const uint8_t*)d, CHUNK * 2) + "\"}");
}
static void pumpMic() {
  if (!micOn) return;
  while (M5.Mic.isRecording() < 2 && queued - taken < RING - 1) { if (!M5.Mic.record(pcm[queued % RING], CHUNK, 16000)) break; queued++; }
  uint32_t finished = queued - M5.Mic.isRecording();
  while ((int32_t)(finished - taken) > 0) takeChunk(pcm[taken++ % RING]);
}

struct Device : Host {
  void send(const std::string& l) override { transmit(l); }
  void sfx(Sfx s) override { say(s); }
  void micStart() override {
    M5.Speaker.stop(); M5.Speaker.end();
    queued = taken = 0; heardAny = false; micOn = M5.Mic.begin();
  }
  void micStop() override {
    if (!micOn) return;
    uint32_t t = millis();
    while (M5.Mic.isRecording() && millis() - t < 200) { uint32_t f = queued - M5.Mic.isRecording(); while ((int32_t)(f - taken) > 0) takeChunk(pcm[taken++ % RING]); delay(2); }
    while ((int32_t)(queued - taken) > 0) takeChunk(pcm[taken++ % RING]);
    M5.Mic.end(); micOn = false;
    M5.Speaker.begin(); applyVolume();
  }
  void volume(int v) override { ::volume = v; applyVolume(); prefs.putInt("vol", v); }
} device;
Ui ui(device);

// ------------------------------------------------------------------ input
static void readKeys() {
  // Tracked by physical key, so releasing Shift first can't turn a held '!' into a new '1'.
  struct Held { Point2D_t at; char c; };
  static std::vector<Held> held; static bool g0 = false; static uint32_t delAt = 0;
  auto& kb = M5Cardputer.Keyboard;
  const auto& list = kb.keyList();
  bool shift = kb.keysState().shift;
  auto same = [](const Point2D_t& a, const Point2D_t& b) { return a.x == b.x && a.y == b.y; };
  auto event = [](char c, bool down) -> KeyEvent {
    switch ((uint8_t)c) {
      case KEY_ENTER: return {KeyCode::Enter, 0, down};
      case KEY_BACKSPACE: return {KeyCode::Del, 0, down};
      case KEY_TAB: return {KeyCode::Tab, 0, down};
      case '`': return {KeyCode::Esc, 0, down};
      default: return {KeyCode::Char, c, down};
    }
  };
  for (size_t i = 0; i < held.size();) {
    bool still = false;
    for (auto& p : list) still |= same(p, held[i].at);
    if (still) { i++; continue; }
    char c = held[i].c; held.erase(held.begin() + i);
    ui.key(event(c, false));
  }
  for (auto& p : list) {
    bool known = false;
    for (auto& h : held) known |= same(h.at, p);
    if (known) continue;
    KeyValue_t v = kb.getKeyValue(p);
    uint8_t first = v.value_first;
    if (first == KEY_FN || first == KEY_OPT || first == KEY_LEFT_CTRL || first == KEY_LEFT_SHIFT || first == KEY_LEFT_ALT) continue;
    char c = shift && first != '`' ? v.value_second : v.value_first;
    held.push_back({p, c});
    if (first == KEY_BACKSPACE) delAt = millis() + 380;
    ui.key(event(c, true));
  }
  for (auto& h : held) if ((uint8_t)h.c == KEY_BACKSPACE && (int32_t)(millis() - delAt) > 0) { delAt = millis() + 70; ui.key({KeyCode::Del, 0, true}); }  // auto-repeat
  bool b = M5.BtnA.isPressed();
  if (b != g0) { g0 = b; ui.key({KeyCode::Talk, 0, b}); }
}

static void onLine(const char* s, size_t n) {
  if (n >= 9 && !strncmp(s, "{\"t\":\"hi\"", 9)) {
    char b[320]; snprintf(b, sizeof b, "{\"t\":\"hello\",\"app\":\"nacho\",\"v\":1,\"id\":\"%012llx\",\"fw\":\"" FW "\",\"build\":\"%s\",\"up\":%lu,\"wifi\":%s,\"board\":%d,\"screen\":\"%dx%d\",\"ip\":\"%s\"}", (unsigned long long)ESP.getEfuseMac(), ota::build().c_str(), (unsigned long)millis(), net::saved() ? "true" : "false", (int)M5.getBoard(), (int)M5.Display.width(), (int)M5.Display.height(), net::ip().c_str());
    transmit(b); return;
  }
  if (n >= 9 && !strncmp(s, "{\"t\":\"fw\"", 9)) { std::string r = ota::onLine(s, n); if (!r.empty()) transmit(r); return; }
  if (n >= 11 && !strncmp(s, "{\"t\":\"nets\"", 11)) { JsonDocument d; deserializeJson(d, s, n); transmit(net::networks(d["forget"] | "")); return; }
  ui.onLine(s, n);
}
static void onUsbLine(const char* s, size_t n) {
  usbAt = millis();
  if (n >= 11 && !strncmp(s, "{\"t\":\"wifi\"", 11)) {   // accepted over the cable only
    JsonDocument d; if (deserializeJson(d, s, n)) return;
    if (d["later"] | false) transmit(net::keep(d["ssid"] | "", d["pass"] | ""));
    else net::join(d["ssid"] | "", d["pass"] | "", d["key"] | "");
    return;
  }
  onLine(s, n);
}
// The Arduino core sometimes queues a line without starting to send it, so it sits there until the next one.
static void nudgeUsb() {
  static uint32_t at = 0; uint32_t now = millis();
  if (!wroteAt || now - at < 15) return;
  at = now;
  if (now - wroteAt > 600) { wroteAt = 0; return; }
  usb_serial_jtag_ll_txfifo_flush(); usb_serial_jtag_ll_ena_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
}
static void pollUsb() {
  static std::string line; static char b[512];
  for (int k = 0; k < 16 && Serial.available(); k++) {
    int n = Serial.read((uint8_t*)b, std::min<int>(sizeof b, Serial.available()));
    for (int i = 0; i < n; i++) { if (b[i] == '\n') { if (!line.empty()) onUsbLine(line.data(), line.size()); line.clear(); } else if (line.size() < 24000) line += b[i]; }
  }
}

void setup() {
  Serial.setRxBufferSize(8192); Serial.setTxBufferSize(8192); Serial.setTxTimeoutMs(50);
  auto cfg = M5.config(); cfg.serial_baudrate = 115200;
  M5Cardputer.begin(cfg, true);
  M5.Display.setRotation(0);                                   // M5GFX 0.3 already has the Cardputer upright here; 1 turned it on its side
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(1);   // older versions count from portrait
  frame = (uint16_t*)heap_caps_malloc(W * H * 2, MALLOC_CAP_DMA);
  if (!frame) { M5.Display.print("Out of memory"); while (true) delay(1000); }
  if (!M5.Imu.isEnabled()) M5.Imu.begin();
  prefs.begin("buddy", false); volume = prefs.getInt("vol", 2); ui.setVolume(volume);
  M5.Speaker.begin(); applyVolume();
  net::begin();
}

void loop() {
  static uint32_t frameAt = 0, imuAt = 0, batAt = 0; static int shownLight = -1; static bool asleep = false; static gfx::RGB led = {1, 1, 1};
  uint32_t now = millis();
  M5Cardputer.update();
  pollUsb(); nudgeUsb(); net::poll(onLine);
  std::string r = net::joinResult(); if (!r.empty()) transmit(r);
  ota::poll(usbUp() || net::up()); ui.setUpdate(ota::percent());
  ui.setLink(usbUp() ? 1 : net::up() ? 2 : 0);
  ui.tick(now); readKeys(); pumpMic();
  if (now - imuAt >= 20) { imuAt = now; float x, y, z; if (M5.Imu.getAccel(&x, &y, &z)) ui.motion(x, y, z); }
  if (!batAt || now - batAt > 20000) { batAt = now; int p = M5.Power.getBatteryLevel(); ui.setBattery(p); transmit("{\"t\":\"bat\",\"pct\":" + std::to_string(p) + ",\"frame_ms\":" + std::to_string(drawUs / 1000) + ",\"heap\":" + std::to_string(ESP.getFreeHeap()) + "}"); }

  int light = (int)(ui.backlight() * 200);
  if (light != shownLight) { shownLight = light; M5.Display.setBrightness(light); }
  if ((light == 0) != asleep) { asleep = light == 0; if (asleep) M5.Display.sleep(); else M5.Display.wakeup(); }
  gfx::RGB c = ui.led(); if (memcmp(&c, &led, 3)) { led = c; neopixelWrite(LED, c.r, c.g, c.b); }

  uint32_t every = ui.backlight() > .5f ? 33 : 80;           // slower when dimmed saves battery
  if (!asleep && now - frameAt >= every) {
    frameAt = now; uint32_t t0 = micros();
    gfx::Canvas c(frame, W, H);
    ui.draw(c);
    M5.Display.pushImage(0, 0, W, H, (const lgfx::rgb565_t*)frame);
    drawUs = (drawUs * 7 + (micros() - t0)) / 8;
  } else delay(asleep ? 15 : 1);
}
