// UltraChip KW-mode controller model for the Murphy M3 (UC8253, Uc8253MurphyDriver) and the EEGO Reader A4 (UC8279C,
// Uc8279cA4Driver). Evidence, command by command, and the assumptions A-MUR-n / A-A4-n: models/MurphyA4.md.
//
// "p. n" is the page footer of docs/vendor/UC8253.pdf (UC8253c rev 0.61). There is no UC8279C sheet: the A4 is read
// with the UC8253 command set as the family reference (A-A4-1).
//
// The controller's rule, as modelled:
//  - Two RAM planes: DTM1 (0x10, "OLD" data in KW mode, p. 20) and DTM2 (0x13, "NEW" data, p. 21).
//  - PSR (0x00, p. 14) bit 5 REG: 1 = the waveform comes from the LUT registers 0x20-0x24, 0 = from OTP.
//  - CDI (0x50, p. 29) bits 5:4 DDX: which LUT register a pixel's {NEW, OLD} pair takes. DDX = 01: 11 -> 0x21 (LUTWW),
//    10 -> 0x22 (LUTKW), 01 -> 0x23 (LUTWK), 00 -> 0x24 (LUTKK). DDX = 00: the same with both bits inverted.
//  - LUT registers (p. 22-24): groups of 7 bytes: the group repeat, four phases of level[7:6] | frames[5:0], two
//    state repeats. Level 01 (VSH) darkens, 10 (VSL) whitens (Uc8253MurphyLuts.h:13).
//  - DRF (0x12, p. 20) runs each pixel's register. What a register does to a pixel is read from its frames (A-MUR-2).
//  - A hardware reset puts the registers at their defaults and keeps the RAM.
//
// Whether a refresh is clean, differential or gray is decided from the four registers alone: the model never knows
// which driver function ran.
#pragma once
#include <array>
#include <cstdio>

#include "Model.h"

namespace sim {

// What a hardware reset looks like in the write stream. The Murphy board installs EpdBus::onReset to push it
// (boards/MurphyA4.h); no UltraChip command is 0xFF with this transaction count.
inline constexpr uint8_t kMurphyResetMarkerCommand = 0xFF;
inline constexpr unsigned kMurphyResetMarkerTxn = 0xDEADu;
inline freeink::EpdBus::Write murphyResetMarker() { return {kMurphyResetMarkerCommand, {}, kMurphyResetMarkerTxn}; }

class MurphyA4KwModel : public PanelModel {
 public:
  enum class Wire {
    MurphyRotated,   // 240 x 416 controller under a 416 x 240 host frame: Uc8253MurphyDriver::writeRotated
    A4FlippedPadded  // rows bottom-up, then 48 padding rows: Uc8279cA4Driver::writeFrame
  };
  struct Traits {
    const char* name;
    Wire wire;
    bool tradesRoles;      // A-MUR-1: after a DRF, 0x10 and 0x13 trade roles until the next reset
    bool resetAtPsrWrite;  // A-A4-2: the reset is a GPIO toggle the bus does not see; PSR is only written after one
    uint8_t psrDefault;    // p. 14: 0x0F (REG = 0)
    uint8_t cdiDefault;    // p. 29: 0xD7 (DDX = 01)
  };

  MurphyA4KwModel(int w, int h, Traits t) : _t(t) {
    init(w, h);
    _ram[0].assign(planeBytes(), 0xFF);
    _ram[1].assign(planeBytes(), 0xFF);
    reset();
  }
  const char* name() const override { return _t.name; }
  unsigned resets = 0;
  unsigned refreshes = 0;

