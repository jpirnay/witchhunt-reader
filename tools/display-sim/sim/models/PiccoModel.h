// Onyx BOOX Picco panel models (env picco). Evidence, assumptions (A-PICCO-n) and gaps: models/Picco.md.
//
// A Picco carries one of four panels, told apart by the driver's own probe (Ssd1677Driver.cpp:282-342):
//   SE0400NQW47 on the controller the stock firmware calls SSD2677: PiccoSe0400Model. The Picco at hand.
//   YRD0426, DEPG0397, OPM040B3 on an SSD1677: PiccoSsd1677Model. None of them is at hand.
#pragma once
#include <array>
#include <cstdio>

#include "Model.h"
#include "models/Ssd1677Model.h"

namespace sim {

enum class PiccoPanel { Yrd0426 = 1, Depg0397 = 2, Opm040b3 = 3, Se0400nqw47 = 4 };  // Ssd1677Driver.h:249-255
inline const char* name(PiccoPanel p) {
  switch (p) {
    case PiccoPanel::Yrd0426:
      return "YRD0426";
    case PiccoPanel::Depg0397:
      return "DEPG0397";
    case PiccoPanel::Opm040b3:
      return "OPM040B3";
    case PiccoPanel::Se0400nqw47:
      return "SE0400NQW47";
  }
  return "?";
}

// What the panel answers the two bit-banged reads of piccoProbePanel(): the 10-byte user ID (0x2E; SSD1677 P 31/47)
// and the 3-byte chip revision of the SSD2677 (0x70, REV: 07 01 01 at POR, SSD2677 P 23/35; Ssd1677Driver.cpp:
// 328-332).
inline uint8_t piccoIdByte(PiccoPanel p, uint8_t command, int index) {
  static const uint8_t yrd[10] = {0xCA, 0xFE, 0x00, 0x16, 0x77, 0x02, 0x10, 0x01, 0x00, 0x91};  // :292
  // "any other ID starting CA FE 00 16 77" (:284, :296). The tail is made up: the real one is not on record.
  static const uint8_t depg[10] = {0xCA, 0xFE, 0x00, 0x16, 0x77, 0x03, 0x97, 0x00, 0x00, 0x00};
  static const uint8_t opm[10] = {'W', '0', '4', '0', 'B', '3', 0, 0, 0, 0};  // :294
  static const uint8_t rev[3] = {0x07, 0x01, 0x01};                           // :332
  if (index < 0) return 0;
  if (p == PiccoPanel::Se0400nqw47) return command == 0x70 && index < 3 ? rev[index] : 0x00;
  if (command != 0x2E || index >= 10) return 0x00;
  return p == PiccoPanel::Yrd0426 ? yrd[index] : p == PiccoPanel::Depg0397 ? depg[index] : opm[index];
}

// ---------------------------------------------------------------------------------------------------------------
// SSD1677 as ssd1677PiccoConfig() drives it. The planes, the window, 0x21 and 0x22 are Ssd1677Model's. What differs
// is how a waveform is read, because the Picco runs stock tables whose frame counts do not compare with the X4's
// (A-PICCO-2, A-PICCO-3), and its OTP waveforms are other panels' (A-PICCO-1).
class PiccoSsd1677Model : public Ssd1677Model {
 public:
  // Ping-pong: nothing reads the option register on a Picco (Ssd1677Driver.cpp:1506), so its bit is unknown. The
  // model takes it off and warns when a refresh would have depended on it (A-PICCO-4).
  explicit PiccoSsd1677Model(PiccoPanel p) : Ssd1677Model(800, 480, PingPong::OffStuck), panel(p) {
    _name = std::string("SSD1677 (Picco ") + sim::name(p) + ")";
  }
  const char* name() const override { return _name.c_str(); }
  const PiccoPanel panel;

  void feed(const freeink::EpdBus::Write& w) override {
    if (w.command == 0x20) {
      activatePicco();
      return;
    }
    if (w.command == 0x26 && w.bytes.size() == planeBytes()) _redWritten = true;
    Ssd1677Model::feed(w);
  }

