// Solomon controllers on the S3 boards other than the Picco. Evidence notes: models/SsdS3.md.
//
//  x4pro   Xteink X4 Pro, SSD1677       Board::XteinkX4Pro, BoardConfig.h:2276-2291 (pins :2290, 10 MHz :2291,
//                                       NO_FLIP :2361), the default driver config (Ssd1677Driver.cpp:1643-1647)
//  x4c     Xteink X4 Classic, SSD1677   Board::XteinkX4Classic, BoardConfig.h:2430-2441 (pins :2440, 10 MHz :2441,
//                                       NO_FLIP :2471), the default driver config (Ssd1677Driver.cpp:1653)
//  sticky  Seeed reTerminal Sticky      Board::Sticky, BoardConfig.h:1931-1965 (pins :1938, SPI Hz 0 :1939, SD MISO
//                                       :1945, NO_FLIP :1965). SSD1677 with ssd1677StickyTextConfig
//                                       (Ssd1677Driver.cpp:1627), or the SSD2677 of newer units, picked by the
//                                       driver's own probe (stickyHasSsd2677, Ssd1677Driver.cpp:255-262;
//                                       FreeInkDisplay.cpp:230-236).
//
// None of these three boards is among the devices at hand: the X4 Classic and the Sticky are experimental and have
// never run here (hasRun = false), and no X4 Pro is on the bench either, although its profile is hardware-confirmed
// upstream (BoardConfig.h:2270-2275). hasRun is false for all of them.
//
// RAM ping-pong on the SSD1677 boards: Ssd1677Driver::enableRamPingPong reads and sets it only for Board::XteinkX4
// in a FREEINK_DEVICE_X4 build (Ssd1677Driver.cpp:1504-1506), so on these boards it is whatever the panel's OTP says
// and nothing on the bus tells. Each SSD1677 board is registered twice: "-pp-on" and "-pp-off".
//
// The Sticky's probe caches its answer in a function-local static (Ssd1677Driver.cpp:256), so one process sees one
// Sticky controller. The environment variable SIM_STICKY=ssd2677 registers the SSD2677 unit instead of the SSD1677
// ones; smoke_ssds3.cpp runs itself a second time with it set.
#pragma once
#include <cstdlib>
#include <cstring>

#include "Sim.h"
#include "models/Ssd1677Model.h"
#include "models/Ssd2677Model.h"
#define private public
#include "src/driver/Ssd1677Driver.h"
#if SIM_FLAVOUR_STICKY
#include "src/driver/Ssd2677Driver.h"
#endif
#undef private

namespace freeink {
PanelDriver& ssd1677Driver();
PanelDriver& ssd2677Driver();
}  // namespace freeink

