// Display simulator (Witch Reader #1067): what a panel model and a board give the harness.
//
// Ground truth is the glass. A model consumes what the real driver sends (the recording EpdBus's writes; for the
// T5S3, the calls into the LovyanGFX stand-in) and keeps the glass as the controller would leave it. At every
// activation it appends a RefreshEvent that says what the refresh drove from. The harness (Sim.h) owns the checks.
//
// Conventions every model follows:
//  - glass, 1 bpp, in the HOST frame's layout and sense: byte i of the frame buffer is byte i here, bit set = white.
//    A controller that stores the opposite sense, or scans mirrored, is translated by its model.
//  - grayMask, 1 bpp: bit set = the pixel shows a gray tone a gray waveform left, not plain black or white. glass keeps
//    the black/white value the pixel had before (what a B/W old plane would say of it).
//  - A refresh "drives" a pixel when its waveform moves it to the new plane's value. A driven pixel takes that value
//  and
//    loses its gray. A pixel that is not driven keeps both.
//  - The model never looks at what the host meant. It only applies the controller's rule to the controller's RAM.
#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "src/bus/EpdBus.h"

namespace freeink {
class FreeInkDisplay;
class PanelDriver;
}  // namespace freeink

namespace sim {
using Bytes = std::vector<uint8_t>;

inline int popcount8(uint8_t v) { return __builtin_popcount(v); }
inline int countBits(const Bytes& a) {
  int n = 0;
  for (uint8_t v : a) n += popcount8(v);
  return n;
}
inline int countDiff(const Bytes& a, const Bytes& b) {
  int n = 0;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += popcount8(uint8_t(a[i] ^ b[i]));
  return n;
}
inline Bytes inverted(Bytes a) {
  for (auto& v : a) v = uint8_t(~v);
  return a;
}

struct RefreshEvent {
  enum class Kind {
    Clean,         // every pixel (of the area) driven to the new plane
    Differential,  // only pixels where the controller's old plane and new plane differ are driven
    Gray,          // a gray waveform: pixels take tones by their two-plane code
    Other          // something the harness should not judge (a scrub, a blank, a power sequence)
  };
  Kind kind = Kind::Clean;
  bool windowed = false;  // less than the whole panel
  // Counted over the pixels of the area that rest black or white (a pixel on a gray tone equals no B/W plane):
  int baselineMismatch = 0;  // Differential: the old plane is not what the glass shows
  int leftWrong = 0;         // not driven although the glass is not the new plane's value
  int grayLeft = 0;          // pixels on a gray tone that the refresh did not drive
  std::string note;          // the controller's view, e.g. "0x22=FC OTP mode 2"
};

class PanelModel {
 public:
  virtual ~PanelModel() = default;
  virtual const char* name() const = 0;
  // One completed bus write: a command and the data that followed it. Called in order, once per write.
  virtual void feed(const freeink::EpdBus::Write&) {}

  int width = 0, height = 0, widthBytes = 0;
  Bytes glass;
  Bytes grayMask;
  std::vector<RefreshEvent> events;   // the harness drains this
  unsigned planeWrites = 0;           // full-plane RAM writes: the bus cost
  unsigned unknownWaveforms = 0;      // activations the model had to guess the waveform of
  std::vector<std::string> warnings;  // each distinct thing the model did not understand, once

  size_t planeBytes() const { return size_t(widthBytes) * height; }

