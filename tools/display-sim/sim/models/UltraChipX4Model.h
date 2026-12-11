// UltraChip controllers of the X4 family: the UC8179 (Uc8179Driver) and the 800x480 UC8279 (Uc8279X4Driver).
//
// Sheet: UltraChip UC8179c C0.6 (docs/vendor/UC8179.pdf; "p. n" is the number at the foot of the sheet's page). There
// is no UC8279 sheet here. The UC8279 is modelled with the UC8179's command set as the family reference, and where
// the drivers show the two differ (the CDI byte, the LUT register layout) from what Uc8279X4Driver.cpp sends and
// says of its own tables. sim/models/UltraChipX4.md lists every command, its source and each assumption.
//
// What is modelled:
//  - Two RAM planes, OLD (DTM1 0x10, p. 17) and NEW (DTM2 0x13, p. 17), of TRES (0x61) lines: 600, of which the glass
//    shows 480. A plane write fills the lines in the order sent. Which line a host row is follows PSR UD (p. 12): the
//    UC8179 driver scans up and sends the rows bottom first, then 120 lines of padding (Uc8179Driver.cpp:353-376);
//    the UC8279 driver scans down and sends 120 lines of padding first (Uc8279X4Driver.cpp:335-369). Both put host
//    row y on gate 479 - y.
//  - PSR (0x00, p. 12): REG picks the waveform source (0 OTP, 1 the LUT registers), KW/R the two-plane B/W mode,
//    UD the scan direction.
//  - LUT registers 0x21 W2W, 0x22 K2W, 0x23 W2K, 0x24 K2K (p. 20-23). A pixel takes the table of its (OLD, NEW) pair:
//    (1,1) 0x21, (0,1) 0x22, (1,0) 0x23, (0,0) 0x24, bit set = white (Uc8179Driver.cpp:69-77, and the sheet's names).
//  - CCSET (0xE0, p. 38) TSFIX and TSSET (0xE5, p. 39): the forced temperature that selects the OTP waveform range.
//  - PTL / PTIN / PTOUT (0x90 / 0x91 / 0x92, p. 36): in partial mode only the window is refreshed.
//  - CDI (0x50, p. 27) N2OCP on the UC8179: after a refresh the controller copies NEW to OLD.
//  - DRF (0x12, p. 17): the refresh.
//
// Assumptions (UltraChipX4.md gives each one's evidence and device check):
//  A-UCX4-1  OTP waveforms. At a forced 90 C (TSSET 0x5A) the OTP waveform is the short partial one: it drives only
//            the pixels whose OLD and NEW bits differ. At a forced 30 C (TSSET 0x1E) it is the flashing one: every
//            pixel is driven to its NEW value whatever OLD says.
//  A-UCX4-2  A LUT register's result is read from its frames, as A-SSD-3 does: a last run of one polarity of
//            kFullTail frames or more takes the pixel to black or white, a shorter one leaves a tone, and a short push
//            toward the end the pixel rests at holds it. Level 1 (VDH) darkens, level 2 (VDL) whitens.
//  A-UCX4-3  N2OCP copies the whole NEW plane to OLD after every DRF in KW mode: OTP or LUT registers, partial mode or
//            not.
//  A-UCX4-4  The UC8279's CDI is one byte with no N2OCP bit: the controller keeps no baseline of its own.
//  A-UCX4-5  The UC8279's LUT registers hold groups of 7 bytes: a count, four phases of (level << 6 | frames), two
//            more counts; each group runs once.
//  A-UCX4-6  A short push toward black (or white) on a pixel a gray waveform left on a tone returns it to black (or
//            white) when it is at least as long as the longest tone push of that gray waveform.
//  A-UCX4-7  The window's line numbers count RAM lines in the order a plane is sent.
#pragma once
#include <array>
#include <cstdio>

#include "Model.h"

namespace sim {

class UltraChipX4Model : public PanelModel {
 public:
  enum class Chip { Uc8179, Uc8279 };

