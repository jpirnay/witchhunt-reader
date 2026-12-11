// Host stand-in for LovyanGFX's lgfx::Panel_EPD (M5GFX, src/lgfx/v1/platforms/esp32/Panel_EPD.cpp/.hpp), for the
// display simulator's LilyGo T5S3 board. The panel has no controller: Panel_EPD keeps the pixel state and decides in
// software which pixels a refresh drives. This file restates that decision and nothing else of LovyanGFX.
//
// Provenance: restates, in its own code, the update logic of lgfx::Panel_EPD from LovyanGFX
// (https://github.com/lovyan03/LovyanGFX, by lovyan03, FreeBSD licence), as shipped in M5GFX (M5Stack, MIT).
//
// "Panel_EPD.cpp:N" below is .pio/libdeps/lilygo_t5s3/M5GFX/src/lgfx/v1/platforms/esp32/Panel_EPD.cpp.
//
// What is ported, line for line in meaning:
//  - _buf, 4 bpp, two pixels a byte, even x in the high nibble, 0xFF at init (:202, :364-370, :504-514)
//  - the write-time quantiser, which reads _epd_mode when the pixels are WRITTEN (:349-357, :491-502)
//  - the modified range and display(), which reads _epd_mode again when the refresh is QUEUED (:544-589)
//  - the per-pair request record _step_framebuf[1] and the three request rules of task_update (:930-1018)
//  - the chain eraser -> bank -> idle that blit_dmabuf runs for a requested pair (:806-883)
//  - the 2-bit drive codes of a waveform row (:76-81) and the bank offsets (:261-283)
// What is a model and not a port: the glass. A pixel is a position in frames above the black rail, moved one step a
// frame by drive codes 1 (toward black) and 2 (toward white) and clamped at the rails. That is the model the driver
// itself uses to read its banks (LgfxEpdDriver.cpp:355-370 simulateGrayColumn), and the rail-to-rail length is found
// the way the driver finds it (LgfxEpdDriver.cpp:372-398). Assumption A-T5-1 in sim/models/T5S3.md.
// What is left out: the panel task and its queue (a refresh completes inside display(); waitDisplay() returns at
// once), the DMA scan-out, timing, the built-in LovyanGFX banks (:82-147; the T5S3 config supplies all four).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "Bus_EPD.h"

namespace lgfx {
inline namespace v1 {

namespace epd_mode {
enum epd_mode_t { epd_quality = 1, epd_text = 2, epd_fast = 3, epd_fastest = 4 };  // lgfx/v1/misc/enum.hpp
}
using epd_mode_t = epd_mode::epd_mode_t;

enum color_depth_t { grayscale_8bit = 8 };

class Panel_EPD;

}  // namespace v1
}  // namespace lgfx

// What the stand-in tells the simulator. Kept free of sim/ headers: the driver's translation unit includes this file.
namespace lgfxsim {

// One refresh as Panel_EPD's task ran it. Every vector is one byte a pixel, row-major, panel layout.
struct Refresh {
  int mode = 0;                    // lgfx::epd_mode_t at display() time: the bank the refresh ran
  int x = 0, y = 0, w = 0, h = 0;  // the queued rectangle (x and w in whole pairs, :565-574)
  int width = 0, height = 0;
  int rail = 0;              // position of white; black is 0
  bool eraser = false;       // the rule of this mode puts lut_eraser in front of the bank (:968-972, :1000-1004)
  bool bankDrives = false;   // the bank has a code 1 or 2 somewhere; false = a re-tag that moves nothing
  unsigned writesSince = 0;  // whole-panel writes into _buf since the last refresh
  const std::vector<uint8_t>* requested = nullptr;     // 1 = the pair of this pixel was requested (driven)
  const std::vector<uint8_t>* recordBefore = nullptr;  // level 0..15 the request record held for the pixel
  const std::vector<uint8_t>* target = nullptr;        // level 0..15 in _buf: what the refresh was asked to show
  const std::vector<uint8_t>* posBefore = nullptr;     // the glass before, frames above black
  const std::vector<uint8_t>* posAfter = nullptr;      // the glass after
};

inline std::function<void(const Refresh&)> onRefresh;  // the board's model installs this
inline std::vector<std::string> notes;                 // things the stand-in could not port, once each
inline lgfx::Panel_EPD* panel = nullptr;               // the one panel (LgfxEpdDriver.cpp:162-165)
inline unsigned powerOn = 0, powerOff = 0;             // Bus_EPD::powerControl transitions asked by the panel task
inline int railOverride = 0;                           // > 0: use this rail instead of the derived one

// lut_eraser (Panel_EPD.cpp:151-156): "shifts the current level toward the middle; never used alone". The column is
// the OLD level. LUT_MAKE as at :76.
constexpr uint32_t lutMake(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
                           uint32_t a7, uint32_t a8, uint32_t a9, uint32_t aa, uint32_t ab, uint32_t ac, uint32_t ad,
                           uint32_t ae, uint32_t af) {
  return (a0 << 0) | (a1 << 2) | (a2 << 4) | (a3 << 6) | (a4 << 8) | (a5 << 10) | (a6 << 12) | (a7 << 14) | (a8 << 16) |
         (a9 << 18) | (aa << 20) | (ab << 22) | (ac << 24) | (ad << 26) | (ae << 28) | (af << 30);
}
inline constexpr uint32_t kEraserLut[4] = {
    lutMake(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 1, 1),
    lutMake(2, 2, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1),
    ~0u,
    0u,
};

inline void note(const std::string& what) {
  for (const auto& n : notes)
    if (n == what) return;
  notes.push_back(what);
}

}  // namespace lgfxsim

