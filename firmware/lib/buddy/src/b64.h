#pragma once
#include <stdint.h>
#include <string>
inline std::string b64(const uint8_t* d, size_t n) {
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o; o.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    o += A[v >> 18]; o += A[v >> 12 & 63]; o += i + 1 < n ? A[v >> 6 & 63] : '='; o += i + 2 < n ? A[v & 63] : '=';
  }
  return o;
}
inline std::string unb64(const char* s) {  // empty if it isn't valid
  std::string o; uint32_t v = 0; int bits = 0; size_t n = 0;
  for (; *s && *s != '='; s++, n++) {
    char c = *s;
    int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (d < 0) return "";
    v = v << 6 | d; bits += 6;
    if (bits >= 8) { bits -= 8; o += (char)(v >> bits & 255); }
  }
  return n % 4 == 1 ? "" : o;
}
