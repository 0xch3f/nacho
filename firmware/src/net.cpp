#include "net.h"
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <mbedtls/gcm.h>
#include <esp_wifi.h>
#include <mbedtls/md.h>
#include <algorithm>
#include <vector>

namespace {
constexpr uint16_t PORT = 4747;
constexpr size_t MAXF = 4096;
WiFiServer server(PORT);
WiFiClient client;
mbedtls_gcm_context tx, rx;
bool ctx = false, authed = false, serving = false, haveKey = false, joining = false;
uint64_t nt = 0, nr = 0;
uint8_t key[32], mine[16];
uint32_t openedAt = 0, joinAt = 0, heardAt = 0, calledAt = 0, lonelyAt = 0;
IPAddress lastIp, macIp;                    // our address, and where the Mac was last seen
bool gotNonce = false;
uint8_t frame[MAXF + 16], plain[MAXF];
size_t have = 0;
std::string line, result, host, pendSsid, pendPass, pendKey;

// Networks it knows, the last one used first.
struct Known { std::string ssid, pass; };
constexpr size_t MAXNETS = 5;
std::vector<Known> nets;
std::vector<int> tries;                     // after a scan: which to try, best signal first
bool scanning = false, wasOn = false;
uint32_t offAt = 0, tryAt = 0, scanAt = 0, blind = 0;

void saveNets() {
  JsonDocument d; auto a = d.to<JsonArray>();
  for (auto& n : nets) { auto o = a.add<JsonArray>(); o.add(n.ssid); o.add(n.pass); }
  std::string s; serializeJson(d, s);
  Preferences p; p.begin("net", false); p.putString("nets", s.c_str()); p.remove("ssid"); p.remove("pass"); p.end();
}
void loadNets() {
  nets.clear();
  Preferences p; p.begin("net", true);
  String s = p.getString("nets", ""), old = p.getString("ssid", ""), w = p.getString("pass", "");
  p.end();
  JsonDocument d;
  if (s.length() && !deserializeJson(d, s.c_str())) for (JsonArrayConst o : d.as<JsonArrayConst>()) nets.push_back({o[0] | "", o[1] | ""});
  if (nets.empty() && old.length()) { nets.push_back({old.c_str(), w.c_str()}); saveNets(); }  // from version 1.0, which knew one
}
void remember(const std::string& ssid, const std::string& pass, bool first) {
  for (size_t i = 0; i < nets.size(); i++) if (nets[i].ssid == ssid) { nets.erase(nets.begin() + i); break; }
  if (nets.size() >= MAXNETS) nets.pop_back();
  nets.insert(first ? nets.begin() : nets.end(), Known{ssid, pass});
  saveNets();
}
void use(const Known& n) { tryAt = millis(); WiFi.begin(n.ssid.c_str(), n.pass.c_str()); }
void radioOn() {
  WiFi.mode(WIFI_STA); esp_wifi_set_storage(WIFI_STORAGE_RAM);   // the list above is the only copy of the passwords
  WiFi.setAutoReconnect(true); WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN); WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
}
// Offline for a while: look around, and try every known network in range, strongest first.
void roam() {
  uint32_t t = millis();
  if (!offAt) offAt = stamp(t);
  if (scanning) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING && t - scanAt < 12000) return;
    scanning = false; tries.clear();
    std::vector<std::pair<int, int>> found;                       // signal, which
    for (int k = 0; k < (int)nets.size(); k++) {
      int best = -999;
      for (int i = 0; i < n; i++) if (nets[k].ssid == WiFi.SSID(i).c_str()) best = std::max(best, (int)WiFi.RSSI(i));
      if (best > -999) found.push_back({best, k});
    }
    std::sort(found.rbegin(), found.rend());
    for (auto& f : found) tries.push_back(f.second);
    if (tries.empty()) tries.push_back(blind++ % nets.size());    // it may be hidden
    WiFi.scanDelete();
    use(nets[tries[0]]); return;
  }
  if (t - tryAt < 10000) return;                                  // give the current one a fair chance
  if (!tries.empty()) tries.erase(tries.begin());
  if (!tries.empty()) { WiFi.disconnect(); use(nets[tries[0]]); return; }
  if (scanAt && t - scanAt < (t - offAt < 300000 ? 15000u : 60000u)) return;  // less often once it's clearly out of range
  WiFi.disconnect(); scanAt = stamp(t);
  scanning = WiFi.scanNetworks(true) != WIFI_SCAN_FAILED;
}