namespace lgfx {
inline namespace v1 {

class Panel_EPD {
 public:
  struct config_t {  // lgfx/v1/panel/Panel_Device.hpp: the fields FreeInkLgfxEpd::setup writes
    uint16_t memory_width = 0, memory_height = 0, panel_width = 0, panel_height = 0;
    uint8_t offset_rotation = 0;
    int16_t offset_x = 0, offset_y = 0;
    bool bus_shared = false;
  };
  struct config_detail_t {  // Panel_EPD.hpp
    const uint32_t* lut_quality = nullptr;
    const uint32_t* lut_text = nullptr;
    const uint32_t* lut_fast = nullptr;
    const uint32_t* lut_fastest = nullptr;
    size_t lut_quality_step = 0, lut_text_step = 0, lut_fast_step = 0, lut_fastest_step = 0;
    uint8_t line_padding = 8;
    uint8_t task_priority = 2;
    uint8_t task_pinned_core = 255;
  };

  Panel_EPD() { lgfxsim::panel = this; }  // :161-165: _epd_mode = epd_quality, _auto_display = true
  ~Panel_EPD() {
    if (lgfxsim::panel == this) lgfxsim::panel = nullptr;
  }

  const config_t& config() const { return _cfg; }
  void config(const config_t& c) { _cfg = c; }
  const config_detail_t& config_detail() const { return _detail; }
  void config_detail(const config_detail_t& c) { _detail = c; }
  void setBus(Bus_EPD* bus) { _bus = bus; }

  // Panel_EPD::init (:178-297). A second init() is a cold panel again: the real one allocates and fills afresh.
  bool init() {
    if (_bus && !_bus->init()) return false;
    _w = _cfg.panel_width;
    _h = _cfg.panel_height;
    _pairsPerRow = (_w + 1) >> 1;
    _buf.assign(size_t(_pairsPerRow) * _h, 0xFF);  // :202
    _d0.assign(_buf.size(), 0x8888);               // :256 "initial value: gray"; bit 15 set = idle (:822)
    _d1.assign(_buf.size(), 0x8888);
    resetRange();                      // :203-206
    _epdMode = epd_mode::epd_quality;  // :163
    _autoDisplay = true;               // :164
    buildBanks();
    _pos.assign(size_t(_w) * _h, uint8_t(_rail));  // the glass: white, as PanelModel::init says of a fresh panel
    _writesSince = 0;
    return true;
  }

  void setEpdMode(epd_mode_t m) { _epdMode = m; }
  epd_mode_t getEpdMode() const { return _epdMode; }
  void setAutoDisplay(bool on) { _autoDisplay = on; }
  bool autoDisplay() const { return _autoDisplay; }
  void waitDisplay() {}        // :307-310: the refresh has completed inside display()
  void setSleep(bool sleep) {  // :328-331
    if (_bus) _bus->powerControl(!sleep);
  }

  // writeFillRectPreclipped (:338-373), rotation 0 (Panel_HasBuffer.cpp:140-150 leaves x, y alone).
  void fillRect(int x, int y, int w, int h, uint8_t raw) {
    if (w <= 0 || h <= 0 || _buf.empty()) return;
    const int xs = std::max(0, x), ys = std::max(0, y), xe = std::min(_w, x + w) - 1, ye = std::min(_h, y + h) - 1;
    if (xs > xe || ys > ye) return;
    touch(xs, ys, xe, ye);
    for (int yy = ys; yy <= ye; ++yy)
      for (int xx = xs; xx <= xe; ++xx) put(xx, yy, quantise(raw, xx, yy));
    if (xs == 0 && ys == 0 && xe == _w - 1 && ye == _h - 1) ++_writesSince;
  }
  // writeImage of 8-bit gray rows (:476-531), as LGFX_Sprite::pushSprite(0, 0) of a grayscale_8bit sprite reaches it.
  void writeGray8(int x, int y, int w, int h, const uint8_t* src) {
    if (w <= 0 || h <= 0 || !src || _buf.empty()) return;
    for (int yy = 0; yy < h; ++yy) {
      const int py = y + yy;
      if (py < 0 || py >= _h) continue;
      for (int xx = 0; xx < w; ++xx) {
        const int px = x + xx;
        if (px < 0 || px >= _w) continue;
        put(px, py, quantise(src[size_t(yy) * w + xx], px, py));
      }
    }
    const int xs = std::max(0, x), ys = std::max(0, y), xe = std::min(_w, x + w) - 1, ye = std::min(_h, y + h) - 1;
    if (xs > xe || ys > ye) return;
    touch(xs, ys, xe, ye);
    if (xs == 0 && ys == 0 && xe == _w - 1 && ye == _h - 1) ++_writesSince;
  }

  // Panel_EPD::display (:553-589), then what task_update does with the queued rectangle (:904-1061).
  void display(int x = 0, int y = 0, int w = 0, int h = 0) {
    if (w > 0 && h > 0) {
      _left = std::min(_left, x);
      _right = std::max(_right, x + w - 1);
      _top = std::min(_top, y);
      _bottom = std::max(_bottom, y + h - 1);
    }
    if (_left > _right || _top > _bottom) return;  // :563
    const int xs = (_left + _cfg.offset_x) & ~1, xe = (_right + _cfg.offset_x) & ~1;
    const int ys = _top + _cfg.offset_y, ye = _bottom + _cfg.offset_y;
    resetRange();  // :582-588
    runUpdate(xs, ys, xe - xs + 2, ye - ys + 1, _epdMode);
  }

  // For the simulator.
  int simRail() const { return _rail; }
  const std::vector<uint8_t>& simPos() const { return _pos; }
  uint8_t simLevel(int x, int y) const {
    const uint8_t b = _buf[size_t(y) * _pairsPerRow + (x >> 1)];
    return (x & 1) ? uint8_t(b & 0x0F) : uint8_t(b >> 4);
  }
  // Where a pixel resting at `start` ends when the bank of `mode` runs the column of `level` (mode 0 = lut_eraser).
  int simResponse(int mode, int level, int start) const { return _resp[mode][level][start]; }

 private:
  static constexpr uint8_t kBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};  // :74
  static constexpr const uint32_t* kEraser = lgfxsim::kEraserLut;
  static constexpr size_t kEraserStep = 4;  // :159

  uint8_t quantise(uint8_t v, int x, int y) const {
    const int b = kBayer[((y & 3) << 2) | (x & 3)];
    const bool fast = _epdMode == epd_mode::epd_fast || _epdMode == epd_mode::epd_fastest;  // :349, :480-491
    if (fast) return (int(v) + (b << 4)) < 248 ? 0 : 0xF;                                   // :352, :495
    return uint8_t(std::min(15, std::max(0, (int(v) + b - 8) >> 4)));                       // :356, :501
  }
  void put(int x, int y, uint8_t level) {  // :367-370, :508-511
    uint8_t& b = _buf[size_t(y) * _pairsPerRow + (x >> 1)];
    const int shift = (x & 1) ? 0 : 4;
    b = uint8_t((b & (0xF0 >> shift)) | (level << shift));
  }
  void touch(int xs, int ys, int xe, int ye) {  // :544-551
    _left = std::min(_left, xs);
    _right = std::max(_right, xe);
    _top = std::min(_top, ys);
    _bottom = std::max(_bottom, ye);
  }
  void resetRange() {
    _left = _top = INT16_MAX;
    _right = _bottom = 0;
  }

  // One column of a bank on one pixel: LgfxEpdDriver.cpp:355-370, codes per Panel_EPD.cpp:80. The row that ends the
  // sequence is the one whose pair byte is 0 (:826); every bank here ends on an all-zero row, so a pixel runs its
  // whole column whatever its neighbour in the pair is.
  static int walk(const uint32_t* lut, size_t steps, int level, int start, int rail) {
    int pos = start;
    for (size_t i = 0; i < steps; ++i) {
      if (lut[i] == 0) break;
      const uint32_t code = (lut[i] >> (level * 2)) & 3;
      if (code == 1) --pos;
      if (code == 2) ++pos;
      pos = std::max(0, std::min(rail, pos));
    }
    return pos;
  }
  void buildBanks() {
    const uint32_t* src[5] = {kEraser, _detail.lut_quality, _detail.lut_text, _detail.lut_fast, _detail.lut_fastest};
    const size_t step[5] = {kEraserStep, _detail.lut_quality_step, _detail.lut_text_step, _detail.lut_fast_step,
                            _detail.lut_fastest_step};
    static const uint32_t kEnd[1] = {0u};
    size_t offset = 0;
    for (int m = 0; m < 5; ++m) {
      _lut[m] = src[m];
      _steps[m] = step[m];
      if (!_lut[m]) {  // :181-196 would take LovyanGFX's own bank
        lgfxsim::note(
            "a bank the board config left null: LovyanGFX's built-in bank is not ported, modelled as no drive");
        _lut[m] = kEnd;
        _steps[m] = 1;
      }
      _offset[m] = uint16_t(offset);  // :272: blocks before this bank
      offset += _steps[m];
      _drives[m] = false;
      bool ended = false;
      for (size_t i = 0; i < _steps[m] && !ended; ++i) {
        if (_lut[m][i] == 0) {
          ended = true;
          break;
        }
        for (int level = 0; level < 16; ++level) {
          const uint32_t code = (_lut[m][i] >> (level * 2)) & 3;
          if (code == 1 || code == 2) _drives[m] = true;
          if (code == 0)
            lgfxsim::note("a bank row with code 0 in one column only: modelled as a no-op for that column");
        }
      }
      if (!ended) lgfxsim::note("a bank without an end row: Panel_EPD would run on into the next bank; not modelled");
    }
    if (offset > 128) lgfxsim::note("more than 128 LUT blocks: refreshes would not complete (LgfxEpdConfig.h:101-136)");

    // The rail: the largest clamp at which every column of the clean bank lands on one position from every start
    // (LgfxEpdDriver.cpp:372-398, which reads lutText the same way).
    int rail = 0;
    for (int r = 1; r <= 63; ++r) {
      bool independent = true;
      for (int level = 0; level < 16 && independent; ++level) {
        const int first = walk(_lut[2], _steps[2], level, 0, r);
        for (int start = 1; start <= r; ++start)
          if (walk(_lut[2], _steps[2], level, start, r) != first) {
            independent = false;
            break;
          }
      }
      if (!independent) break;
      rail = r;
    }
    if (lgfxsim::railOverride > 0) rail = lgfxsim::railOverride;
    if (rail < 2) {
      lgfxsim::note("no source-independent rail in the clean bank: rail set to 21 frames by hand");
      rail = 21;
    }
    _rail = rail;
    for (int m = 0; m < 5; ++m)
      for (int level = 0; level < 16; ++level) {
        _resp[m][level].assign(size_t(rail) + 1, 0);
        for (int start = 0; start <= rail; ++start)
          _resp[m][level][start] = uint8_t(walk(_lut[m], _steps[m], level, start, rail));
      }
  }

  // task_update, one queued rectangle (:912-1019), run to completion as blit_dmabuf would over the following frames.
  void runUpdate(int x, int y, int w, int h, epd_mode_t mode) {
    if (_buf.empty()) return;
    const bool fast = mode == epd_mode::epd_fastest || mode == epd_mode::epd_fast;  // :912-913
    uint16_t lutOffset = uint16_t(_offset[mode] << 8);                              // :920
    if (fast) lutOffset = uint16_t(lutOffset + 0x8000);                             // :922
    const uint16_t white = uint16_t(lutOffset | 0x00FF);                            // :953

    _requested.assign(size_t(_w) * _h, 0);
    _recordBefore.resize(size_t(_w) * _h);
    for (int yy = 0; yy < _h; ++yy)
      for (int p = 0; p < _pairsPerRow; ++p) {
        const uint8_t v = uint8_t(_d1[size_t(yy) * _pairsPerRow + p]);
        const size_t i = size_t(yy) * _w + size_t(p) * 2;
        _recordBefore[i] = uint8_t(v >> 4);
        if (size_t(p) * 2 + 1 < size_t(_w)) _recordBefore[i + 1] = uint8_t(v & 0x0F);
      }
    _posBefore = _pos;

    bool usesEraser = false;
    const int pairs = w >> 1;  // :925
    for (int yy = y; yy < y + h && yy < _h; ++yy) {
      // :931, :954, :988 step two pairs at a time, so an odd count takes one pair more.
      for (int i = 0; i < ((pairs + 1) & ~1); ++i) {
        const int p = (x >> 1) + i;
        if (p >= _pairsPerRow) break;
        const size_t idx = size_t(yy) * _pairsPerRow + p;
        const uint16_t s0 = uint16_t(_buf[idx] + lutOffset);  // :936, :959, :993
        bool request = false, eraser = false;
        if (fast) {
          // :939-943 "update only where it differs from what was already requested"; "in fast drawing no erase is
          // done, the update is ordered directly": d[0] = s0 - 0x8000.
          if (_d1[idx] != s0) request = true;
        } else if (mode == epd_mode::epd_text) {
          // :961-972 "update when not white, or when it differs from what was requested".
          const uint16_t d1 = uint16_t(_d1[idx] & 0x7FFF);
          if (white != d1 || d1 != s0) request = eraser = true;
        } else {
          // :997-1004. d1 keeps its bit 15 here, and a completed pair has it set (:826), so every pair differs.
          if (_d1[idx] != s0) request = eraser = true;
        }
        if (!request) continue;
        // :970, :1002: the eraser is put in front unless the pair is already inside it. Every refresh here has
        // completed, so d[0] is idle (bit 15 set, >= lut_eraser_step << 8) and its low byte is the pair's last value.
        const uint8_t old = uint8_t(_d0[idx]);
        usesEraser = usesEraser || eraser;
        for (int k = 0; k < 2; ++k) {
          const int px = p * 2 + k;
          if (px >= _w) break;
          const size_t pi = size_t(yy) * _w + px;
          const int newLevel = k ? (_buf[idx] & 0x0F) : (_buf[idx] >> 4);
          const int oldLevel = k ? (old & 0x0F) : (old >> 4);
          int pos = _pos[pi];
          if (eraser) pos = _resp[0][oldLevel][pos];  // d[0] = (uint8_t)d0 indexes lut_eraser by the old value
          pos = _resp[mode][newLevel][pos];           // at the eraser's end s = d[1]: the bank, by the new value (:826)
          _pos[pi] = uint8_t(pos);
          _requested[pi] = 1;
        }
        // :826: at the bank's end d[1] |= 0x8000 and d[0] = d[1].
        _d1[idx] = uint16_t(s0 | 0x8000);
        _d0[idx] = _d1[idx];
      }
    }
    // :1035, :1058-1060: the task raises the rails for the frames and drops them when no pair remains.
    if (_bus) {
      ++lgfxsim::powerOn;
      _bus->powerControl(true);
      ++lgfxsim::powerOff;
      _bus->powerControl(false);
    }

    if (lgfxsim::onRefresh) {
      _target.resize(size_t(_w) * _h);
      for (int yy = 0; yy < _h; ++yy)
        for (int xx = 0; xx < _w; ++xx) _target[size_t(yy) * _w + xx] = simLevel(xx, yy);
      lgfxsim::Refresh r;
      r.mode = mode;
      r.x = x;
      r.y = y;
      r.w = w;
      r.h = h;
      r.width = _w;
      r.height = _h;
      r.rail = _rail;
      r.eraser = usesEraser;
      r.bankDrives = _drives[mode];
      r.writesSince = _writesSince;
      r.requested = &_requested;
      r.recordBefore = &_recordBefore;
      r.target = &_target;
      r.posBefore = &_posBefore;
      r.posAfter = &_pos;
      lgfxsim::onRefresh(r);
    }
    _writesSince = 0;
  }

  config_t _cfg;
  config_detail_t _detail;
  Bus_EPD* _bus = nullptr;
  int _w = 0, _h = 0, _pairsPerRow = 0;
  std::vector<uint8_t> _buf;       // 4 bpp, what the next refresh is asked to show
  std::vector<uint16_t> _d0, _d1;  // _step_framebuf: running step, last request
  std::vector<uint8_t> _pos;       // the glass
  std::vector<uint8_t> _requested, _recordBefore, _posBefore, _target;
  int _left = INT16_MAX, _top = INT16_MAX, _right = 0, _bottom = 0;
  epd_mode_t _epdMode = epd_mode::epd_quality;
  bool _autoDisplay = true;
  const uint32_t* _lut[5] = {};
  size_t _steps[5] = {};
  uint16_t _offset[5] = {};
  bool _drives[5] = {};
  int _rail = 0;
  std::vector<uint8_t> _resp[5][16];
  unsigned _writesSince = 0;
};

}  // namespace v1
}  // namespace lgfx