  UltraChipX4Model(int w, int h, Chip chip) : _chip(chip) {
    init(w, h);
    setLines(h);
  }
  const char* name() const override { return _chip == Chip::Uc8179 ? "UC8179" : "UC8279 (800x480)"; }
  Bytes oldPlane() const { return view(0); }
  Bytes newPlane() const { return view(1); }
  bool n2ocp() const { return _chip == Chip::Uc8179 && (_cdi & 0x08); }  // p. 27; A-UCX4-4

  void feed(const freeink::EpdBus::Write& w) override {
    const auto& b = w.bytes;
    switch (w.command) {
      case 0x00:  // PSR, p. 12. The UC8179 has one data byte; the drivers send a second (Uc8179Driver.h:42-43).
        if (!b.empty()) _psr = b[0];
        break;
      case 0x61:  // TRES: HRES, VRES
        if (b.size() >= 4) setLines((b[2] << 8) | b[3]);
        break;
      case 0x10:
      case 0x13:
        writeRam(w.command == 0x10 ? 0 : 1, b);
        break;
      case 0x12:
        refresh();
        break;
      case 0x20:
      case 0x21:
      case 0x22:
      case 0x23:
      case 0x24:
      case 0x25:
        _lut[w.command - 0x20] = b;
        break;
      case 0x50:
        if (!b.empty()) _cdi = b[0];
        break;
      case 0x90:  // PTL, p. 36
        if (b.size() >= 8) {
          _hStart = ((b[0] << 8) | b[1]) & ~7;
          _hEnd = ((b[2] << 8) | b[3]) | 7;
          _vStart = (b[4] << 8) | b[5];
          _vEnd = (b[6] << 8) | b[7];
        }
        break;
      case 0x91:
        _partial = true;
        break;
      case 0x92:
        _partial = false;
        break;
      case 0xE0:
        if (!b.empty()) _ccset = b[0];
        break;
      case 0xE5:
        if (!b.empty()) _tsset = b[0];
        break;
      default:
        break;  // power, booster, PLL, voltages, gate scan, data stop: nothing the planes or the glass depend on here
    }
  }

 protected:
  static constexpr int kFullTail = 10;  // A-UCX4-2
  enum class Act { None, Black, White, ToneDark, ToneLight, ToneMixed };
  struct Row {
    Act act = Act::None;
    int tail = 0;
  };

  void setLines(int lines) {
    if (lines == _lines || lines < height) return;
    _lines = lines;
    _ram[0].assign(size_t(lines) * widthBytes, 0xFF);
    _ram[1].assign(size_t(lines) * widthBytes, 0xFF);
    _vStart = 0;
    _vEnd = lines - 1;
    _hStart = 0;
    _hEnd = width - 1;
  }
  // The RAM line host row y is sent as. PSR UD (p. 12): 1 scans G0 upward, 0 scans down from the last gate.
  int lineOf(int y) const { return (_psr & 0x08) ? height - 1 - y : _lines - height + y; }
  Bytes view(int plane) const {
    Bytes out(planeBytes(), 0xFF);
    for (int y = 0; y < height; ++y) {
      const int line = lineOf(y);
      if (line < 0 || line >= _lines) continue;
      std::memcpy(&out[size_t(y) * widthBytes], &_ram[plane][size_t(line) * widthBytes], widthBytes);
    }
    return out;
  }
  bool windowIsPanel() const {
    if (_hStart > 0 || _hEnd < width - 1) return false;
    const int a = lineOf(0), b = lineOf(height - 1);
    const int lo = a < b ? a : b, hi = a < b ? b : a;
    return _vStart <= lo && _vEnd >= hi;
  }
  Bytes windowMask() const {
    Bytes mask(planeBytes(), 0x00);
    for (int y = 0; y < height; ++y) {
      const int line = lineOf(y);  // A-UCX4-7
      if (line < _vStart || line > _vEnd) continue;
      for (int xb = 0; xb < widthBytes; ++xb)
        if (xb * 8 >= _hStart && xb * 8 + 7 <= _hEnd) mask[size_t(y) * widthBytes + xb] = 0xFF;
    }
    return mask;
  }