void nonce(uint64_t n, uint8_t* o) { memset(o, 0, 12); for (int i = 0; i < 8; i++) o[11 - i] = n >> (8 * i); }
void derive(const char* label, const uint8_t* theirs, uint8_t* out) {
  uint8_t m[35]; memcpy(m, label, 3); memcpy(m + 3, mine, 16); memcpy(m + 19, theirs, 16);
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, 32, m, 35, out);
}
bool unhex(const std::string& h, uint8_t* o) {
  if (h.size() != 64) return false;
  for (int i = 0; i < 32; i++) { char b[3] = {h[i * 2], h[i * 2 + 1], 0}; char* e; o[i] = strtoul(b, &e, 16); if (*e) return false; }
  return true;
}
void reset() { client.stop(); authed = gotNonce = false; have = 0; line.clear(); nt = nr = 0; }
void serve() {
  if (serving) return;
  uint8_t m[6]; WiFi.macAddress(m);
  char h[24]; snprintf(h, sizeof h, "nacho-%02x%02x", m[4], m[5]);
  host = std::string(h) + ".local";
  MDNS.begin(h); MDNS.addService("nacho", "tcp", PORT);
  server.begin(); server.setNoDelay(true); serving = true;
}
// "I'm here", for a Mac that lost us. Signed, so a stranger can't send it somewhere else. The address is the packet's own.
void callOut() {
  uint8_t p[6 + 16 + 32] = {'N', 'A', 'C', 'H', 'O', '1'}, m[19] = {'b', 'c', 'n'};
  esp_fill_random(p + 6, 16); memcpy(m + 3, p + 6, 16);
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, 32, m, sizeof m, p + 22);
  WiFiUDP u;
  IPAddress to[2] = {macIp, WiFi.broadcastIP()};
  for (auto& a : to) if ((uint32_t)a && u.beginPacket(a, PORT)) { u.write(p, sizeof p); u.endPacket(); }
  u.stop();
}
void metMac() {
  IPAddress a = client.remoteIP();
  if (a == macIp) return;
  macIp = a;
  Preferences p; p.begin("net", false); p.putUInt("mac", (uint32_t)a); p.end();
}
bool readN(size_t want) {  // non-blocking: true once `want` bytes are buffered
  while (have < want) {
    int n = client.read(frame + have, want - have);
    if (n <= 0) return false;
    have += n;
  }
  return true;
}
}  // namespace

void net::begin() {
  Preferences p; p.begin("net", true);
  haveKey = p.getBytesLength("key") == 32 && p.getBytes("key", key, 32) == 32;
  macIp = IPAddress(p.getUInt("mac", 0));
  p.end();
  loadNets();
  if (!haveKey || nets.empty()) return;
  radioOn(); use(nets[0]);
}
std::string net::keep(const std::string& ssid, const std::string& pass) {
  if (!haveKey || ssid.empty()) return "{\"t\":\"wifi\",\"ok\":false,\"err\":\"Set up one network that is in range first\"}";
  bool current = !nets.empty() && nets[0].ssid == ssid;
  remember(ssid, pass, current); tries.clear();
  return "{\"t\":\"wifi\",\"ok\":true}";
}
std::string net::networks(const std::string& forget) {
  JsonDocument d; d["t"] = "nets";
  if (!forget.empty()) {
    size_t was = nets.size();
    for (size_t i = 0; i < nets.size(); i++) if (nets[i].ssid == forget) { nets.erase(nets.begin() + i); break; }
    if (nets.size() == was) d["err"] = "It doesn't know that network";
    else { saveNets(); tries.clear(); }
  }
  if (WiFi.status() == WL_CONNECTED) d["on"] = WiFi.SSID();
  auto a = d["list"].to<JsonArray>(); for (auto& n : nets) a.add(n.ssid);
  std::string s; serializeJson(d, s); return s;
}
bool net::saved() { return haveKey; }
std::string net::ip() { return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : ""; }

void net::join(const std::string& ssid, const std::string& pass, const std::string& k) {
  uint8_t t[32];
  if (!unhex(k, t) || ssid.empty()) { result = "{\"t\":\"wifi\",\"ok\":false,\"err\":\"Bad details\"}"; return; }
  pendSsid = ssid; pendPass = pass; pendKey = k; result.clear();
  reset();
  scanning = false; tries.clear();
  radioOn(); WiFi.disconnect(); delay(50); WiFi.begin(ssid.c_str(), pass.c_str());
  joining = true; joinAt = millis();
}
std::string net::joinResult() { std::string r; r.swap(result); return r; }