 protected:
  void init(int w, int h) {
    width = w;
    height = h;
    widthBytes = w / 8;
    glass.assign(planeBytes(), 0xFF);  // a panel fresh from a full white clear
    grayMask.assign(planeBytes(), 0x00);
  }
  void warn(const std::string& what) {
    for (const auto& w : warnings)
      if (w == what) return;
    warnings.push_back(what);
  }
  // The physics, in one place. `area` (may be null = everything) limits the refresh to a window.
  RefreshEvent& driveClean(const Bytes& next, const Bytes* area, std::string note) {
    RefreshEvent e;
    e.kind = RefreshEvent::Kind::Clean;
    e.windowed = area != nullptr;
    e.note = std::move(note);
    for (size_t i = 0; i < glass.size(); ++i) {
      const uint8_t m = area ? (*area)[i] : 0xFF;
      glass[i] = uint8_t((glass[i] & ~m) | (next[i] & m));
      grayMask[i] &= uint8_t(~m);
    }
    events.push_back(std::move(e));
    return events.back();
  }
  RefreshEvent& driveDifferential(const Bytes& old, const Bytes& next, const Bytes* area, std::string note) {
    RefreshEvent e;
    e.kind = RefreshEvent::Kind::Differential;
    e.windowed = area != nullptr;
    e.note = std::move(note);
    for (size_t i = 0; i < glass.size(); ++i) {
      const uint8_t m = area ? (*area)[i] : 0xFF;
      const uint8_t driven = uint8_t((old[i] ^ next[i]) & m);
      const uint8_t rests = uint8_t(m & ~grayMask[i]);
      e.baselineMismatch += popcount8(uint8_t((old[i] ^ glass[i]) & rests));
      e.leftWrong += popcount8(uint8_t((glass[i] ^ next[i]) & rests & ~driven));
      e.grayLeft += popcount8(uint8_t(grayMask[i] & m & ~driven));
      glass[i] = uint8_t((glass[i] & ~driven) | (next[i] & driven));
      grayMask[i] &= uint8_t(~driven);
    }
    events.push_back(std::move(e));
    return events.back();
  }
  // A gray waveform: the pixels in `toned` end on a gray tone; the pixels in `toBw` are driven to `next`.
  RefreshEvent& driveGray(const Bytes& toned, const Bytes* toBw, const Bytes* next, std::string note) {
    RefreshEvent e;
    e.kind = RefreshEvent::Kind::Gray;
    e.note = std::move(note);
    for (size_t i = 0; i < glass.size(); ++i) {
      if (toBw && next) {
        glass[i] = uint8_t((glass[i] & ~(*toBw)[i]) | ((*next)[i] & (*toBw)[i]));
        grayMask[i] &= uint8_t(~(*toBw)[i]);
      }
      grayMask[i] |= toned[i];
    }
    events.push_back(std::move(e));
    return events.back();
  }
  RefreshEvent& other(std::string note) {
    RefreshEvent e;
    e.kind = RefreshEvent::Kind::Other;
    e.note = std::move(note);
    events.push_back(std::move(e));
    return events.back();
  }
};

// One board as the firmware builds it: the profile the driver reads, the driver the facade selects, the model of its
// panel, and the two HAL facts that change how the app lends (lib/hal/HalCapabilities.h).
class Board {
 public:
  virtual ~Board() = default;
  std::string id;                       // "x4-ssd1677-pp-otp"
  std::string title;                    // "Xteink X4, SSD1677, RAM ping-pong on in OTP"
  std::string env;                      // the firmware env that builds it
  bool keepsSecondaryBuffer = false;    // HalCapabilities.h:357-363: BOARD_HAS_PSRAM. Lends take the PSRAM arena.
  bool needsHalfRefreshSettle = false;  // HalCapabilities.h:122-124: ACTIVE.displayController == UC8253
  bool hasRun = true;                   // false: an experimental board that has never run here
  // Before the facade is constructed: BoardConfig::ACTIVE, simRegisterRead, a fresh driver singleton.
  virtual void prepare() = 0;
  // Between construction and begin(): what main.cpp's panel selection does (setDisplayX3() ...).
  virtual void select(freeink::FreeInkDisplay&) {}
  virtual PanelModel& model() = 0;
};

using BoardFactory = std::function<std::unique_ptr<Board>()>;
inline std::vector<BoardFactory>& boardRegistry() {
  static std::vector<BoardFactory> all;
  return all;
}
struct RegisterBoard {
  explicit RegisterBoard(BoardFactory f) { boardRegistry().push_back(std::move(f)); }
};

// The drivers are function-local singletons whose state outlives a facade (xxxDriver() in each driver .cpp). A case
// starts from a cold driver: rebuilt in place, with the constructor arguments the caller saved from the old one.
template <class D, class... A>
void rebuildDriver(D& singleton, A&&... args) {
  singleton.~D();
  new (&singleton) D(std::forward<A>(args)...);
}

}  // namespace sim