  void writeRam(int plane, const Bytes& b) {
    if (b.empty()) return;
    if (_partial && !windowIsPanel()) warn("plane data sent in partial mode with a window smaller than the panel");
    const size_t n = b.size() < _ram[plane].size() ? b.size() : _ram[plane].size();
    std::memcpy(_ram[plane].data(), b.data(), n);
    if (b.size() >= planeBytes()) ++planeWrites;
    if (b.size() > _ram[plane].size()) warn("plane data longer than TRES lines");
  }

  // A-UCX4-2. UC8179: 7 groups of 6 bytes, level select (4 x 2 bits), 4 frame counts, times to repeat (p. 20).
  // UC8279: A-UCX4-5.
  Row decode(int reg) const {
    const Bytes& t = _lut[reg - 0x20];
    int tail = 0, sign = 0;
    bool dark = false, light = false;
    auto phase = [&](int level, int frames) {
      if (frames == 0 || level == 0) return;
      const int s = level == 2 ? -1 : +1;
      (s > 0 ? dark : light) = true;
      if (s != sign) tail = 0;
      sign = s;
      tail += frames;
    };
    if (_chip == Chip::Uc8179) {
      for (size_t g = 0; g + 6 <= t.size() && g < 42; g += 6) {
        const int repeats = t[g + 5] > 16 ? 16 : t[g + 5];
        for (int r = 0; r < repeats; ++r)
          for (int p = 0; p < 4; ++p) phase((t[g] >> (6 - p * 2)) & 3, t[g + 1 + p]);
      }
    } else {
      for (size_t g = 0; g + 7 <= t.size(); g += 7)
        for (int p = 0; p < 4; ++p) phase(t[g + 1 + p] >> 6, t[g + 1 + p] & 0x3F);
    }
    Row row;
    row.tail = tail;
    if (sign == 0)
      row.act = Act::None;
    else if (tail >= kFullTail)
      row.act = sign > 0 ? Act::Black : Act::White;
    else if (dark && light)
      row.act = Act::ToneMixed;
    else
      row.act = dark ? Act::ToneDark : Act::ToneLight;
    return row;
  }

  // A refresh that drives the pixels whose planes differ. Where every pixel of the area differs (HALF's complement in
  // OLD, the UC8279's re-drive after gray) each one is driven to NEW: a clean refresh, whatever OLD said of the glass.
  void drivePair(const Bytes& old, const Bytes& next, const Bytes* area, const char* note) {
    bool all = true;
    for (size_t i = 0; i < old.size() && all; ++i) {
      const uint8_t m = area ? (*area)[i] : 0xFF;
      all = (uint8_t(old[i] ^ next[i]) & m) == m;
    }
    if (all)
      driveClean(next, area, std::string(note) + " OLD=~NEW");
    else
      driveDifferential(old, next, area, note);
  }