  void feed(const freeink::EpdBus::Write& w) override {
    const auto& b = w.bytes;
    if (w.command == kMurphyResetMarkerCommand && w.transactions == kMurphyResetMarkerTxn && b.empty()) {
      reset();
      return;
    }
    switch (w.command) {
      case 0x00:  // PSR, p. 14
        if (_t.resetAtPsrWrite) reset();
        if (!b.empty()) _psr = b[0];
        break;
      case 0x10:  // DTM1, p. 20
      case 0x13:  // DTM2, p. 21
        writeRam(w.command == 0x10 ? 0 : 1, b);
        break;
      case 0x20:
      case 0x21:
      case 0x22:
      case 0x23:
      case 0x24:  // LUTC, LUTWW, LUTKW, LUTWK, LUTKK, p. 22-24
        _lut[w.command - 0x20] = b;
        _lutLoaded[w.command - 0x20] = true;
        break;
      case 0x50:  // CDI, p. 29
        if (!b.empty()) _cdi = b[0];
        break;
      case 0x12:  // DRF, p. 20
        refresh();
        break;
      case 0x90:
      case 0x91:
      case 0x92:  // partial window, partial in, partial out: neither driver sends them
        warn("partial-window command: not modelled");
        break;
      default:
        break;  // power, booster, PLL, resolution, VCOM, TCON, deep sleep: nothing the planes or the glass depend on
    }
  }

 protected:
  // A-MUR-2. Frames of one polarity that take a pixel all the way, and the run too short to move it.
  static constexpr int kFullDark = 8;    // Uc8253MurphyLuts.h:56: "VSH reaches black in about 8 frames"
  static constexpr int kFullLight = 12;  // the measured table at :90-91: 12 frames of VSL from black = 94 %, 16 = 98 %
  static constexpr int kNoDrive = 1;     // the same table: 1 frame = 0 %
  enum class Act { None, Black, White, ToneDark, ToneLight, ToneMixed };

  void reset() {
    ++resets;
    _psr = _t.psrDefault;
    _cdi = _t.cdiDefault;
    for (auto& l : _lut) l.clear();
    for (auto& l : _lutLoaded) l = false;
    _traded = false;
  }

  void writeRam(int plane, const Bytes& b) {
    Bytes& ram = _ram[plane];
    if (_t.wire == Wire::MurphyRotated) {
      // Controller row cy is host column cy; controller column cx is host row (H - 1 - cx).
      const int ctrlWb = height / 8;
      if (b.size() != size_t(ctrlWb) * width) {
        warn("RAM write that is not a whole plane");
        return;
      }
      for (int cy = 0; cy < width; ++cy)
        for (int cx = 0; cx < height; ++cx) {
          const bool bit = b[size_t(cy) * ctrlWb + cx / 8] & (0x80 >> (cx % 8));
          uint8_t& host = ram[size_t(height - 1 - cx) * widthBytes + cy / 8];
          const uint8_t m = uint8_t(0x80 >> (cy % 8));
          host = bit ? uint8_t(host | m) : uint8_t(host & ~m);
        }
    } else {
      if (b.size() < planeBytes() || b.size() % size_t(widthBytes) != 0) {
        warn("RAM write that is not a whole plane");
        return;
      }
      for (int row = 0; row < height; ++row)
        std::memcpy(&ram[size_t(height - 1 - row) * widthBytes], &b[size_t(row) * widthBytes], size_t(widthBytes));
    }
    ++planeWrites;
  }

