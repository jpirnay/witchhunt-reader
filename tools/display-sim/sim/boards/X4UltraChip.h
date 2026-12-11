// X4-family units whose panel carries an UltraChip controller in place of the SSD1677 (BoardConfig.h:160-168):
// the UC8179 (Uc8179Driver) or the 800x480 UC8279 (Uc8279X4Driver). The facade takes the driver from
// BoardConfig::ACTIVE.displayController (FreeInkDisplay.cpp:204-222), which the boot probe sets.
//
//   flavour c3     Board::XteinkX4         XTEINK_X4          BoardConfig.h:1210-1241   no PSRAM
//   flavour x4pro  Board::XteinkX4Pro      XTEINK_X4_PRO      BoardConfig.h:2276-2389   PSRAM
//   flavour x4c    Board::XteinkX4Classic  XTEINK_X4_CLASSIC  BoardConfig.h:2430-2486   PSRAM, has never run here
//
// All three profiles are 800x480 and name the SSD1677 as the boot default; the probe replaces the controller and, for
// the UC8279, stores VER's LUT_VER byte in displayControllerVariant (BoardConfig.h:1023-1025; 0 in every profile:
// :1241, :2389, :2486). The boards here take 0x68, the ZHX bank (Uc8279X4Driver.cpp:89-96): a 0x02 / 0x03 unit runs
// the same sequences with the kXtfAa02 tables, whose tone pushes are one frame shorter.
#pragma once
#include "Sim.h"
#include "models/UltraChipX4Model.h"
#define private public
#include "src/driver/Uc8179Driver.h"
#include "src/driver/Uc8279X4Driver.h"
#undef private

namespace freeink {
PanelDriver& uc8179Driver();
PanelDriver& uc8279X4Driver();
}  // namespace freeink

namespace sim {

class X4UltraChipBoard : public Board {
 public:
  X4UltraChipBoard(BoardConfig::Board board, UltraChipX4Model::Chip chip, const char* boardId, const char* boardTitle,
                   const char* envName, uint32_t spiHz, bool psram, bool ran)
      : _model(800, 480, chip), _board(board), _chip(chip), _spiHz(spiHz) {
    const bool uc8179 = chip == UltraChipX4Model::Chip::Uc8179;
    id = std::string(boardId) + (uc8179 ? "-uc8179" : "-uc8279");
    title = std::string(boardTitle) + (uc8179 ? ", UC8179" : ", UC8279 (LUT_VER 0x68)");
    env = envName;
    keepsSecondaryBuffer = psram;  // HalCapabilities.h:357-363
    hasRun = ran;
  }
  void prepare() override {
    BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
    BoardConfig::ACTIVE.board = _board;
    BoardConfig::ACTIVE.displaySpiHz = _spiHz;  // the UltraChip drivers cap it at 20 MHz (UltraChipSpi.h:12-17)
    simRegisterRead = nullptr;                  // neither driver reads the panel back
    if (_chip == UltraChipX4Model::Chip::Uc8179) {
      BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::UC8179;
      auto& driver = static_cast<freeink::Uc8179Driver&>(freeink::uc8179Driver());
      const freeink::Uc8179Config& config = driver._cfg;  // the static config uc8179ActiveConfig() chose
      rebuildDriver(driver, config);
    } else {
      BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::UC8279;
      BoardConfig::ACTIVE.displayControllerVariant = 0x68;
      auto& driver = static_cast<freeink::Uc8279X4Driver&>(freeink::uc8279X4Driver());
      const freeink::Uc8279X4Config& config = driver._cfg;
      rebuildDriver(driver, config);
    }
  }
  PanelModel& model() override { return _model; }
  UltraChipX4Model _model;

 private:
  BoardConfig::Board _board;
  UltraChipX4Model::Chip _chip;
  uint32_t _spiHz;
};

#if SIM_FLAVOUR_C3
// displaySpiHz: FREEINK_X4_DISPLAY_SPI_HZ, 40 MHz with FREEINK_X4_OVERCLOCK_SPI (BoardConfig.h:1205-1217).
inline const RegisterBoard kX4Uc8179([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4, UltraChipX4Model::Chip::Uc8179, "x4",
                                            "Xteink X4", "default", 40000000, false, true);
});
inline const RegisterBoard kX4Uc8279([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4, UltraChipX4Model::Chip::Uc8279, "x4",
                                            "Xteink X4", "default", 40000000, false, true);
});
#endif

#if SIM_FLAVOUR_X4PRO
// displaySpiHz: XTEINK_DISPLAY_SPI_HZ, 10 MHz (BoardConfig.h:1183, :2291).
inline const RegisterBoard kX4ProUc8179([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4Pro, UltraChipX4Model::Chip::Uc8179, "x4pro",
                                            "Xteink X4 Pro", "x4pro", 10000000, true, true);
});
inline const RegisterBoard kX4ProUc8279([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4Pro, UltraChipX4Model::Chip::Uc8279, "x4pro",
                                            "Xteink X4 Pro", "x4pro", 10000000, true, true);
});
#endif

#if SIM_FLAVOUR_X4C
// displaySpiHz: XTEINK_DISPLAY_SPI_HZ, 10 MHz (BoardConfig.h:2441). Experimental: built and published, never run here.
inline const RegisterBoard kX4cUc8179([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4Classic, UltraChipX4Model::Chip::Uc8179, "x4c",
                                            "Xteink X4 Classic", "x4c", 10000000, true, false);
});
inline const RegisterBoard kX4cUc8279([] {
  return std::make_unique<X4UltraChipBoard>(BoardConfig::Board::XteinkX4Classic, UltraChipX4Model::Chip::Uc8279, "x4c",
                                            "Xteink X4 Classic", "x4c", 10000000, true, false);
});
#endif

}  // namespace sim
