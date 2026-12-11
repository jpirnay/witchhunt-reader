#pragma once
// Host stand-in for Arduino. The GPIO fake is the SDK's (test/host/run_picco.py): a bit-banged register read on the
// panel's pins, answered by simRegisterRead (command, byte index) when a model installs it.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "BoardConfig.h"
#define HIGH 1
#define LOW 0
#define INPUT 1
#define OUTPUT 3
#define INPUT_PULLUP 5
#define PROGMEM
#define pgm_read_byte(p) (*(p))
#define memcpy_P memcpy
inline unsigned long fakeMillis = 0;
inline unsigned long millis() { return ++fakeMillis; }
inline unsigned long micros() { return ++fakeMillis * 1000UL; }
inline unsigned long fakeDelayMs = 0;
inline void delay(unsigned long ms) {
  fakeDelayMs += ms;
  fakeMillis += ms;
}
inline void delayMicroseconds(unsigned) {}
inline void yield() {}
inline std::function<uint8_t(uint8_t, int)> simRegisterRead;
inline int fakePanelCommand = -1;
inline int fakeLevels[64], fakeModes[64], fakeBit, fakeShift;
typedef int gpio_num_t;
inline void gpio_hold_dis(gpio_num_t) {}
inline void gpio_hold_en(gpio_num_t) {}
inline void pinMode(int p, int m) {
  if (p >= 0 && p < 64) fakeModes[p] = m;
}
inline void digitalWrite(int p, int v) {
  if (p < 0 || p >= 64) return;
  const auto& d = BoardConfig::ACTIVE.display;
  if (p == d.cs && !v && fakeLevels[p]) fakeBit = fakeShift = 0;  // new transaction
  const bool rising = p == d.sclk && v && !fakeLevels[p];
  fakeLevels[p] = v;
  if (!rising || fakeLevels[d.cs]) return;
  if (!fakeLevels[d.dc]) {  // command phase: shift in MOSI
    fakeShift = (fakeShift << 1) | fakeLevels[d.mosi];
    if (++fakeBit == 8) {
      fakePanelCommand = fakeShift & 0xFF;
      fakeBit = 0;
    }
  } else if (fakeModes[d.mosi] != OUTPUT) {
    ++fakeBit;  // read phase: next bit on each clock
  }
}
inline int digitalRead(int p) {
  const auto& d = BoardConfig::ACTIVE.display;
  if (p != d.mosi || fakeModes[p] == OUTPUT || !simRegisterRead || fakePanelCommand < 0) return 0;
  return (simRegisterRead(uint8_t(fakePanelCommand), fakeBit / 8) >> (7 - fakeBit % 8)) & 1;
}
struct FakeSerial {
  explicit operator bool() const { return false; }
  template <class... A>
  void printf(const char*, A...) {}
  template <class A>
  void println(const A&) {}
  template <class A>
  void print(const A&) {}
  void flush() {}
};
inline FakeSerial Serial;
