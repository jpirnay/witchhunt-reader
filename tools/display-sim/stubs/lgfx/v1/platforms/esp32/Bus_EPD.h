// Host stand-in for LovyanGFX's lgfx::Bus_EPD (M5GFX, src/lgfx/v1/platforms/esp32/Bus_EPD.h:36-91): the config the
// driver fills (LgfxEpdDriver.cpp:112-124) and the two override points it hooks (:69-108). No pins move.
#pragma once
#include <cstdint>

namespace lgfx {
inline namespace v1 {

class Bus_EPD {
 public:
  struct config_t {  // Bus_EPD.h:39-76
    uint32_t bus_speed = 0;
    int8_t pin_data[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int8_t pin_pwr = -1, pin_sph = -1, pin_spv = -1, pin_oe = -1, pin_le = -1, pin_cl = -1, pin_ckv = -1;
    uint8_t bus_width = 8;
  };
  virtual ~Bus_EPD() = default;
  virtual bool init() { return true; }
  virtual void wait() {}
  virtual bool powerControl(bool powerOn) {  // Bus_EPD.h:86
    _pwr_on = powerOn;
    return true;
  }
  void config(const config_t& cfg) { _config = cfg; }
  const config_t& config() { return _config; }

 protected:
  config_t _config;
  bool _pwr_on = false;  // Bus_EPD.h:93
};

}  // namespace v1
}  // namespace lgfx
