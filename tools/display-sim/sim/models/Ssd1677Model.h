// SSD1677 controller model (Solomon Systech SSD1677 Rev 1.0, docs/vendor/ssd1677.pdf; "P n/47" is the sheet's footer).
//
// What is modelled, and from where:
//  - Two RAM planes, B/W (0x24) and RED (0x26), written through the address window of 0x11/0x44/0x45/0x4E/0x4F
//    (P 25/47, P 33-34/47). The window is decoded the way Ssd1677Driver::setRamArea() sets it (Ssd1677Driver.cpp:568-
//    604): X in pixels low to high, Y counted down from H-1, so a full-plane write lands in the host's byte order.
//  - 0x21 Display Update Control 1 (P 27/47): per plane Normal / Bypass as 0 / Inverse.
//  - 0x22 Display Update Control 2 (P 28/47): bit 4 loads the LUT from OTP, bit 3 picks display mode 2, bit 2 runs
//    the display. Without bit 4 the refresh runs the LUT register as last written: 0x32, or the last OTP load.
//  - 0x32 LUT register (P 29/47, Figure 6-5 P 15/47): 5 rows of 10 voltage-select bytes (4 phases of 2 bits), then 10
//    groups of 4 frame counts and a repeat. The row a pixel takes is RED * 2 + B/W (Table 6-5, P 15/47).
//    Level 1 is VSH1, which darkens; level 2 is VSL, which whitens (as Ssd1677Driver.cpp:66-69 reads its own table).
//  - 0x37 byte F bit 6, RAM ping-pong for display mode 2 (P 32/47): after a mode-2 update the controller swaps the two
//    planes, so RED holds the frame just shown and B/W the one before.
//  - 0x41 Read RAM Option and 0x27 Read RAM (P 31/47): the plane 0x41 picked, through the window of 0x44/0x45 as a
//    write decodes it, after one dummy byte (Ssd1677Driver's readRedRow() and the diagnostics' plane read).
//
// Assumptions (README "Model assumptions" lists each with its device check):
//  A-SSD-1  The OTP waveform of display mode 1 drives every pixel to its B/W-plane value; that of mode 2 drives only
//           the pixels whose RED and B/W bits differ. The sheet does not print OTP contents. Evidence: the driver's
//           record of the X4 test (Ssd1677Driver.cpp:1498-1503) and #1067's photos. The camera stand (2026-12-11)
//           showed it for white over white (a mode-2 refresh with RED = B/W left a block 89 % on the glass) but not
//           for black over black: those pixels are driven, so white left in a black area fades. The model keeps the
//           stricter rule, which can only call more ghosts.
//  A-SSD-2  Ping-pong swaps B/W and RED after every activation whose 0x22 has bit 3 set, custom LUT or OTP. The
//           sheet says "for Display Mode 2" and no more. Read back on the owner's X4 (2026-12-11, the camera suite):
//           RED was the new frame and B/W the frame before after 16 of 16 OTP FASTs and after a 0xCC custom LUT.
//  A-SSD-3  A LUT row's result is read from its frames: a last run of one polarity of kFullTail frames or more takes
//           the pixel to black or white; a shorter one leaves a tone. A row that only ever pushes one way holds a
//           pixel that already rests at that end. The threshold is a guess that separates the tables in src/lut
//           (full swings are 17 to 24 frames, tones and holds 2 to 9: Ssd1677Driver.cpp:66-69, Ssd1677Luts.h:11-20).
//  A-SSD-4  0x21 "Bypass as 0" on RED makes every pixel's row 0 or 1 by its B/W bit alone, so under A-SSD-1 an OTP
//           mode-1 refresh is unaffected and a mode-2 refresh would drive the white pixels only (never sent).
#pragma once
#include <array>
#include <cstdio>
#include <utility>

#include "Model.h"

namespace sim {

class Ssd1677Model : public PanelModel {
 public:
  // OnNoSwap: the register reads on and the planes never swap, the unit #1115's photos point at (no such unit is
  // known first-hand; the driver's check after the first FAST is what the board exercises).
  enum class PingPong { OnInOtp, OffSettable, OffStuck, Unreadable, OnNoSwap };

