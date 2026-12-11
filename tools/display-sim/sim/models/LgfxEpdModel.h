// Panel model for the LovyanGFX raw-parallel EPD (LilyGo T5S3, ED047TC1/TC2, 960x540, 16 levels). Evidence and
// assumptions: sim/models/T5S3.md.
//
// There is no controller and no bus traffic: lgfx::Panel_EPD keeps the pixel state and diffs in software. The
// stand-in in stubs/lgfx/v1/platforms/esp32/Panel_EPD.hpp ports that diff and runs each refresh to its end; this
// model turns what it reports into the harness's glass and RefreshEvents.
//
// How 16 levels map onto the harness's 1 bpp glass:
//  - A pixel is a position 0..rail (frames above black). 0 = black, rail = white: glass bit clear / set, grayMask
//  clear.
//  - Any position between is a tone: grayMask set, and the glass bit says which rail is nearer (the harness does not
//    judge a pixel whose grayMask is set).
//  - Panel layout = host layout: the driver expands host bit 0x80 >> (x % 8) of byte x / 8 to canvas pixel x
//    (LgfxEpdDriver.cpp:242-255) and rotation is 0, so no translation.
//
// How a Panel_EPD refresh maps onto RefreshEvent kinds:
//  - Other        the bank has no drive code (the T5S3's "fastest" slot, one end row): the request record is re-tagged
//                 and no pixel moves (normalizeForCleanBank, LgfxEpdDriver.cpp:602-616).
//  - Clean        every pair of the rectangle was requested.
//  - Differential some pairs were skipped. The "old plane" is Panel_EPD's own request record, never a host buffer:
//                 baselineMismatch counts skipped pixels whose record is not what the glass shows, leftWrong skipped
//                 pixels whose glass is not the level the refresh was asked for, grayLeft skipped pixels that sit on a
//                 tone although black or white was asked for.
//  - Gray         added in front when the refresh left pixels on a tone.
#pragma once
#include <cstdio>
#include <string>

#include "Model.h"
#include "lgfx/v1/platforms/esp32/Panel_EPD.hpp"

namespace sim {

class LgfxEpdModel : public PanelModel {
 public:
  LgfxEpdModel(int w, int h) { init(w, h); }
  ~LgfxEpdModel() override { detach(); }
  const char* name() const override { return "LovyanGFX Panel_EPD (software diff), ED047TC1"; }

  void attach() {
    lgfxsim::onRefresh = [this](const lgfxsim::Refresh& r) { onRefresh(r); };
  }
  void detach() { lgfxsim::onRefresh = nullptr; }

  // Totals over the case, for a test that wants more than the events say.
  unsigned refreshes = 0, retags = 0, eraserRefreshes = 0;
  unsigned long drivenPixels = 0;
  int lastRail = 0;
  int lastToned = 0;      // pixels the last refresh left on a tone
  int lastNotLanded = 0;  // requested for black or white, ended elsewhere

 private:
  static const char* modeName(int mode) {
    return mode == lgfx::epd_mode::epd_quality   ? "quality"
           : mode == lgfx::epd_mode::epd_text    ? "text (clean bank, eraser)"
           : mode == lgfx::epd_mode::epd_fast    ? "fast (diff bank)"
           : mode == lgfx::epd_mode::epd_fastest ? "fastest"
                                                 : "?";
  }

  void onRefresh(const lgfxsim::Refresh& r) {
    for (const auto& n : lgfxsim::notes) warn("Panel_EPD stand-in: " + n);
    if (r.width != width || r.height != height) {
      warn("Panel_EPD stand-in geometry differs from the model's");
      return;
    }
    ++refreshes;
    planeWrites += r.writesSince;
    lastRail = r.rail;
    const int rail = r.rail;
    const bool whole = r.x == 0 && r.y == 0 && r.w >= width && r.h >= height;
    int inRect = 0, requested = 0, mismatch = 0, leftWrong = 0, grayLeft = 0, toned = 0, notLanded = 0;
    for (int y = r.y; y < r.y + r.h && y < height; ++y)
      for (int x = r.x; x < r.x + r.w && x < width; ++x) {
        const size_t i = size_t(y) * width + x;
        const int before = (*r.posBefore)[i], after = (*r.posAfter)[i];
        const int record = (*r.recordBefore)[i], target = (*r.target)[i];
        ++inRect;
        if ((*r.requested)[i]) {
          ++requested;
          if (after != 0 && after != rail) ++toned;
          if (r.bankDrives && ((target == 0 && after != 0) || (target == 15 && after != rail))) ++notLanded;
          continue;
        }
        const bool rests = before == 0 || before == rail;
        if (rests) {
          const int glassLevel = before == 0 ? 0 : 15;
          if (record != glassLevel) ++mismatch;
          if (target != glassLevel) ++leftWrong;
        } else if (target == 0 || target == 15) {
          ++grayLeft;
        }
      }
    drivenPixels += unsigned(requested);
    lastToned = toned;
    lastNotLanded = notLanded;
    if (r.eraser) ++eraserRefreshes;
    if (notLanded)
      warn("a pixel driven for black or white did not reach its rail: the bank is not self-normalising under A-T5-1");

    // The glass, whole: the stand-in holds it.
    for (int y = 0; y < height; ++y)
      for (int xb = 0; xb < widthBytes; ++xb) {
        uint8_t g = 0, t = 0;
        for (int bit = 0; bit < 8; ++bit) {
          const int pos = (*r.posAfter)[size_t(y) * width + xb * 8 + bit];
          if (pos * 2 >= rail) g |= uint8_t(0x80 >> bit);
          if (pos != 0 && pos != rail) t |= uint8_t(0x80 >> bit);
        }
        glass[size_t(y) * widthBytes + xb] = g;
        grayMask[size_t(y) * widthBytes + xb] = t;
      }

    char buf[200];
    std::snprintf(buf, sizeof buf, "%s%s: %d of %d px requested, %d toned, %d not landed, rail %d", modeName(r.mode),
                  r.eraser ? "" : ", no eraser", requested, inRect, toned, notLanded, rail);
    if (!r.bankDrives) {
      ++retags;
      other(std::string("re-tag, no drive; ") + buf);
      return;
    }
    if (toned) {
      RefreshEvent g;
      g.kind = RefreshEvent::Kind::Gray;
      g.windowed = !whole;
      g.note = buf;
      events.push_back(std::move(g));
    }
    RefreshEvent e;
    e.kind = requested == inRect ? RefreshEvent::Kind::Clean : RefreshEvent::Kind::Differential;
    e.windowed = !whole;
    e.baselineMismatch = mismatch;
    e.leftWrong = leftWrong;
    e.grayLeft = grayLeft;
    e.note = buf;
    events.push_back(std::move(e));
  }
};

}  // namespace sim