void net::poll(void (*onLine)(const char*, size_t)) {
  bool on = WiFi.status() == WL_CONNECTED;
  if (joining) {
    if (on && millis() - joinAt > 400) {  // only keep details that worked
      joining = false; unhex(pendKey, key); haveKey = true;
      Preferences p; p.begin("net", false);
      p.putBytes("key", key, 32); p.end();
      remember(pendSsid, pendPass, true);
      serve();
      result = "{\"t\":\"wifi\",\"ok\":true,\"ip\":\"" + std::string(WiFi.localIP().toString().c_str()) + "\",\"host\":\"" + host + "\"}";
      pendPass.clear(); pendKey.clear();
    } else if (millis() - joinAt > 18000) {
      joining = false; result = "{\"t\":\"wifi\",\"ok\":false,\"err\":\"Couldn't join. Check the name, password and that it's 2.4 GHz\"}";
      pendPass.clear(); pendKey.clear(); WiFi.disconnect();
      net::begin();                        // go back to the network that worked before, if any
    }
  }
  if (!on || !haveKey) {
    if (client) reset();
    wasOn = false;
    if (!joining && haveKey && !nets.empty()) roam();
    return;
  }
  if (!wasOn) {                           // whichever it joined goes first next time
    wasOn = true; offAt = scanAt = 0; tries.clear();
    if (scanning) { scanning = false; WiFi.scanDelete(); }
    std::string s = WiFi.SSID().c_str();
    for (size_t i = 1; i < nets.size(); i++) if (nets[i].ssid == s) { std::rotate(nets.begin(), nets.begin() + i, nets.begin() + i + 1); saveNets(); break; }
  }
  tryAt = millis();                       // when it drops, the radio gets 10 s to find its own way back
  if (WiFi.localIP() != lastIp) {         // moved to another part of the network: the old connection is dead
    lastIp = WiFi.localIP(); reset(); calledAt = 0; lonelyAt = millis();
    if (serving) { MDNS.end(); server.end(); serving = false; }
  }
  serve();
  if (authed && millis() - heardAt > 20000) reset();       // the Mac speaks every 5 s, so it's gone
  if (authed) lonelyAt = millis();
  else if (!calledAt || millis() - calledAt > (millis() - lonelyAt < 180000 ? 4000u : 30000u)) { calledAt = stamp(millis()); callOut(); }
  if (!client || !client.connected()) {
    if (client) reset();
    client = server.available();
    if (!client) return;
    client.setNoDelay(true);
    openedAt = millis(); have = 0; authed = gotNonce = false; nt = nr = 0; line.clear();
    esp_fill_random(mine, 16); client.write(mine, 16);
  }
  if (!authed && millis() - openedAt > 4000) { reset(); return; }  // don't let a stranger hold the slot
  if (!gotNonce) {
    if (!readN(16)) return;
    uint8_t a[32], b[32]; derive("m2d", frame, a); derive("d2m", frame, b);
    if (ctx) { mbedtls_gcm_free(&tx); mbedtls_gcm_free(&rx); }
    mbedtls_gcm_init(&tx); mbedtls_gcm_init(&rx); ctx = true;
    mbedtls_gcm_setkey(&rx, MBEDTLS_CIPHER_ID_AES, a, 256); mbedtls_gcm_setkey(&tx, MBEDTLS_CIPHER_ID_AES, b, 256);
    gotNonce = true; have = 0;
  }
  for (int k = 0; k < 8; k++) {
    if (!readN(2)) return;
    size_t n = frame[0] << 8 | frame[1];
    if (n < 17 || n > MAXF + 14) { reset(); return; }
    if (!readN(2 + n)) return;
    uint8_t iv[12]; nonce(nr++, iv);
    size_t L = n - 16;
    if (mbedtls_gcm_auth_decrypt(&rx, L, iv, 12, nullptr, 0, frame + 2 + L, 16, frame + 2, plain)) { reset(); return; }
    have = 0; heardAt = millis();
    if (!authed) { authed = true; metMac(); }
    for (size_t i = 0; i < L; i++) {
      if (plain[i] == '\n') { if (!line.empty()) onLine(line.data(), line.size()); line.clear(); }
      else if (line.size() < 24000) line += (char)plain[i];
    }
  }
}
bool net::up() { return authed && client.connected(); }
void net::drop() { reset(); }
void net::send(const char* d, size_t n) {
  static uint8_t out[2 + 2048 + 16];
  while (n && authed) {
    size_t L = n > 2048 ? 2048 : n; uint8_t iv[12]; nonce(nt++, iv);
    out[0] = (L + 16) >> 8; out[1] = (L + 16) & 255;
    if (mbedtls_gcm_crypt_and_tag(&tx, MBEDTLS_GCM_ENCRYPT, L, iv, 12, nullptr, 0, (const uint8_t*)d, out + 2, 16, out + 2 + L)) return;
    if (client.write(out, L + 18) != L + 18) { reset(); return; }
    d += L; n -= L;
  }
}