  // A-MUR-2: the register's runs of one polarity (0 V between them does not split a run), with the runs at the end
  // that are too short to move a pixel dropped. The last run decides.
  Act registerAct(int reg) const {
    const Bytes& l = _lut[reg];
    struct Run {
      int sign, frames;
    };
    std::vector<Run> runs;
    for (size_t g = 0; g + 7 <= l.size(); g += 7) {
      const int repeats = l[g] > 4 ? 4 : l[g];  // a repeat of 0 runs nothing
      for (int r = 0; r < repeats; ++r)
        for (int phase = 1; phase <= 4; ++phase) {
          const int level = l[g + phase] >> 6, frames = l[g + phase] & 0x3F;
          if (level == 0 || frames == 0) continue;
          const int sign = level == 2 ? -1 : +1;  // 01 VSH and 11 VDHR darken, 10 VSL whitens
          if (!runs.empty() && runs.back().sign == sign)
            runs.back().frames += frames;
          else
            runs.push_back({sign, frames});
        }
    }
    while (!runs.empty() && runs.back().frames <= kNoDrive) runs.pop_back();
    if (runs.empty()) return Act::None;
    const Run tail = runs.back();
    if (tail.sign > 0 && tail.frames >= kFullDark) return Act::Black;
    if (tail.sign < 0 && tail.frames >= kFullLight) return Act::White;
    bool dark = false, light = false;
    for (const Run& r : runs) (r.sign > 0 ? dark : light) = true;
    if (dark && light) return Act::ToneMixed;
    return dark ? Act::ToneDark : Act::ToneLight;
  }

  // The LUT register (0x21..0x24, as an index 1..4) of an {OLD, NEW} pair, p. 29.
  int registerOf(bool oldBit, bool newBit) const {
    if (((_cdi >> 4) & 3) == 0) oldBit = !oldBit, newBit = !newBit;  // DDX = 00
    if (newBit) return oldBit ? 1 : 2;
    return oldBit ? 3 : 4;
  }

  void refresh() {
    ++refreshes;
    const Bytes& old = _ram[_traded ? 1 : 0];
    const Bytes& next = _ram[_traded ? 0 : 1];
    const bool traded = _traded;
    if (_t.tradesRoles) _traded = true;
    char note[160];
    if (!(_psr & 0x20)) {  // REG = 0: OTP. Neither driver refreshes this way.
      ++unknownWaveforms;
      warn("DRF with PSR REG = 0 (OTP waveform): contents unknown, taken as a clean refresh");
      std::snprintf(note, sizeof note, "PSR=%02X OTP (guessed)", _psr);
      driveClean(next, nullptr, note);
      return;
    }
    if (_cdi & 0x20) {  // DDX[1] = 1: LUT by NEW alone (p. 29). Neither driver sends it.
      ++unknownWaveforms;
      warn("DRF with CDI DDX[1] = 1: not modelled, taken as a clean refresh");
      std::snprintf(note, sizeof note, "CDI=%02X (guessed)", _cdi);
      driveClean(next, nullptr, note);
      return;
    }
    for (int r = 1; r <= 4; ++r)
      if (!_lutLoaded[r]) {
        ++unknownWaveforms;
        warn("DRF with REG = 1 and a LUT register not written since the reset");
        break;
      }
    // act[old * 2 + new]
    std::array<Act, 4> act{};
    for (int o = 0; o < 2; ++o)
      for (int n = 0; n < 2; ++n) act[size_t(o * 2 + n)] = registerAct(registerOf(o, n));
    std::snprintf(note, sizeof note, "PSR=%02X CDI=%02X%s old,new 00:%s 01:%s 10:%s 11:%s", _psr, _cdi,
                  traded ? " roles traded" : "", actName(act[0]), actName(act[1]), actName(act[2]), actName(act[3]));
    const auto toNew = [&](int o, int n) { return act[size_t(o * 2 + n)] == (n ? Act::White : Act::Black); };
    const auto rests = [&](int o, int n) { return act[size_t(o * 2 + n)] == Act::None; };
    bool onlyNewOrRest = true;
    for (int o = 0; o < 2; ++o)
      for (int n = 0; n < 2; ++n) onlyNewOrRest = onlyNewOrRest && (toNew(o, n) || rests(o, n));
    if (toNew(0, 0) && toNew(0, 1) && toNew(1, 0) && toNew(1, 1)) {
      driveClean(next, nullptr, note);
    } else if (rests(0, 0) && rests(1, 1) && toNew(0, 1) && toNew(1, 0)) {
      driveDifferential(old, next, nullptr, note);
    } else if (onlyNewOrRest) {
      drivePartial(act, old, next, note);
    } else {
      applyActs(act, old, next, note);
    }
  }

