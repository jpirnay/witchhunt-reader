// UltraChip KW-mode controller model for the two Xteink X3 runs (evidence and every citation: models/X3.md).
//
//  - Uc8253X3Model: the original X3. Its "UC8253" driver runs a UC8179c; the sheet is docs/vendor/UC8179.pdf
//    ("P n" is the sheet's page footer).
//  - Uc8279X3Model: the newer X3 run (UC8279d). There is no UC8279 sheet: the UC8179 command set is the family
//    reference, and where the two differ (CDI is one byte, a LUT is groups of 7 bytes) the layout is an assumption
//    read from the driver's own tables (A-X3-5, A-X3-6).
//
// What is modelled, from the bus stream alone:
//  - Two RAM planes: DTM1 0x10 = OLD and DTM2 0x13 = NEW in KW mode (P 17). A data bit of 1 is white with DDX[0]=1
//    (CDI, P 27-28). The driver sends rows bottom-up (EpdBus::sendPlaneFlipped), so gate row g is host row H-1-g.
//  - PTIN 0x91 / PTL 0x90 / PTOUT 0x92 (P 36): inside partial mode a plane write and a refresh are limited to the
//    window (2-byte HRST, HRED, VRST, VRED as the drivers send them).
//  - LUT registers 0x21 LUTWW, 0x22 LUTKW, 0x23 LUTWK, 0x24 LUTKK (P 19-21), picked per pixel by {OLD, NEW}
//    (P 28, DDX=01: 11 WW, 01 K->W, 10 W->K, 00 KK). Level 01 (VDH) darkens and 10 (VDL) whitens (A-X3-2).
//  - DRF 0x12 (P 17): the refresh, classified from the four tables as they stand in the registers (A-X3-1).
//  - CDI 0x50 byte 1 bit 3, N2OCP (P 27): after the refresh the controller copies NEW to OLD.
//  - PSR 0x00 bit 5, REG (P 12): 1 = LUT from the registers. With REG=0 the waveform is OTP and unknown here.
#pragma once
#include <array>
#include <cstdio>

#include "Model.h"

namespace sim {

class UltraChipKwModel : public PanelModel {
 public:
  enum class Layout {
    Uc8179,  // LUT: 7 groups of 6 bytes (P 19-21). CDI: 2 bytes, N2OCP bit 3 and DDX bits 1:0 of the first (P 27).
    Uc8279   // LUT: groups of 7 bytes (A-X3-5). CDI: 1 byte, DDX in bits 5:4, no N2OCP (A-X3-6).
  };

  UltraChipKwModel(int w, int h, Layout layout, const char* name) : _layout(layout), _name(name) {
    init(w, h);
    _old.assign(planeBytes(), 0xFF);  // RAM after power-up is not defined by the sheet; both drivers fill it in init
    _new.assign(planeBytes(), 0xFF);
    hardwareReset();
  }
  const char* name() const override { return _name; }
  const Bytes& oldRam() const { return _old; }
  const Bytes& newRam() const { return _new; }

  // RST_N: registers to their defaults (P 12 REG=0, P 27 N2OCP=0 DDX=01, not in partial mode). RAM is left alone.
  void hardwareReset() {
    _lutFromRegister = false;
    _n2ocp = false;
    _ddx = 1;
    _partial = false;
    _hrst = 0, _hred = width - 1, _vrst = 0, _vred = height - 1;
    for (auto& l : _lut) l.clear();
  }

