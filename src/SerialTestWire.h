#pragma once

#include <Logging.h>

#include <cstddef>
#include <cstdint>

#include "NetworkTestPort.h"

/// Where the serial test API reads and writes: the USB port, or the network connection (NetworkTestPort.h) when the
/// last command came from there. Loop task only.
namespace SerialTestApi::wire {

#if NETWORK_TEST_API
inline bool networkLast = false;
/// Says where the command about to run came from; its replies, and the events after it, go there.
inline void use(const bool network) { networkLast = network; }
inline bool onNetwork() { return networkLast; }

inline size_t write(const uint8_t* data, const size_t len) {
  return networkLast ? NetworkTestPort::write(data, len) : logSerial.write(data, len);
}
inline int available() { return networkLast ? NetworkTestPort::available() : logSerial.available(); }
inline int peek() { return networkLast ? NetworkTestPort::peek() : logSerial.peek(); }
inline int read() { return networkLast ? NetworkTestPort::read() : logSerial.read(); }
inline size_t read(uint8_t* out, const size_t len) {
  return networkLast ? NetworkTestPort::read(out, len) : logSerial.read(out, len);
}
/// A line or a stream was left unfinished because the host took no more.
inline void cut() {
  if (networkLast) {
    NetworkTestPort::drop("the host stopped reading");
  } else {
    markSerialLineCut();
  }
}
/// Whether the next line must end a cut one first. Before a line: the network gets the log lines from before it.
inline bool takeCut() {
  if (!networkLast) return takeSerialLineCut();
  NetworkTestPort::sendLog();
  return false;
}
#else
constexpr bool onNetwork() { return false; }
inline void use(bool) {}
inline size_t write(const uint8_t* data, const size_t len) { return logSerial.write(data, len); }
inline int available() { return logSerial.available(); }
inline int peek() { return logSerial.peek(); }
inline int read() { return logSerial.read(); }
inline size_t read(uint8_t* out, const size_t len) { return logSerial.read(out, len); }
inline void cut() { markSerialLineCut(); }
inline bool takeCut() { return takeSerialLineCut(); }
#endif

}  // namespace SerialTestApi::wire