 protected:
  struct Row {
    int dark = 0, light = 0;  // frames each way
    int tail = 0, sign = 0;   // the last run of one polarity
  };
  Row row(int r) const {
    Row out;
    if (_lut.size() < 100) return out;
    for (int group = 0; group < 10; ++group) {
      const uint8_t levels = _lut[size_t(r) * 10 + group];
      const int repeats = _lut[50 + size_t(group) * 5 + 4] + 1;
      for (int phase = 0; phase < 4; ++phase) {
        const int level = (levels >> (6 - phase * 2)) & 3;
        const int frames = _lut[50 + size_t(group) * 5 + phase] * repeats;
        if (frames == 0 || level == 0) continue;
        const int s = level == 2 ? -1 : +1;
        (s > 0 ? out.dark : out.light) += frames;
        if (s != out.sign) out.tail = 0;
        out.sign = s;
        out.tail += frames;
      }
    }
    return out;
  }
  // A-PICCO-3: frame counts rank only between tables of one frame rate. 0x22 is the rate of every table A-SSD-3 was
  // fitted on; the sheet prints "5 bytes for frame rate" and no more (P 17/47).
  bool frameRateKnown() const {
    if (_lut.size() < 105) return false;
    for (size_t i = 100; i < 105; ++i)
      if (_lut[i] != 0x22) return false;
    return true;
  }
  Act actOf(const Row& r, bool ranked) const {
    if (r.sign == 0) return Act::None;
    // Unranked, a driven row leaves the pixel somewhere the model cannot name: a tone, whatever it rested at.
    if (!ranked) return Act::ToneMixed;
    if (r.tail >= kFullTail) return r.sign > 0 ? Act::Black : Act::White;
    if (r.dark && r.light) return Act::ToneMixed;
    return r.dark ? Act::ToneDark : Act::ToneLight;
  }

  void differential(const Bytes& old, const Bytes& next, const std::string& note) {
    bool allDiffer = true;
    for (size_t i = 0; i < planeBytes() && allDiffer; ++i) allDiffer = uint8_t(old[i] ^ next[i]) == 0xFF;
    if (allDiffer) {
      // RED is the complement of B/W everywhere (the DEPG dark-background FAST, Ssd1677Driver.cpp:1044-1056):
      // the table drives every pixel to its B/W value, which is what a clean refresh is.
      driveClean(next, nullptr, note + " every pixel's planes differ");
      return;
    }
    if (!_redWritten) warn("differential refresh on a RED plane the host did not write since the last one: A-PICCO-4");
    driveDifferential(old, next, nullptr, note);
  }

  void activatePicco() {
    if (!(_ctrl2 & 0x04)) return;  // a power sequence (0x22 without Display, P 28/47)
    if (_ctrl2 & 0x10) {
      _lutFromRegister = false;
      _otpMode2 = (_ctrl2 & 0x08) != 0;
    }
    const bool redBypassed = ((_ctrl1 >> 4) & 0x4) != 0;
    const Bytes old = option(_ram[1], _ctrl1 >> 4);
    const Bytes next = option(_ram[0], _ctrl1 & 0x0F);
    char note[128];
    if (!_lutFromRegister) {
      // A-PICCO-1.
      ++unknownWaveforms;
      std::snprintf(note, sizeof note, "0x21=%02X 0x22=%02X OTP mode %d", _ctrl1, _ctrl2, _otpMode2 ? 2 : 1);
      if (_otpMode2 && !redBypassed)
        differential(old, next, note);
      else if (_otpMode2)
        warn("OTP mode 2 with RED bypassed: never sent, not modelled"), other(note);
      else
        driveClean(next, nullptr, note);
    } else {
      const std::array<Row, 4> r{row(0), row(1), row(2), row(3)};
      const bool ranked = frameRateKnown();
      const std::array<Act, 4> act{actOf(r[0], ranked), actOf(r[1], ranked), actOf(r[2], ranked), actOf(r[3], ranked)};
      std::snprintf(note, sizeof note, "0x21=%02X 0x22=%02X LUT d/l %d/%d %d/%d %d/%d %d/%d fr %02X", _ctrl1, _ctrl2,
                    r[0].dark, r[0].light, r[1].dark, r[1].light, r[2].dark, r[2].light, r[3].dark, r[3].light,
                    _lut.size() > 100 ? _lut[100] : 0);
      // A-PICCO-2: the shape of a differential table. Rows are RED * 2 + B/W (P 15/47): the two rows whose planes
      // differ push one way only, each toward its B/W value; the two whose planes agree idle, or give the top-up
      // of a frame or two toward the value the pixel rests at.
      const bool diffShape = r[1].dark == 0 && r[1].light > 0 && r[2].light == 0 && r[2].dark > 0 && r[0].light == 0 &&
                             r[0].dark < r[2].dark && r[0].dark <= 2 && r[3].dark == 0 && r[3].light < r[1].light &&
                             r[3].light <= 2;
      const bool cleanShape = act[0] == Act::Black && act[1] == Act::White &&
                              (redBypassed || (act[2] == Act::Black && act[3] == Act::White));
      if (cleanShape) {
        driveClean(next, nullptr, note);
      } else if (diffShape && !redBypassed) {
        differential(old, next, note);
      } else {
        if (!ranked) ++unknownWaveforms;
        applyRows(act, old, next, note);
      }
    }
    _redWritten = false;
    if (_pingPong && (_ctrl2 & 0x08)) _ram[1] = _ram[0];
  }

