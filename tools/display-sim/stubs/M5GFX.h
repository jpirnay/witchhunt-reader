// Host stand-in for <M5GFX.h> as LgfxEpdDriver.cpp uses it (:9, :110-165, :213-235, :534-665): the device and the
// 8-bit gray sprite that sit in front of lgfx::Panel_EPD. The panel's behaviour is in
// lgfx/v1/platforms/esp32/Panel_EPD.hpp; nothing here decides what the glass shows.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "lgfx/v1/platforms/esp32/Panel_EPD.hpp"

// LgfxEpdDriver.cpp:733-741 reports the internal DMA heap around g_dev.init(). The shared esp_heap_caps.h stub has no
// free-size call; kept here so that file stays as it is.
#ifndef MALLOC_CAP_DMA
#define MALLOC_CAP_DMA 4
#define MALLOC_CAP_INTERNAL 8
inline size_t heap_caps_get_free_size(int) { return 4u * 1024u * 1024u; }
#endif

namespace lgfx {
inline namespace v1 {

class LGFX_Device {
 public:
  void setPanel(Panel_EPD* panel) { _panel = panel; }
  Panel_EPD* getPanel() const { return _panel; }
  bool init() { return _panel && _panel->init(); }
  void setRotation(int r) {
    if (r != 0) lgfxsim::note("setRotation != 0: the stand-in maps canvas to panel 1:1 (Panel_HasBuffer.cpp:140-150)");
  }
  void setEpdMode(epd_mode_t m) {
    if (_panel) _panel->setEpdMode(m);
  }
  void setAutoDisplay(bool on) {
    if (_panel) _panel->setAutoDisplay(on);
  }
  void waitDisplay() {
    if (_panel) _panel->waitDisplay();
  }
  void display() {
    if (_panel) _panel->display(0, 0, 0, 0);
  }
  static uint32_t color888(uint8_t r, uint8_t g, uint8_t b) { return (uint32_t(r) << 16) | (uint32_t(g) << 8) | b; }
  // The panel takes 8-bit gray (Panel_EPD.cpp:171-176). Only white is ever filled (LgfxEpdDriver.cpp:608), and white
  // is 255 under any luminance weighting.
  void fillScreen(uint32_t rgb) {
    if (!_panel) return;
    const uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    const auto& c = _panel->config();
    _panel->fillRect(0, 0, c.panel_width, c.panel_height, uint8_t((r * 77 + g * 151 + b * 28) >> 8));
    endWrite();
  }
  // What LGFX_Sprite::pushSprite does on its parent: write the pixels, then LGFXBase::endWrite displays when the
  // panel's auto-display is on ("commits to the panel", LgfxEpdDriver.cpp:538; "writes the panel buffer, queues no
  // refresh" with it off, :640).
  void pushGray8(int x, int y, int w, int h, const uint8_t* src) {
    if (!_panel) return;
    _panel->writeGray8(x, y, w, h, src);
    endWrite();
  }
  void sleep() {
    if (_panel) _panel->setSleep(true);
  }

 private:
  void endWrite() {
    if (_panel->autoDisplay()) _panel->display(0, 0, 0, 0);
  }
  Panel_EPD* _panel = nullptr;
};

class LGFX_Sprite {
 public:
  explicit LGFX_Sprite(LGFX_Device* parent) : _parent(parent) {}
  ~LGFX_Sprite() { free(_buffer); }
  void setPsram(bool) {}
  void setColorDepth(color_depth_t) {}
  void* createSprite(int w, int h) {
    free(_buffer);
    _w = w;
    _h = h;
    _buffer = static_cast<uint8_t*>(calloc(size_t(w) * h, 1));
    return _buffer;
  }
  void* getBuffer() const { return _buffer; }
  void pushSprite(int x, int y) {
    if (_parent && _buffer) _parent->pushGray8(x, y, _w, _h, _buffer);
  }

 private:
  LGFX_Device* _parent;
  uint8_t* _buffer = nullptr;
  int _w = 0, _h = 0;
};

}  // namespace v1
}  // namespace lgfx