  void feed(const freeink::EpdBus::Write& w) override {
    const auto& b = w.bytes;
    switch (w.command) {
      case 0x00:  // PSR
        if (!b.empty()) {
          _lutFromRegister = (b[0] & 0x20) != 0;
          if (!(b[0] & 0x10)) warn("PSR selects KWR mode: not modelled");
        }
        break;
      case 0x10:
        writePlane(_old, b);
        break;
      case 0x13:
        writePlane(_new, b);
        break;
      case 0x20:
      case 0x21:
      case 0x22:
      case 0x23:
      case 0x24:
        _lut[w.command - 0x20] = b;
        break;
      case 0x50:  // CDI
        if (b.empty()) break;
        if (_layout == Layout::Uc8179) {
          if (b.size() != 2) warn("CDI with other than 2 bytes on the UC8179 layout");
          _n2ocp = (b[0] & 0x08) != 0;
          _ddx = b[0] & 0x03;
        } else {
          if (b.size() != 1) warn("CDI with other than 1 byte on the UC8279 layout");
          _n2ocp = false;
          _ddx = (b[0] >> 4) & 0x03;
        }
        break;
      case 0x90:  // PTL
        if (b.size() >= 8) {
          _hrst = (b[0] << 8) | b[1], _hred = (b[2] << 8) | b[3];
          _vrst = (b[4] << 8) | b[5], _vred = (b[6] << 8) | b[7];
        } else {
          warn("PTL shorter than 8 bytes");
        }
        break;
      case 0x91:
        _partial = true;
        break;
      case 0x92:
        _partial = false;
        break;
      case 0x12:
        refresh();
        break;
      default:
        break;  // power, booster, PLL, resolution, VCOM, DSP 0x11, deep sleep: nothing the planes or glass depend on
    }
  }

 protected:
  static constexpr int kFullTail = 10;  // A-X3-1
  enum class Act { None, Black, White, ToneDark, ToneLight, ToneMixed };

  bool windowIsWholePanel() const {
    return !_partial || (_hrst == 0 && _hred == width - 1 && _vrst == 0 && _vred == height - 1);
  }

  void writePlane(Bytes& plane, const Bytes& b) {
    if (b.empty()) return;
    const int x0 = _partial ? _hrst : 0, x1 = _partial ? _hred : width - 1;
    const int y0 = _partial ? _vrst : 0, y1 = _partial ? _vred : height - 1;
    const int wBytes = (x1 - x0 + 1) / 8, rows = y1 - y0 + 1;
    if (wBytes <= 0 || rows <= 0 || x0 % 8 || x0 / 8 + wBytes > widthBytes || y1 >= height) {
      warn("plane write outside a decodable window");
      return;
    }
    if (size_t(wBytes) * rows == planeBytes()) ++planeWrites;
    size_t i = 0;
    for (int r = 0; r < rows && i < b.size(); ++r) {
      const int hostRow = height - 1 - (y0 + r);
      for (int c = 0; c < wBytes && i < b.size(); ++c) plane[size_t(hostRow) * widthBytes + x0 / 8 + c] = b[i++];
    }
    if (i < b.size()) warn("plane write longer than its window");
    if (i < size_t(wBytes) * rows) warn("plane write shorter than its window");
  }

  // A-X3-1. The table's last run of one polarity, in frames.
  Act lutAct(const Bytes& lut) const {
    int tail = 0, sign = 0;
    bool dark = false, light = false;
    auto phase = [&](int level, int frames) {
      if (frames == 0 || level == 0) return;  // level 00 is GND: no push
      const int s = level == 2 ? -1 : +1;     // 10 VDL whitens; 01 VDH and 11 VDHR darken (A-X3-2)
      (s > 0 ? dark : light) = true;
      if (s != sign) tail = 0;
      sign = s;
      tail += frames;
    };
    if (_layout == Layout::Uc8179) {
      for (size_t g = 0; g + 6 <= lut.size(); g += 6)
        for (int p = 0; p < 4; ++p) phase((lut[g] >> (6 - p * 2)) & 3, lut[g + 1 + p] * lut[g + 5]);
    } else {
      for (size_t g = 0; g + 7 <= lut.size(); g += 7)
        for (int p = 0; p < 4; ++p) phase(lut[g + 1 + p] >> 6, lut[g + 1 + p] & 0x3F);
    }
    if (sign == 0) return Act::None;
    if (tail >= kFullTail) return sign > 0 ? Act::Black : Act::White;
    if (dark && light) return Act::ToneMixed;
    return dark ? Act::ToneDark : Act::ToneLight;
  }