  Ssd1677Model(int w, int h, PingPong pp) : _pp(pp), _pingPong(pp == PingPong::OnInOtp || pp == PingPong::OnNoSwap) {
    init(w, h);
    _ram[0].assign(planeBytes(), 0xFF);
    _ram[1].assign(planeBytes(), 0xFF);
  }
  const char* name() const override { return "SSD1677"; }
  bool pingPongActive() const { return _pingPong; }
  std::string lastActivation;
  const Bytes& bwRam() const { return _ram[0]; }
  const Bytes& redRam() const { return _ram[1]; }

  // What 0x2D (read display option, P 30/47) answers: 11 bytes, byte 6 is 0x37's F. 0x27: a dummy, then the plane.
  uint8_t readRegister(uint8_t command, int index) const {
    if (_pp == PingPong::Unreadable) return 0xFF;  // an SDA nobody drives
    if (command == 0x27) return index == 0 ? 0x00 : readRam(index - 1);
    if (command != 0x2D) return 0x00;
    if (index % 11 == 6) return _pingPong ? 0x40 : 0x00;
    return uint8_t(0x10 + index % 11);  // any stable bytes that are not all 0xFF
  }

  void feed(const freeink::EpdBus::Write& w) override {
    const auto& b = w.bytes;
    lastActivation = "";
    switch (w.command) {
      case 0x12:  // SWRESET (P 25/47): registers to POR, RAM kept
        _ctrl1 = 0x00;
        _ctrl2 = 0xFF;
        break;
      case 0x44:
        if (b.size() >= 4) _x0 = b[0] | (b[1] << 8), _x1 = b[2] | (b[3] << 8);
        break;
      case 0x45:
        if (b.size() >= 4) _y0 = b[0] | (b[1] << 8), _y1 = b[2] | (b[3] << 8);
        break;
      case 0x24:
      case 0x26:
        writeRam(w.command == 0x24 ? 0 : 1, b);
        break;
      case 0x21:
        if (!b.empty()) _ctrl1 = b[0];
        break;
      case 0x22:
        if (!b.empty()) _ctrl2 = b[0];
        break;
      case 0x32:
        _lut = b;
        _lutFromRegister = true;
        break;
      case 0x41:
        if (!b.empty()) _readPlane = b[0] & 0x01;
        break;
      case 0x37:
        // 10 bytes A..J; F is the sixth. Only a panel whose option register takes the write changes.
        if (b.size() >= 6 && _pp == PingPong::OffSettable) _pingPong = (b[5] & 0x40) != 0;
        break;
      case 0x20:
        activate();
        break;
      default:
        break;  // voltages, border, temperature, power: nothing the planes or the glass depend on here
    }
  }

 protected:
  static constexpr int kFullTail = 10;  // A-SSD-3
  enum class Act { None, Black, White, ToneDark, ToneLight, ToneMixed };

  void writeRam(int plane, const Bytes& b) {
    if (b.empty()) return;
    const int xLo = _x0 < _x1 ? _x0 : _x1, xHi = _x0 < _x1 ? _x1 : _x0;
    const int yHi = _y0 > _y1 ? _y0 : _y1, yLo = _y0 > _y1 ? _y1 : _y0;
    const int wBytes = (xHi - xLo + 1) / 8, rows = yHi - yLo + 1;
    const int hostTop = height - 1 - yHi;
    if (wBytes <= 0 || rows <= 0 || hostTop < 0 || xLo / 8 + wBytes > widthBytes) {
      warn("RAM write outside a decodable window");
      return;
    }
    if (size_t(wBytes) * rows == planeBytes()) ++planeWrites;
    size_t i = 0;
    for (int r = 0; r < rows && i < b.size(); ++r)
      for (int c = 0; c < wBytes && i < b.size(); ++c)
        _ram[plane][size_t(hostTop + r) * widthBytes + xLo / 8 + c] = b[i++];
    if (i < b.size()) warn("RAM write longer than its window");
  }

  // Byte k of the window, in the order writeRam() fills it.
  uint8_t readRam(int k) const {
    const int xLo = _x0 < _x1 ? _x0 : _x1, xHi = _x0 < _x1 ? _x1 : _x0;
    const int yHi = _y0 > _y1 ? _y0 : _y1, yLo = _y0 > _y1 ? _y1 : _y0;
    const int wBytes = (xHi - xLo + 1) / 8, rows = yHi - yLo + 1;
    const int hostTop = height - 1 - yHi;
    if (wBytes <= 0 || rows <= 0 || hostTop < 0 || xLo / 8 + wBytes > widthBytes || k >= wBytes * rows) return 0xFF;
    return _ram[_readPlane][size_t(hostTop + k / wBytes) * widthBytes + xLo / 8 + k % wBytes];
  }

