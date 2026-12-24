// New firmware arriving over whichever link is up. It lands in the spare slot, so a failed
// or unwanted update leaves the running one untouched.
#pragma once
#include <Arduino.h>
#include <string>
namespace ota {
std::string build();                                   // identifies the running firmware: the start of its image's checksum
std::string onLine(const char* s, size_t n);           // a {"t":"fw",...} line; returns the reply
int percent();                                         // -1 when no update is running
void poll(bool linked);                                // linked: talking to the Mac
}
