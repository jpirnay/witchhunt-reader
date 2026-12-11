// SSD2677 controller model (Solomon Systech SSD2677 Rev 1.0, docs/vendor/SSD2677.pdf; "P n/35" is the sheet's footer),
// as Ssd2677Driver drives it. Evidence notes and the assumptions' device checks: models/SsdS3.md.
//
// What is modelled, and from where:
//  - One RAM of 2 bits per pixel, written by 0x10 DTM (P 20/35), four pixels a byte, first pixel in the top bits. The
//    pixel's code picks one of four waveform tables ("KPixel[1:0] Source Driver Output", P 20/35). The driver puts
//    the plane it calls old in the code's high bit and the new one in the low bit (packPixels, Ssd2677Driver.cpp:94-
//    104). The model keeps the two bit planes apart, in the host's layout.
//  - Row order: a panel property, given to the constructor. The Sticky's panel takes its rows bottom to top
//    (sendPacked, Ssd2677Driver.cpp:316-319); the Picco's in order.
//  - 0x20 LUT: 535 bytes. Layout as src/lut/Ssd2677Luts.h:7-24 records it: 7 header bytes, six tables of 88 bytes;
//    tables 1..4 serve codes 00, 01, 10, 11; a table is eight groups of 11 bytes (repeat, two level bytes, eight
//    phase lengths), counts 6-bit active-low on byte bits 4,7,6,1,0,3, levels active-low with the white drive on bits
//    5/3/1 and the black drive on bits 2/0/6. The sheet prints none of this (P 13/35 names the register only).
//  - 0x00 PSR (P 15-16/35): B[7] LUT_EN = 0 loads the LUT from OTP at reset, so a PSR write with LUT_EN = 0 marks the
//    return to an OTP waveform (the driver pulses RST by GPIO before its init table, which the bus does not show:
//    Ssd2677Driver.cpp:147-157).
//  - 0xE0 bit 1 TSFIX and 0xE6 TS_SET (P 14/35, P 26/35): a forced temperature. The driver uses it to pick an OTP
//    waveform (latchOtpWaveform, Ssd2677Driver.cpp:180-191) and ends with 0xA5, which the sheet does not list.
//  - 0x12 DRF (P 20/35): runs the waveform over the RAM.
//
// Assumptions:
//  A-SSDS3-3  OTP waveform by forced temperature, on the Sticky's panel: 0xEE drives every pixel to its low bit
//             (clean); 0x19 drives only codes 01 (to white) and 10 (to black) (differential); 0xFA is the absolute
//             four-level image waveform (00 black, 11 white, 01 and 10 two grays). The sheet cannot say: OTP.
//  A-SSDS3-4  A LUT table's result is read from its frames as in Ssd1677Model's A-SSD-3: a last run of one polarity
//             of kFullTail frames or more takes the pixel to black or white, a shorter one leaves a tone, and a short
//             push toward the end a pixel already rests at holds it.
//  A-SSDS3-5  A 0x20 upload is the waveform of the next 0x12 although PSR LUT_EN = 0 on the Sticky; a PSR write with
//             LUT_EN = 0 (after the GPIO reset) brings the OTP waveform back.
#pragma once
#include <array>
#include <cstdio>

#include "Model.h"

namespace sim {

class Ssd2677Model : public PanelModel {
 public:
  Ssd2677Model(int w, int h, bool rowsBottomUp) : _bottomUp(rowsBottomUp) {
    init(w, h);
    _hi.assign(planeBytes(), 0xFF);
    _lo.assign(planeBytes(), 0xFF);
  }
  const char* name() const override { return "SSD2677"; }
  const Bytes& highPlane() const { return _hi; }
  const Bytes& lowPlane() const { return _lo; }

  // The Sticky's controller probe (stickyHasSsd2677, Ssd1677Driver.cpp:255-262): 0x70 answers 0x07 first.
  uint8_t readRegister(uint8_t command, int index) const { return command == 0x70 && index == 0 ? 0x07 : 0x00; }

  void feed(const freeink::EpdBus::Write& w) override {
    const auto& b = w.bytes;
    switch (w.command) {
      case 0x00:  // PSR
        if (b.size() >= 2 && !(b[1] & 0x80)) {
          _fromRegister = false;
          _otpCode = -1;
          _tsFix = false;
        }
        break;
      case 0x10:
        writeRam(b);
        break;
      case 0x20:
        if (b.size() == kLutLen) {
          _lut = b;
          _fromRegister = true;
        } else {
          warn("0x20 LUT of an unexpected length");
        }
        break;
      case 0xE0:
        if (!b.empty()) _tsFix = (b[0] & 0x02) != 0;
        break;
      case 0xE6:
        if (!b.empty()) _tsSet = b[0];
        break;
      case 0xA5:
        if (_fromRegister) warn("OTP latch (0xA5) after a LUT upload with no reset between: taken as OTP");
        _fromRegister = false;
        _otpCode = _tsFix ? _tsSet : -1;
        break;
      case 0x12:
        activate();
        break;
      default:
        break;  // power (0x04, 0x02), PLL, CDI, resolution, deep sleep: nothing the RAM or the glass depend on here
    }
  }