  std::string _name;
  bool _redWritten = false;
};

// ---------------------------------------------------------------------------------------------------------------
// SE0400NQW47 on the stock "SSD2677" path, as Ssd2677Driver drives the Picco (Solomon Systech SSD2677 Rev 1.0,
// build/sheets/SSD2677.txt; "P n/35" is the sheet's footer).
//
// The controller keeps no old plane. One burst of 0x10 carries a 2-bit code for every pixel (DTM, P 20/35), 0x20
// uploads a waveform with one table per code (not in the sheet: the stock firmware's format, Ssd2677Luts.h:3-27), and
// 0x12 runs it "according to SRAM data and LUT" (DRF, P 20/35). What a refresh does to a pixel is its code's table,
// read from the uploaded bytes, and nothing else.
class PiccoSe0400Model : public PanelModel {
 public:
  PiccoSe0400Model() { init(800, 480); }
  const char* name() const override { return "SSD2677 (Picco SE0400NQW47)"; }

  void feed(const freeink::EpdBus::Write& w) override {
    switch (w.command) {
      case 0x10:
        if (w.bytes.size() == planeBytes() * 2) {
          _codes = w.bytes;
          planeWrites += 2;  // two bits a pixel: the bytes of two planes
        } else {
          warn("0x10 burst that is not one whole frame of 2-bit codes");
        }
        break;
      case 0x20:
        if (w.bytes.size() == kLutLen)
          _lut = w.bytes;
        else
          warn("0x20 waveform that is not 535 bytes");
        break;
      case 0x12:
        activate();
        break;
      default:
        break;  // panel setting, window, power, booster, VCOM, power on/off, deep sleep: not what the glass shows
    }
  }

 protected:
  static constexpr size_t kLutLen = 535;  // Ssd2677Luts.h:3-27: 7-byte header, six 88-byte tables
  static constexpr int kFullTail = 10;    // A-PICCO-6
  static constexpr int kTopUp = 2;        // A-PICCO-7
  enum class Act { None, TopUpDark, TopUpLight, Black, White, ToneDark, ToneLight, ToneMixed };

