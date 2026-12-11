// LilyGo T5S3 (env lilygo_t5s3, flavour lilygo): Board::LilyGoT5S3, DisplayController::LgfxEpd, 960x540
// (freeink-sdk/libs/hardware/BoardConfig/include/BoardConfig.h:1623-1630), LgfxEpdDriver over the LovyanGFX stand-in
// (stubs/M5GFX.h, stubs/lgfx/v1/platforms/esp32/Panel_EPD.hpp) with the board's config restated in
// stubs/lilygo_extra.cpp. ESP32-S3 with PSRAM: the app's lends take the arena, the secondary is never lent.
//
// Cases can share a process. LgfxEpdDriver.cpp keeps its state in file statics that no begin() resets
// (g_lastBaseEpdMode :463, g_darkBackground :224, g_pendingTurnOff :529; g_canvas, g_lsb, g_msb :213-215 are kept
// allocations). prepare() puts them back to their boot values through the driver's own entry points, then the
// facade's begin() runs g_dev.init(), which is a cold Panel_EPD in the stand-in (record, buffer and glass).
#pragma once
#include "Sim.h"
#include "models/LgfxEpdModel.h"
#include "src/driver/LgfxEpdDriver.h"

namespace sim {

class T5S3Board : public Board {
 public:
  T5S3Board() : _model(960, 540) {
    id = "t5s3-lgfx";
    title = "LilyGo T5S3, LovyanGFX Panel_EPD, ED047TC1";
    env = "lilygo_t5s3";
    keepsSecondaryBuffer = true;  // HalCapabilities.h:357-363, BOARD_HAS_PSRAM
  }
  ~T5S3Board() override { _model.detach(); }

  bool oneCasePerProcess = false;  // see the header comment

  void prepare() override {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = BoardConfig::Board::LilyGoT5S3;                       // BoardConfig.h:1624
    BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::LgfxEpd;  // :1628
    BoardConfig::ACTIVE.displayWidth = 960;                                           // :1629
    BoardConfig::ACTIVE.displayHeight = 540;                                          // :1630
    BoardConfig::ACTIVE.displaySpiHz = 0;                                             // :1633, external bus

    // Boot values for the driver's file statics, with nobody listening.
    lgfxsim::onRefresh = nullptr;
    auto& driver = freeink::lgfxEpdDriver();
    freeink::EpdBus bus;
    Bytes white(size_t(960 / 8) * 540, 0xFF);
    driver.setBackgroundHint(false);  // g_darkBackground = false (:950-956)
    // A FAST start leaves g_lastBaseEpdMode = epd_fast and g_pendingTurnOff = false (:767-778), as at boot.
    driver.displayStart(bus, white.data(), nullptr, freeink::RefreshMode::Fast, false);
    driver.displayFinish(bus, white.data());
    lgfxsim::notes.clear();
    lgfxsim::powerOn = lgfxsim::powerOff = 0;
    _model.attach();
  }
  PanelModel& model() override { return _model; }
  LgfxEpdModel _model;
};

#if SIM_FLAVOUR_LILYGO
inline const RegisterBoard kT5S3([] { return std::make_unique<T5S3Board>(); });
#endif

}  // namespace sim