 protected:
  static constexpr size_t kLutLen = 535;
  static constexpr int kFullTail = 10;  // A-SSDS3-4
  enum class Act { None, Black, White, ToneDark, ToneLight, ToneMixed };

  void writeRam(const Bytes& b) {
    if (b.size() != planeBytes() * 2) {
      warn("0x10 data that is not one whole frame");
      return;
    }
    planeWrites += 2;  // two planes' worth of bytes
    for (int r = 0; r < height; ++r) {
      const int hostRow = _bottomUp ? height - 1 - r : r;
      for (int xb = 0; xb < widthBytes; ++xb) {
        const uint8_t* p = &b[(size_t(r) * widthBytes + xb) * 2];
        uint8_t hi = 0, lo = 0;
        for (int k = 0; k < 8; ++k) {
          const uint8_t byte = p[k / 4];
          const int shift = 6 - (k % 4) * 2;
          hi = uint8_t((hi << 1) | ((byte >> (shift + 1)) & 1));
          lo = uint8_t((lo << 1) | ((byte >> shift) & 1));
        }
        _hi[size_t(hostRow) * widthBytes + xb] = hi;
        _lo[size_t(hostRow) * widthBytes + xb] = lo;
      }
    }
  }

  static int count(uint8_t v) {
    static constexpr uint8_t bits[6] = {4, 7, 6, 1, 0, 3};
    int n = 0;
    for (int i = 0; i < 6; ++i) n |= ((~v >> bits[i]) & 1) << i;
    return n;
  }
  Act tableAct(int code) const {
    static constexpr uint8_t white[3] = {5, 3, 1}, black[3] = {2, 0, 6};
    int tail = 0, sign = 0;
    bool dark = false, light = false;
    for (int group = 0; group < 8; ++group) {
      const uint8_t* g = &_lut[7 + size_t(code + 1) * 88 + size_t(group) * 11];
      const int repeats = count(g[0]);
      for (int rep = 0; rep < repeats; ++rep)
        for (int phase = 0; phase < 8; ++phase) {
          if (phase % 4 == 3) continue;
          const uint8_t levels = g[1 + phase / 4];
          const int frames = count(g[3 + phase]);
          const bool b = !((levels >> black[phase % 4]) & 1), w = !((levels >> white[phase % 4]) & 1);
          if (frames == 0 || b == w) continue;
          const int s = b ? +1 : -1;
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
    std::array<Act, 4> act{};
    char note[96];
    if (_fromRegister) {
      for (int c = 0; c < 4; ++c) act[c] = tableAct(c);
      std::snprintf(note, sizeof note, "0x20 LUT tables %d%d%d%d", int(act[0]), int(act[1]), int(act[2]), int(act[3]));
    } else {
      std::snprintf(note, sizeof note, "OTP waveform, TS_SET %02X%s", unsigned(_otpCode & 0xFF),
                    _otpCode < 0 ? " (sensor)" : "");
      switch (_otpCode) {  // A-SSDS3-3
        case 0xEE:
          act = {Act::Black, Act::White, Act::Black, Act::White};
          break;
        case 0x19:
          act = {Act::None, Act::White, Act::Black, Act::None};
          break;
        case 0xFA:
          act = {Act::Black, Act::ToneMixed, Act::ToneMixed, Act::White};
          break;
        default:
          ++unknownWaveforms;
          warn("OTP waveform at a temperature the driver never forces: taken as a clean to the low plane");
          act = {Act::Black, Act::White, Act::Black, Act::White};
          break;
      }
    }
    // Code = high * 2 + low. A waveform that moves only codes 01 and 10, each to its low bit, is a differential
    // refresh against the high plane; one that moves all four to the low bit is a clean one; anything else paints
    // tones. A short same-way push on 00 or 11 holds a pixel that rests there, so it does not make the refresh
    // something else; where the glass is not what the high plane says, C2 reports it.
    const bool holds0 = act[0] == Act::None || act[0] == Act::ToneDark;
    const bool holds3 = act[3] == Act::None || act[3] == Act::ToneLight;
    if (holds0 && holds3 && act[1] == Act::White && act[2] == Act::Black) {
      driveDifferential(_hi, _lo, nullptr, note);
    } else if (act[0] == Act::Black && act[1] == Act::White && act[2] == Act::Black && act[3] == Act::White) {
      driveClean(_lo, nullptr, note);
    } else {
      applyCodes(act, note);
    }
  }

  void applyCodes(const std::array<Act, 4>& act, const char* note) {
    Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
    for (size_t i = 0; i < planeBytes(); ++i) {
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        const int code = ((_hi[i] & m) ? 2 : 0) | ((_lo[i] & m) ? 1 : 0);
        const bool white = glass[i] & m, gray = grayMask[i] & m;
        switch (act[code]) {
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

  bool _bottomUp;
  Bytes _hi, _lo;
  Bytes _lut;
  bool _fromRegister = false, _tsFix = false;
  int _otpCode = -1;
  uint8_t _tsSet = 0;
};

}  // namespace sim