  void refresh() {
    if (!(_psr & 0x10)) warn("DRF with PSR KW/R = 0 (KWR mode): not modelled");
    if (!(_psr & 0x04)) warn("PSR SHL = 0 (source mirrored): not modelled");
    const Bytes old = view(0), next = view(1);
    Bytes mask;
    const Bytes* area = nullptr;
    if (_partial && !windowIsPanel()) {
      mask = windowMask();
      area = &mask;
    }
    char note[128];
    if (!(_psr & 0x20)) {
      // REG = 0: the OTP waveform of the temperature range. A-UCX4-1.
      const bool forced = (_ccset & 0x02) != 0;
      std::snprintf(note, sizeof note, "PSR=%02X OTP TSSET=%02X%s%s CDI=%02X", _psr, _tsset,
                    forced ? "" : " (not forced)", _partial ? " PTIN" : "", _cdi);
      if (forced && _tsset == 0x5A) {
        drivePair(old, next, area, note);
      } else {
        if (!(forced && _tsset == 0x1E)) {
          ++unknownWaveforms;
          warn(std::string("OTP waveform of an unknown temperature range, taken as a clean one: ") + note);
        }
        driveClean(next, area, note);
      }
    } else {
      const std::array<Row, 4> row{decode(0x24), decode(0x22), decode(0x23), decode(0x21)};  // index OLD * 2 + NEW
      std::snprintf(note, sizeof note, "PSR=%02X LUT kk/kw/wk/ww=%d:%d %d:%d %d:%d %d:%d%s CDI=%02X", _psr,
                    int(row[0].act), row[0].tail, int(row[1].act), row[1].tail, int(row[2].act), row[2].tail,
                    int(row[3].act), row[3].tail, _partial ? " PTIN" : "", _cdi);
      const bool cross = row[1].act == Act::White && row[2].act == Act::Black;
      const bool holdK = row[0].act == Act::None || row[0].act == Act::ToneDark;
      const bool holdW = row[3].act == Act::None || row[3].act == Act::ToneLight;
      if (cross && holdK && holdW) {
        restoreTones(row, old, next, area);
        drivePair(old, next, area, note);
      } else if (cross && row[0].act == Act::Black && row[3].act == Act::White) {
        driveClean(next, area, note);
      } else {
        applyRows(row, old, next, area, note);
      }
    }
    if (n2ocp() && (_psr & 0x10)) _ram[0] = _ram[1];  // A-UCX4-3
  }

  // A-UCX4-6: the K2K table's short push to black takes a pixel on a tone back to black, the W2W's to white.
  void restoreTones(const std::array<Row, 4>& row, const Bytes& old, const Bytes& next, const Bytes* area) {
    const bool toBlack = row[0].act == Act::ToneDark && row[0].tail >= _toneFrames;
    const bool toWhite = row[3].act == Act::ToneLight && row[3].tail >= _toneFrames;
    for (size_t i = 0; i < glass.size(); ++i) {
      const uint8_t m = uint8_t(grayMask[i] & (area ? (*area)[i] : 0xFF));
      if (!m) continue;
      const uint8_t k = toBlack ? uint8_t(m & ~old[i] & ~next[i]) : 0;
      const uint8_t w = toWhite ? uint8_t(m & old[i] & next[i]) : 0;
      glass[i] = uint8_t((glass[i] & ~k) | w);
      grayMask[i] &= uint8_t(~(k | w));
    }
  }

  void applyRows(const std::array<Row, 4>& row, const Bytes& old, const Bytes& next, const Bytes* area,
                 const char* note) {
    Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
    int tone = 0;
    for (const auto& r : row)
      if ((r.act == Act::ToneDark || r.act == Act::ToneLight || r.act == Act::ToneMixed) && r.tail > tone)
        tone = r.tail;
    _toneFrames = tone;
    for (size_t i = 0; i < planeBytes(); ++i) {
      const uint8_t in = area ? (*area)[i] : 0xFF;
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        if (!(in & m)) continue;
        const int code = ((old[i] & m) ? 2 : 0) | ((next[i] & m) ? 1 : 0);
        const bool white = glass[i] & m, gray = grayMask[i] & m;
        switch (row[code].act) {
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

  Chip _chip;
  int _lines = 0;
  Bytes _ram[2];
  std::array<Bytes, 6> _lut;
  uint8_t _psr = 0x0F;  // p. 12 default: REG 0, KW/R 0, UD 1, SHL 1
  uint8_t _cdi = 0x31;  // p. 27 default: N2OCP 0
  uint8_t _ccset = 0x00, _tsset = 0x00;
  bool _partial = false;
  int _hStart = 0, _hEnd = 0, _vStart = 0, _vEnd = 0;
  int _toneFrames = 0;
};

}  // namespace sim