  static const char* actName(Act a) {
    switch (a) {
      case Act::None:
        return "rest";
      case Act::Black:
        return "black";
      case Act::White:
        return "white";
      case Act::ToneDark:
        return "tone-";
      case Act::ToneLight:
        return "tone+";
      case Act::ToneMixed:
        return "tone";
    }
    return "?";
  }

  // Every register either rests or drives to the new value, and more than the changed pixels are driven (the A4's
  // stock DU table drives staying-black pixels again). Judged as a differential refresh: the pixels left to rest are
  // right only if the old plane told the truth about them.
  void drivePartial(const std::array<Act, 4>& act, const Bytes& old, const Bytes& next, const char* note) {
    RefreshEvent e;
    e.kind = RefreshEvent::Kind::Differential;
    e.note = note;
    for (size_t i = 0; i < planeBytes(); ++i) {
      uint8_t driven = 0;
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        if (act[size_t(((old[i] & m) ? 2 : 0) | ((next[i] & m) ? 1 : 0))] != Act::None) driven |= m;
      }
      const uint8_t resting = uint8_t(~grayMask[i]);
      e.baselineMismatch += popcount8(uint8_t((old[i] ^ glass[i]) & resting));
      e.leftWrong += popcount8(uint8_t((glass[i] ^ next[i]) & resting & ~driven));
      e.grayLeft += popcount8(uint8_t(grayMask[i] & ~driven));
      glass[i] = uint8_t((glass[i] & ~driven) | (next[i] & driven));
      grayMask[i] &= uint8_t(~driven);
    }
    events.push_back(std::move(e));
  }

  // Tones, or a register that drives against its NEW bit: the planes are codes, not an old and a new frame.
  void applyActs(const std::array<Act, 4>& act, const Bytes& old, const Bytes& next, const char* note) {
    Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
    for (size_t i = 0; i < planeBytes(); ++i) {
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        const bool white = glass[i] & m, gray = grayMask[i] & m;
        switch (act[size_t(((old[i] & m) ? 2 : 0) | ((next[i] & m) ? 1 : 0))]) {
          case Act::None:
            break;
          case Act::Black:
            toBw[i] |= m;
            break;
          case Act::White:
            toBw[i] |= m;
            value[i] |= m;
            break;
          case Act::ToneDark:
            if (gray || white) toned[i] |= m;  // a pixel resting black is held
            break;
          case Act::ToneLight:
            if (gray || !white) toned[i] |= m;  // a pixel resting white is held
            break;
          case Act::ToneMixed:
            toned[i] |= m;
            break;
        }
      }
    }
    driveGray(toned, &toBw, &value, note);
  }

  Traits _t;
  Bytes _ram[2];  // [0] = what 0x10 wrote, [1] = what 0x13 wrote, both in the host's layout
  Bytes _lut[5];
  bool _lutLoaded[5] = {};
  uint8_t _psr = 0x0F, _cdi = 0xD7;
  bool _traded = false;
};

// Murphy M3: UC8253, 240 x 416 controller, rotated (Uc8253MurphyDriver.cpp writeRotated).
class Uc8253MurphyModel : public MurphyA4KwModel {
 public:
  Uc8253MurphyModel()
      : MurphyA4KwModel(416, 240, {"UC8253 (Murphy M3)", Wire::MurphyRotated, true, false, 0x0F, 0xD7}) {}
};

// EEGO Reader A4: UC8279C, 768 x 600 controller of which 552 rows are glass (Uc8279cA4Driver.cpp CONTROLLER_HEIGHT).
class Uc8279cA4Model : public MurphyA4KwModel {
 public:
  Uc8279cA4Model() : MurphyA4KwModel(768, 552, {"UC8279C (EEGO A4)", Wire::A4FlippedPadded, false, true, 0x0F, 0xD7}) {}
};

}  // namespace sim
