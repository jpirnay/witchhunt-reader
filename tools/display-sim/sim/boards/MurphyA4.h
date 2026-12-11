// Murphy M3 (env murphy, flavour murphy) and EEGO Reader A4 (env eego_a4, flavour eego_a4).
//
// Murphy M3: BoardConfig.h:1469-1480 (MURPHY_M3): Board::MurphyM3, DisplayController::UC8253 (:1473), a 416 x 240
// frame (:1476-1477) over a 240 x 416 controller, display pins {4, 3, 5, 6, 7, 8, unassigned} (:1478), displaySpiHz 0
// (:1479: the driver's 4 MHz). Driver: Uc8253MurphyDriver with uc8253MurphyDefaultConfig()
// (Uc8253MurphyDriver.cpp:411-414); FREEINK_MURPHY_GRAY=1 gives it the gray and text banks.
//
// EEGO A4: BoardConfig.h:1848-1857 (EEGO_A4): Board::EegoA4, DisplayController::UC8279C (:1852), 768 x 552
// (:1853-1854), display pins {42, 45, 21, 14, 13, 41, 6} (:1858), 20 MHz. Driver: Uc8279cA4Driver. The board has
// never run here (docs/contributing/board-support.md, "Experimental boards").
//
// Both boards have PSRAM: HalCapabilities::keepsSecondaryBuffer() is true (HalCapabilities.h:357-363).
// panelNeedsHalfRefreshSettle() (HalCapabilities.h:122-124) keys on DisplayController::UC8253: true on the Murphy,
// false on the A4 (UC8279C).
#pragma once
#include "Sim.h"
#include "models/MurphyA4Model.h"
#define private public
#if SIM_FLAVOUR_MURPHY
#include "src/driver/Uc8253MurphyDriver.h"
#endif
#if SIM_FLAVOUR_EEGO_A4
#include "src/driver/Uc8279cA4Driver.h"
#endif
#undef private

namespace sim {

#if SIM_FLAVOUR_MURPHY
class MurphyBoard : public Board {
 public:
  MurphyBoard() {
    id = "murphy-uc8253";
    title = "Murphy M3, UC8253";
    env = "murphy";
    keepsSecondaryBuffer = true;
    needsHalfRefreshSettle = true;
  }
  void prepare() override {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = BoardConfig::Board::MurphyM3;
    BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::UC8253;
    BoardConfig::ACTIVE.displayWidth = 416;
    BoardConfig::ACTIVE.displayHeight = 240;
    BoardConfig::ACTIVE.displaySpiHz = 0;
    BoardConfig::ACTIVE.display.sclk = 4;
    BoardConfig::ACTIVE.display.mosi = 3;
    BoardConfig::ACTIVE.display.cs = 5;
    BoardConfig::ACTIVE.display.dc = 6;
    BoardConfig::ACTIVE.display.rst = 7;
    BoardConfig::ACTIVE.display.busy = 8;
    BoardConfig::ACTIVE.display.powerEnable = -1;
    simRegisterRead = nullptr;  // the driver reads nothing back
    auto& driver = static_cast<freeink::Uc8253MurphyDriver&>(freeink::uc8253MurphyDriver());
    const freeink::Uc8253MurphyConfig& config = driver._cfg;  // the static config uc8253MurphyActiveConfig() chose
    rebuildDriver(driver, config);
  }
  // The driver resets the controller through EpdBus::reset() before every B/W refresh (Uc8253MurphyDriver.cpp:226).
  // A reset is not a command; the model has to see it in order with the writes.
  void select(freeink::FreeInkDisplay& d) override {
    auto* bus = &d._bus;
    bus->onReset = [bus] { bus->writes.push_back(murphyResetMarker()); };
  }
  PanelModel& model() override { return _model; }
  Uc8253MurphyModel _model;
};
inline const RegisterBoard kMurphyUc8253([] { return std::make_unique<MurphyBoard>(); });
#endif

#if SIM_FLAVOUR_EEGO_A4
class EegoA4Board : public Board {
 public:
  EegoA4Board() {
    id = "eego-a4-uc8279c";
    title = "EEGO Reader A4, UC8279C (never run here)";
    env = "eego_a4";
    keepsSecondaryBuffer = true;
    needsHalfRefreshSettle = false;
    hasRun = false;
  }
  void prepare() override {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = BoardConfig::Board::EegoA4;
    BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::UC8279C;
    BoardConfig::ACTIVE.displayWidth = 768;
    BoardConfig::ACTIVE.displayHeight = 552;
    BoardConfig::ACTIVE.displaySpiHz = 20000000;
    BoardConfig::ACTIVE.display.sclk = 42;
    BoardConfig::ACTIVE.display.mosi = 45;
    BoardConfig::ACTIVE.display.cs = 21;
    BoardConfig::ACTIVE.display.dc = 14;
    BoardConfig::ACTIVE.display.rst = 13;
    BoardConfig::ACTIVE.display.busy = 41;
    BoardConfig::ACTIVE.display.powerEnable = 6;
    simRegisterRead = nullptr;  // the driver reads nothing back
    // The constructor reads the geometry from BoardConfig::ACTIVE (Uc8279cA4Driver.cpp, constructor). The old
    // instance's PSRAM planes are not freed by the driver; a rebuilt one allocates its own.
    auto& driver = static_cast<freeink::Uc8279cA4Driver&>(freeink::uc8279cA4Driver());
    rebuildDriver(driver);
  }
  PanelModel& model() override { return _model; }
  Uc8279cA4Model _model;
};
inline const RegisterBoard kEegoA4([] { return std::make_unique<EegoA4Board>(); });
#endif

}  // namespace sim