  static Bytes option(const Bytes& ram, uint8_t opt) {
    if (opt & 0x4) return Bytes(ram.size(), 0x00);  // bypass as 0
    if (opt & 0x8) return inverted(ram);
    return ram;
  }

  // A-SSD-3. The row's last run of one polarity, in frames; level 1 (VSH1) and 3 (VSH2) darken, level 2 (VSL) whitens.
  Act rowAct(int row) const {
    if (_lut.size() < 100) return Act::None;
    int tail = 0, sign = 0;
    bool dark = false, light = false;
    for (int group = 0; group < 10; ++group) {
      const uint8_t levels = _lut[size_t(row) * 10 + group];
      const int repeats = _lut[50 + size_t(group) * 5 + 4] + 1;
      for (int phase = 0; phase < 4; ++phase) {
        const int level = (levels >> (6 - phase * 2)) & 3;
        const int frames = _lut[50 + size_t(group) * 5 + phase] * repeats;
        if (frames == 0 || level == 0) continue;
        const int s = level == 2 ? -1 : +1;
        (s > 0 ? dark : light) = true;
        if (s != sign) tail = 0;
        sign = s;
        tail += frames;
      }
    }
    if (sign == 0) return Act::None;
    if (tail >= kFullTail) return sign > 0 ? Act::Black : Act::White;
    if (dark && light) return Act::ToneMixed;
    return dark ? Act::ToneDark : Act::ToneLight;
  }

  void activate() {
    if (!(_ctrl2 & 0x04)) return;  // a power or load-only sequence
    if (_ctrl2 & 0x10) {
      _lutFromRegister = false;
      _otpMode2 = (_ctrl2 & 0x08) != 0;
    }
    const Bytes old = option(_ram[1], _ctrl1 >> 4);
    const Bytes next = option(_ram[0], _ctrl1 & 0x0F);
    char note[96];
    if (!_lutFromRegister) {
      std::snprintf(note, sizeof note, "0x21=%02X 0x22=%02X OTP mode %d", _ctrl1, _ctrl2, _otpMode2 ? 2 : 1);
      if (_otpMode2)
        driveDifferential(old, next, nullptr, note);  // A-SSD-1
      else
        driveClean(next, nullptr, note);
    } else {
      const std::array<Act, 4> act{rowAct(0), rowAct(1), rowAct(2), rowAct(3)};
      std::snprintf(note, sizeof note, "0x21=%02X 0x22=%02X LUT rows %d%d%d%d", _ctrl1, _ctrl2, int(act[0]),
                    int(act[1]), int(act[2]), int(act[3]));
      // Rows are RED * 2 + B/W. A table that moves only the pixels whose planes differ, each to its B/W value, is a
      // differential refresh; one that moves every row to its B/W value is a clean one; anything else paints tones.
      const bool toNew1 = act[1] == Act::White, toNew2 = act[2] == Act::Black;
      if (act[0] == Act::None && act[3] == Act::None && toNew1 && toNew2) {
        driveDifferential(old, next, nullptr, note);
      } else if (act[0] == Act::Black && toNew1 && toNew2 && act[3] == Act::White) {
        driveClean(next, nullptr, note);
      } else {
        applyRows(act, old, next, note);
      }
    }
    if (_pingPong && _pp != PingPong::OnNoSwap && (_ctrl2 & 0x08)) std::swap(_ram[0], _ram[1]);  // A-SSD-2
  }

  void applyRows(const std::array<Act, 4>& act, const Bytes& old, const Bytes& next, const char* note) {
    Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
    for (size_t i = 0; i < planeBytes(); ++i) {
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        const int row = ((old[i] & m) ? 2 : 0) | ((next[i] & m) ? 1 : 0);
        const bool white = glass[i] & m, gray = grayMask[i] & m;
        switch (act[row]) {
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

  PingPong _pp;
  bool _pingPong;
  Bytes _ram[2];
  int _readPlane = 0;
  int _x0 = 0, _x1 = 0, _y0 = 0, _y1 = 0;
  uint8_t _ctrl1 = 0x00, _ctrl2 = 0xFF;
  Bytes _lut;
  bool _lutFromRegister = false, _otpMode2 = false;
};

}  // namespace sim