  void refresh() {
    Bytes area;
    const Bytes* win = nullptr;
    if (!windowIsWholePanel()) {
      area.assign(planeBytes(), 0x00);
      for (int g = _vrst; g <= _vred && g < height; ++g)
        for (int xb = _hrst / 8; xb <= _hred / 8 && xb < widthBytes; ++xb)
          area[size_t(height - 1 - g) * widthBytes + xb] = 0xFF;
      win = &area;
    }
    // DDX[0]=1: a data 1 is white (P 28). DDX[0]=0 swaps the sense of both planes.
    const bool flip = !(_ddx & 1);
    const Bytes old = flip ? inverted(_old) : _old;
    const Bytes next = flip ? inverted(_new) : _new;
    char note[112];
    if (!_lutFromRegister) {
      ++unknownWaveforms;
      warn("refresh with PSR REG=0: OTP waveform, taken as a clean refresh");
      driveClean(next, win, "OTP waveform (unknown)");
    } else if (_ddx & 2) {
      ++unknownWaveforms;
      warn("refresh with DDX[1]=1 (KW without NEW/OLD): taken as a clean refresh");
      driveClean(next, win, "DDX[1]=1 (unknown)");
    } else {
      // Index by {OLD, NEW}: 0 = KK 0x24, 1 = K->W 0x22, 2 = W->K 0x23, 3 = WW 0x21.
      const std::array<Act, 4> act{lutAct(_lut[4]), lutAct(_lut[2]), lutAct(_lut[3]), lutAct(_lut[1])};
      std::snprintf(note, sizeof note, "CDI n2ocp=%d ddx=%d%s LUT KK/KW/WK/WW %d%d%d%d", _n2ocp, _ddx,
                    _partial ? " PTIN" : "", int(act[0]), int(act[1]), int(act[2]), int(act[3]));
      const bool toNew = act[1] == Act::White && act[2] == Act::Black;
      // An unchanged pixel that only gets a short push towards the end it rests at is held (the X3's _fast WW and BB
      // cells, 2 frames).
      const bool holdsKk = act[0] == Act::None || act[0] == Act::ToneDark;
      const bool holdsWw = act[3] == Act::None || act[3] == Act::ToneLight;
      if (toNew && holdsKk && holdsWw) {
        driveDifferential(old, next, win, note);
      } else if (toNew && act[0] == Act::Black && act[3] == Act::White) {
        driveClean(next, win, note);
      } else {
        applyRows(act, old, next, win, note);
      }
    }
    if (_n2ocp) _old = _new;  // P 27: "Copy frame data from NEW data to OLD data"
  }

  void applyRows(const std::array<Act, 4>& act, const Bytes& old, const Bytes& next, const Bytes* win,
                 const char* note) {
    Bytes toned(planeBytes(), 0), toBw(planeBytes(), 0), value(planeBytes(), 0);
    for (size_t i = 0; i < planeBytes(); ++i) {
      const uint8_t in = win ? (*win)[i] : 0xFF;
      for (int bit = 0; bit < 8; ++bit) {
        const uint8_t m = uint8_t(0x80 >> bit);
        if (!(in & m)) continue;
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
    driveGray(toned, &toBw, &value, note).windowed = win != nullptr;
  }

  Layout _layout;
  const char* _name;
  Bytes _old, _new;
  std::array<Bytes, 5> _lut;
  bool _lutFromRegister = false, _n2ocp = false, _partial = false;
  int _ddx = 1;
  int _hrst = 0, _hred = 0, _vrst = 0, _vred = 0;
};

class Uc8253X3Model : public UltraChipKwModel {
 public:
  Uc8253X3Model() : UltraChipKwModel(792, 528, Layout::Uc8179, "UC8179c (X3 \"UC8253\")") {}
};
class Uc8279X3Model : public UltraChipKwModel {
 public:
  Uc8279X3Model() : UltraChipKwModel(792, 528, Layout::Uc8279, "UC8279d (X3)") {}
};

}  // namespace sim
