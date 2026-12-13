// Xteink X4 units with the SSD1677 (env default, flavour c3): Board::XteinkX4, DisplayController::SSD1677,
// 800x480, the default driver config. One board per answer the display option register can give
// Ssd1677Driver::enableRamPingPong(), and one whose register reads on while the planes never swap.
#pragma once
#include "Sim.h"
#include "models/Ssd1677Model.h"
#define private public
#include "src/driver/Ssd1677Driver.h"
#undef private

namespace freeink {
PanelDriver& ssd1677Driver();
}

namespace sim {

class X4Ssd1677Board : public Board {
 public:
  X4Ssd1677Board(Ssd1677Model::PingPong pp, const char* idSuffix, const char* what) : _model(800, 480, pp) {
    id = std::string("x4-ssd1677-") + idSuffix;
    title = std::string("Xteink X4, SSD1677, RAM ping-pong ") + what;
    env = "default";
  }
  void prepare() override {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4;
    BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::SSD1677;
    BoardConfig::ACTIVE.displaySpiHz = 40000000;  // BoardConfig.h:1205-1217 with FREEINK_X4_OVERCLOCK_SPI
    simRegisterRead = [this](uint8_t command, int index) { return _model.readRegister(command, index); };
    auto& driver = static_cast<freeink::Ssd1677Driver&>(freeink::ssd1677Driver());
    const freeink::Ssd1677Config& config = driver._cfg;  // the static config ssd1677ActiveConfig() chose
    rebuildDriver(driver, config);
  }
  PanelModel& model() override { return _model; }
  Ssd1677Model _model;
};

#if SIM_FLAVOUR_C3
inline const RegisterBoard kX4PpOtp([] {
  return std::make_unique<X4Ssd1677Board>(Ssd1677Model::PingPong::OnInOtp, "pp-otp", "on in OTP");
});
inline const RegisterBoard kX4PpSet([] {
  return std::make_unique<X4Ssd1677Board>(Ssd1677Model::PingPong::OffSettable, "pp-set",
                                          "off in OTP, set by the driver");
});
inline const RegisterBoard kX4PpOff([] {
  return std::make_unique<X4Ssd1677Board>(Ssd1677Model::PingPong::OffStuck, "pp-off", "off and not settable");
});
inline const RegisterBoard kX4PpUnreadable([] {
  return std::make_unique<X4Ssd1677Board>(Ssd1677Model::PingPong::Unreadable, "pp-unread", "off, register unreadable");
});
inline const RegisterBoard kX4PpNoSwap([] {
  return std::make_unique<X4Ssd1677Board>(Ssd1677Model::PingPong::OnNoSwap, "pp-noswap", "reads on, never swaps");
});
#endif

}  // namespace sim
