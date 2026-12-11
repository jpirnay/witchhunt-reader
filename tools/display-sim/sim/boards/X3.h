// Xteink X3, both production runs (env default, flavour c3; one binary with the X4, chosen by setDisplayX3()):
//  - x3-uc8253: Board::XteinkX3, DisplayController::UC8253, Uc8253X3Driver (the chip is a UC8179c).
//  - x3-uc8279: Board::XteinkX3Uc8279, DisplayController::UC8279, Uc8279Driver (UC8279d).
// The profiles are freeink-sdk/libs/hardware/BoardConfig/include/BoardConfig.h:1262-1270 (XTEINK_X3) and :1318-1326
// (XTEINK_X3_UC8279): 792x528, pins {8, 10, 21, 4, 5, 6}, XTEINK_X3_DISPLAY_SPI_HZ = 20 MHz (:1200).
// FreeInkDisplay::setDisplayX3() (FreeInkDisplay.cpp:145-159) keeps a UC8279 profile the boot probe chose and else
// selects XTEINK_X3; selectDriver() routes on ACTIVE.displayController (FreeInkDisplay.cpp:184-198).
#pragma once
#include "Sim.h"
#include "models/X3Model.h"
#define private public
#include "src/driver/Uc8253X3Driver.h"
#include "src/driver/Uc8279Driver.h"
#undef private

namespace sim {

class X3Board : public Board {
 public:
  void select(freeink::FreeInkDisplay& d) override {
    // A hardware reset is not a command on the bus: the stub reports it here (stubs/EpdBus.h reset()).
    d._bus.onReset = [this] { kw().hardwareReset(); };
    d.setDisplayX3();
  }

 protected:
  virtual UltraChipKwModel& kw() = 0;
  void profile(BoardConfig::Board board, BoardConfig::DisplayController controller) {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = board;
    BoardConfig::ACTIVE.displayController = controller;
    BoardConfig::ACTIVE.displayWidth = 792;
    BoardConfig::ACTIVE.displayHeight = 528;
    BoardConfig::ACTIVE.displaySpiHz = 20000000;
    BoardConfig::ACTIVE.display.sclk = 8;
    BoardConfig::ACTIVE.display.mosi = 10;
    BoardConfig::ACTIVE.display.cs = 21;
    BoardConfig::ACTIVE.display.dc = 4;
    BoardConfig::ACTIVE.display.rst = 5;
    BoardConfig::ACTIVE.display.busy = 6;
    simRegisterRead = nullptr;  // neither X3 driver reads the panel back
  }
};

class X3Uc8253Board : public X3Board {
 public:
  X3Uc8253Board() {
    id = "x3-uc8253";
    title = "Xteink X3, UC8253 driver on a UC8179c";
    env = "default";
    needsHalfRefreshSettle = true;  // HalCapabilities.h:122-124: displayController == UC8253 (BoardConfig.h:1266)
  }
  void prepare() override {
    profile(BoardConfig::Board::XteinkX3, BoardConfig::DisplayController::UC8253);
    auto& driver = static_cast<freeink::Uc8253X3Driver&>(freeink::uc8253X3Driver());
    const freeink::Uc8253X3Config& config = driver._cfg;  // the static config uc8253X3ActiveConfig() chose
    rebuildDriver(driver, config);
  }
  PanelModel& model() override { return _model; }
  UltraChipKwModel& kw() override { return _model; }
  Uc8253X3Model _model;
};

class X3Uc8279Board : public X3Board {
 public:
  X3Uc8279Board() {
    id = "x3-uc8279";
    title = "Xteink X3, UC8279d run";
    env = "default";
    needsHalfRefreshSettle = false;  // displayController == UC8279 (BoardConfig.h:1322)
  }
  void prepare() override {
    profile(BoardConfig::Board::XteinkX3Uc8279, BoardConfig::DisplayController::UC8279);
    rebuildDriver(static_cast<freeink::Uc8279Driver&>(freeink::uc8279Driver()));
  }
  PanelModel& model() override { return _model; }
  UltraChipKwModel& kw() override { return _model; }
  Uc8279X3Model _model;
};

#if SIM_FLAVOUR_C3
inline const RegisterBoard kX3Uc8253([] { return std::make_unique<X3Uc8253Board>(); });
inline const RegisterBoard kX3Uc8279([] { return std::make_unique<X3Uc8279Board>(); });
#endif

}  // namespace sim