  // 6-bit count: value bits 0..5 on byte bits 4,7,6,1,0,3, active-low (Ssd2677Driver.cpp:106-112).
  static int count(uint8_t v) {
    static constexpr uint8_t bits[6] = {4, 7, 6, 1, 0, 3};
    int n = 0;
    for (int i = 0; i < 6; ++i) n |= ((~v >> bits[i]) & 1) << i;
    return n;
  }
  struct Table {
    int dark = 0, light = 0, tail = 0, sign = 0;
  };
  // Table 1 + code of the uploaded waveform. Eight groups of 11 bytes: repeat count, two level bytes (phases 0..3,
  // 4..7; active-low, white drive on bits 5/3/1 and black on bits 2/0/6 for a half's phases 0/1/2), eight phase
  // lengths (Ssd2677Luts.h:3-27, as ssd2677LutDose() reads it: Ssd2677Driver.cpp:117-135).
  Table table(int code) const {
    static constexpr uint8_t white[3] = {5, 3, 1}, black[3] = {2, 0, 6};
    Table t;
    if (_lut.size() != kLutLen) return t;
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
          (s > 0 ? t.dark : t.light) += frames;
          if (s != t.sign) t.tail = 0;
          t.sign = s;
          t.tail += frames;
        }
    }
    return t;
  }
  static Act actOf(const Table& t) {
    if (t.sign == 0) return Act::None;
    if (t.tail >= kFullTail) return t.sign > 0 ? Act::Black : Act::White;
    if (t.dark && t.light) return Act::ToneMixed;
    if (t.dark + t.light <= kTopUp) return t.dark ? Act::TopUpDark : Act::TopUpLight;
    return t.dark ? Act::ToneDark : Act::ToneLight;
  }

  void activate() {
    if (_codes.empty() || _lut.empty()) {
      warn("0x12 with no frame or no waveform uploaded");
      other("0x12 without data");
      return;
    }
    const std::array<Table, 4> t{table(0), table(1), table(2), table(3)};
    const std::array<Act, 4> act{actOf(t[0]), actOf(t[1]), actOf(t[2]), actOf(t[3])};
    char text[128];
    std::snprintf(text, sizeof text, "0x20 codes d/l 00:%d/%d 01:%d/%d 10:%d/%d 11:%d/%d", t[0].dark, t[0].light,
                  t[1].dark, t[1].light, t[2].dark, t[2].light, t[3].dark, t[3].light);
    std::string note = text;
    // The two planes of the burst: 8 pixels are two bytes, the high bit of each pair first (Ssd2677Driver.cpp:
    // 94-103). The Picco sends rows in frame-buffer order (:311-316).
    Bytes hi(planeBytes()), lo(planeBytes());
    for (size_t i = 0; i < planeBytes(); ++i) {
      uint8_t h = 0, l = 0;
      for (int px = 0; px < 8; ++px) {
        const int c = (_codes[i * 2 + px / 4] >> (6 - 2 * (px % 4))) & 3;
        h = uint8_t((h << 1) | (c >> 1));
        l = uint8_t((l << 1) | (c & 1));
      }
      hi[i] = h;
      lo[i] = l;
    }
    const bool held0 = act[0] == Act::None || act[0] == Act::TopUpDark;
    const bool held3 = act[3] == Act::None || act[3] == Act::TopUpLight;
    if (act[0] == Act::Black && act[1] == Act::White && act[2] == Act::Black && act[3] == Act::White) {
      // Every code ends on its low bit's value: a clean refresh to the low plane.
      driveClean(lo, nullptr, note);
    } else if (held0 && held3 && act[1] == Act::White && act[2] == Act::Black) {
      // Codes 00 and 11 say "rests black / white" and are not driven; 01 and 10 are driven to white / black. The
      // high plane is the host's claim of where each pixel rests, so the baseline is judged on the pixels the
      // claim leaves undriven. A 01 or 10 on a pixel already at its target is a drive the glass does not need
      // (Ssd2677Driver.cpp:281-291 sends them on purpose): counted in the note, not as a wrong baseline.
      Bytes old(planeBytes());
      int redriven = 0;
      for (size_t i = 0; i < planeBytes(); ++i) {
        const uint8_t transition = uint8_t(hi[i] ^ lo[i]);
        const uint8_t atTarget = uint8_t(~(glass[i] ^ lo[i]) & ~grayMask[i]);
        redriven += popcount8(uint8_t(transition & atTarget));
        old[i] = uint8_t(hi[i] ^ (transition & atTarget));
      }
      std::snprintf(text, sizeof text, " redriven at rest %d", redriven);
      driveDifferential(old, lo, nullptr, note + text);
    } else {
      // Anything else paints by code: the text, rest-text, overlay and image waveforms.
      Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
      for (size_t i = 0; i < planeBytes(); ++i)
        for (int bit = 0; bit < 8; ++bit) {
          const uint8_t m = uint8_t(0x80 >> bit);
          const int c = ((hi[i] & m) ? 2 : 0) | ((lo[i] & m) ? 1 : 0);
          const bool white = glass[i] & m, gray = grayMask[i] & m;
          switch (act[c]) {
            case Act::None:
            case Act::TopUpDark:
            case Act::TopUpLight:
              break;
            case Act::Black:
              toBw[i] |= m;
              break;
            case Act::White:
              toBw[i] |= m;
              value[i] |= m;
              break;
            case Act::ToneDark:
              if (gray || white) toned[i] |= m;
              break;
            case Act::ToneLight:
              if (gray || !white) toned[i] |= m;
              break;
            case Act::ToneMixed:
              toned[i] |= m;
              break;
          }
        }
      driveGray(toned, &toBw, &value, note);
    }
  }

  Bytes _codes, _lut;
};

}  // namespace sim
