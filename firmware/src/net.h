// Encrypted Wi-Fi link. The key and network details arrive over USB only.
#pragma once
#include <Arduino.h>
#include <string>
inline uint32_t stamp(uint32_t t) { return t ? t : 1; }  // a time to remember, where 0 means never
namespace net {
void begin();                              // rejoins the last network, or any other it knows
void join(const std::string& ssid, const std::string& pass, const std::string& keyHex);
void poll(void (*onLine)(const char*, size_t));
bool up();                                 // an authenticated Mac is connected
bool saved();
void send(const char* d, size_t n);        // one line, newline included
std::string keep(const std::string& ssid, const std::string& pass);  // remember one that isn't in range; returns the reply
std::string networks(const std::string& forget);                     // the names it knows, after forgetting one
std::string ip();                          // empty when it isn't on a network
std::string joinResult();                  // non-empty once join() has succeeded or failed
void drop();
}