namespace sim {

struct SsdS3Profile {
  const char* idPrefix;
  const char* what;
  const char* env;
  BoardConfig::Board board;
  int8_t sclk, mosi, cs, dc, rst, busy, powerEnable;
  uint32_t spiHz;
  int8_t sdMiso;
  uint8_t fastSequence;  // the 0x22 value the board's config has to give a FAST: a check that the right config loaded
};
// BoardConfig.h:2276-2291.
inline constexpr SsdS3Profile kX4ProProfile{"x4pro-ssd1677",
                                            "Xteink X4 Pro, SSD1677",
                                            "x4pro",
                                            BoardConfig::Board::XteinkX4Pro,
                                            12,
                                            11,
                                            13,
                                            18,
                                            14,
                                            6,
                                            -1,
                                            10000000,
                                            40,
                                            0xFC};
// BoardConfig.h:2430-2441.
inline constexpr SsdS3Profile kX4ClassicProfile{"x4c-ssd1677",
                                                "Xteink X4 Classic, SSD1677",
                                                "x4c",
                                                BoardConfig::Board::XteinkX4Classic,
                                                12,
                                                11,
                                                13,
                                                14,
                                                10,
                                                18,
                                                -1,
                                                10000000,
                                                40,
                                                0xFC};
// BoardConfig.h:1931-1945.
inline constexpr SsdS3Profile kStickyProfile{"sticky-ssd1677",
                                             "Seeed reTerminal Sticky, SSD1677",
                                             "sticky",
                                             BoardConfig::Board::Sticky,
                                             13,
                                             14,
                                             15,
                                             16,
                                             17,
                                             18,
                                             47,
                                             0,
                                             12,
                                             0xFF};

inline void applyProfile(const SsdS3Profile& p) {
  BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
  BoardConfig::ACTIVE.board = p.board;
  BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::SSD1677;  // the profile's, on all three
  BoardConfig::ACTIVE.displayWidth = 800;
  BoardConfig::ACTIVE.displayHeight = 480;
  BoardConfig::ACTIVE.displaySpiHz = p.spiHz;
  BoardConfig::ACTIVE.display.sclk = p.sclk;
  BoardConfig::ACTIVE.display.mosi = p.mosi;
  BoardConfig::ACTIVE.display.cs = p.cs;
  BoardConfig::ACTIVE.display.dc = p.dc;
  BoardConfig::ACTIVE.display.rst = p.rst;
  BoardConfig::ACTIVE.display.busy = p.busy;
  BoardConfig::ACTIVE.display.powerEnable = p.powerEnable;
  BoardConfig::ACTIVE.sd.miso = p.sdMiso;
}

class SsdS3Ssd1677Board : public Board {
 public:
  SsdS3Ssd1677Board(const SsdS3Profile& p, bool pingPong)
      : _profile(p), _model(800, 480, pingPong ? Ssd1677Model::PingPong::OnInOtp : Ssd1677Model::PingPong::OffStuck) {
    id = std::string(p.idPrefix) + (pingPong ? "-pp-on" : "-pp-off");
    title = std::string(p.what) + (pingPong ? ", RAM ping-pong on in OTP" : ", RAM ping-pong off in OTP");
    env = p.env;
    keepsSecondaryBuffer = true;  // HalCapabilities.h:357-363: BOARD_HAS_PSRAM
    hasRun = false;
  }
  void prepare() override {
    applyProfile(_profile);
    // 0x2D for the X4's ping-pong read (never sent on these boards); the Sticky's 0x70 probe gets 0x00, and its
    // BUSY reads low (stubs/Arduino.h digitalRead), so stickyHasSsd2677() answers the SSD1677.
    simRegisterRead = [this](uint8_t command, int index) { return _model.readRegister(command, index); };
    auto& driver = static_cast<freeink::Ssd1677Driver&>(freeink::ssd1677Driver());
    const freeink::Ssd1677Config& config = driver._cfg;  // the static config ssd1677ActiveConfig() chose for the board
    if (config.fastSeqOverride != _profile.fastSequence) {
      std::printf("%s: the driver's config gives FAST 0x22=%02X, expected %02X\n", id.c_str(), config.fastSeqOverride,
                  _profile.fastSequence);
      std::abort();
    }
    rebuildDriver(driver, config);
  }
  PanelModel& model() override { return _model; }
  SsdS3Profile _profile;
  Ssd1677Model _model;
};

#if SIM_FLAVOUR_STICKY
class StickySsd2677Board : public Board {
 public:
  StickySsd2677Board() : _model(800, 480, /*rowsBottomUp=*/true) {  // sendPacked, Ssd2677Driver.cpp:316-319
    id = "sticky-ssd2677";
    title = "Seeed reTerminal Sticky, SSD2677 (newer units)";
    env = "sticky";
    keepsSecondaryBuffer = true;
    hasRun = false;
  }
  void prepare() override {
    applyProfile(kStickyProfile);
    simRegisterRead = [this](uint8_t command, int index) { return _model.readRegister(command, index); };
    auto& driver = static_cast<freeink::Ssd2677Driver&>(freeink::ssd2677Driver());
    std::free(driver._old);  // the driver has no destructor for its two PSRAM planes
    std::free(driver._lsb);
    driver._old = driver._lsb = nullptr;
    rebuildDriver(driver);
  }
  PanelModel& model() override { return _model; }
  Ssd2677Model _model;
};
inline bool stickyWantsSsd2677() {
  const char* v = std::getenv("SIM_STICKY");
  return v && std::strcmp(v, "ssd2677") == 0;
}
#endif

#if SIM_FLAVOUR_X4PRO
inline const RegisterBoard kX4ProPpOn([] { return std::make_unique<SsdS3Ssd1677Board>(kX4ProProfile, true); });
inline const RegisterBoard kX4ProPpOff([] { return std::make_unique<SsdS3Ssd1677Board>(kX4ProProfile, false); });
#endif
#if SIM_FLAVOUR_X4C
inline const RegisterBoard kX4ClassicPpOn([] { return std::make_unique<SsdS3Ssd1677Board>(kX4ClassicProfile, true); });
inline const RegisterBoard kX4ClassicPpOff([] {
  return std::make_unique<SsdS3Ssd1677Board>(kX4ClassicProfile, false);
});
#endif
#if SIM_FLAVOUR_STICKY
// One controller a process (see the header comment): the unit this process cannot be is not registered.
struct RegisterBoardIf {
  RegisterBoardIf(bool on, BoardFactory f) {
    if (on) boardRegistry().push_back(std::move(f));
  }
};
inline const RegisterBoardIf kStickyPpOn(!stickyWantsSsd2677(),
                                         [] { return std::make_unique<SsdS3Ssd1677Board>(kStickyProfile, true); });
inline const RegisterBoardIf kStickyPpOff(!stickyWantsSsd2677(),
                                          [] { return std::make_unique<SsdS3Ssd1677Board>(kStickyProfile, false); });
inline const RegisterBoardIf kStickySsd2677(stickyWantsSsd2677(),
                                            [] { return std::make_unique<StickySsd2677Board>(); });
#endif

}  // namespace sim
