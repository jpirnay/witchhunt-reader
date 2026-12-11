// Onyx BOOX Picco (env picco, flavour picco): Board::Picco, 800x480, PSRAM. One board per panel the driver's probe
// tells apart (Ssd1677Driver.cpp:282-342):
//   picco-se0400nqw47  SE0400NQW47 on the stock "SSD2677" path, Ssd2677Driver. THE PICCO AT HAND carries this one
//                      (docs/contributing/board-support.md:267).
//   picco-yrd0426      SSD1677, Ssd1677Driver with the YRD config.   Not at hand.
//   picco-depg0397     SSD1677, Ssd1677Driver with the DEPG config.  Not at hand.
//   picco-opm040b3     SSD1677, Ssd1677Driver with the OPM config.   Not at hand.
//
// The probe runs once a process (`static bool probed`, Ssd1677Driver.cpp:321-323) and the SSD1677 singleton takes the
// config of the panel that probe saw (:1638, :1658-1660). So: the first board prepared lets the driver's own probe
// read its panel's ID over the bit-banged pins and checks what it picked; every later board writes
// ACTIVE.displayControllerVariant, which is all a later piccoProbePanel() returns (:322), and an SSD1677 board
// whose panel was not the one probed hands the driver a replica of its config (piccoConfigFor below, restating
// :301-373). A replica is checked field by field against the driver's own when its panel is the one probed:
// SIM_PICCO_PROBE=yrd|depg|opm|se picks that panel, so four runs check all of it.
#pragma once
#if SIM_FLAVOUR_PICCO  // boards/All.h includes this in every flavour; the probe exists only in this one
#include <cstdlib>

#include "Sim.h"
#include "models/PiccoModel.h"
#define private public
#include "src/driver/Ssd1677Driver.h"
#include "src/driver/Ssd2677Driver.h"
#undef private
#include "src/lut/Ssd1677Luts.h"

namespace freeink {
PanelDriver& ssd1677Driver();
PanelDriver& ssd2677Driver();
}  // namespace freeink

namespace sim {

// Ssd1677Driver.cpp:301-311 (piccoConfig), :344-351 (piccoStockConfig), :353-366 (the three panels).
inline freeink::Ssd1677Config piccoConfigFor(PiccoPanel panel) {
  using namespace freeink;
  const auto base = [](uint8_t border, const unsigned char* fast, const unsigned char* full) {
    Ssd1677Config c = {{0xAE, 0xC7, 0xC3, 0xC0, 0x80},
                       0x02 /* DRIVER_OUTPUT_SCAN, :63 */,
                       border,
                       0x5A,
                       lut_grayscale_sticky,
                       0xF7,
                       0xDF,
                       0xD7};
    c.piccoWaveforms = true;
    c.grayPowerUpFirst = true;
    c.borderWaveformGray = 0x80;
    c.absoluteGrayscale = true;
    c.fastLut = fast;
    c.fullLut = full;
    c.halfLut = full;
    return c;
  };
  const auto stock = [&](uint8_t border, const unsigned char* image) {
    Ssd1677Config c = base(border, lut_picco_fast, nullptr);
    c.piccoStockGrayscale = true;
    c.grayLut = lut_picco_yrd_opm_gray;
    c.factoryGrayLut = image;
    c.fastSeqOverride = 0xDC;
    return c;
  };
  switch (panel) {
    case PiccoPanel::Yrd0426:
      return stock(0x01, nullptr);
    case PiccoPanel::Opm040b3:
      return stock(0x03, lut_picco_opm_image);
    case PiccoPanel::Depg0397: {
      Ssd1677Config c = base(0x01, lut_picco_depg_custom_fast, lut_picco_depg_full);
      c.piccoStockGrayscale = true;
      c.grayLut = lut_grayscale_sticky;
      c.factoryGrayLut = lut_picco_depg_image;
      c.readerFastLut = lut_picco_depg_custom_fast;
      c.textAaLut = lut_picco_depg_text;
      c.fastSeqOverride = 0xDC;
      return c;
    }
    case PiccoPanel::Se0400nqw47:
      break;
  }
  return {};
}

inline bool sameConfig(const freeink::Ssd1677Config& a, const freeink::Ssd1677Config& b) {
  return std::memcmp(a.booster, b.booster, sizeof a.booster) == 0 && a.driverOutputScan == b.driverOutputScan &&
         a.borderWaveformInit == b.borderWaveformInit && a.halfRefreshTemp == b.halfRefreshTemp &&
         a.grayLut == b.grayLut && a.fullSeqOverride == b.fullSeqOverride && a.fastSeqOverride == b.fastSeqOverride &&
         a.halfSeqOverride == b.halfSeqOverride && a.borderWaveformFull == b.borderWaveformFull &&
         a.borderWaveformFast == b.borderWaveformFast && a.borderWaveformHalf == b.borderWaveformHalf &&
         a.borderWaveformGray == b.borderWaveformGray && a.grayPowerUpFirst == b.grayPowerUpFirst &&
         a.absoluteGrayscale == b.absoluteGrayscale && a.overlayGrayscale == b.overlayGrayscale &&
         a.writeSecondUpdateControlByte == b.writeSecondUpdateControlByte &&
         a.restoreInternalTemperature == b.restoreInternalTemperature && a.blackPulseClean == b.blackPulseClean &&
         a.factoryGrayLut == b.factoryGrayLut && a.fastLut == b.fastLut && a.fullLut == b.fullLut &&
         a.halfLut == b.halfLut && a.fullFromPrevious == b.fullFromPrevious &&
         a.initialHalfRefresh == b.initialHalfRefresh && a.readerFastLut == b.readerFastLut &&
         a.textAaLut == b.textAaLut && a.piccoStockGrayscale == b.piccoStockGrayscale &&
         a.piccoWaveforms == b.piccoWaveforms;
}

// The driver keeps a reference to its config: the replicas live as long as the process.
inline const freeink::Ssd1677Config& piccoReplica(PiccoPanel panel) {
  static const freeink::Ssd1677Config yrd = piccoConfigFor(PiccoPanel::Yrd0426);
  static const freeink::Ssd1677Config depg = piccoConfigFor(PiccoPanel::Depg0397);
  static const freeink::Ssd1677Config opm = piccoConfigFor(PiccoPanel::Opm040b3);
  return panel == PiccoPanel::Yrd0426 ? yrd : panel == PiccoPanel::Depg0397 ? depg : opm;
}

// The profile the driver reads: BoardConfig.h:2097-2154 (PICCO).
inline void piccoProfile() {
  BoardConfig::ACTIVE = BoardConfig::ActiveProfile{};
  BoardConfig::ACTIVE.board = BoardConfig::Board::Picco;                            // :2098
  BoardConfig::ACTIVE.displayController = BoardConfig::DisplayController::SSD1677;  // :2101, "auto-detected"
  BoardConfig::ACTIVE.displayWidth = 800;                                           // :2102
  BoardConfig::ACTIVE.displayHeight = 480;                                          // :2103
  BoardConfig::ACTIVE.display = {48, 47, 18, 17, 16, 15, -1};                       // :2108 SCLK MOSI CS DC RST BUSY
  BoardConfig::ACTIVE.displaySpiHz = 20000000;                                      // :2109
  BoardConfig::ACTIVE.orientation.mirrorX = false;                                  // :2133 NO_FLIP: the panel is
  BoardConfig::ACTIVE.orientation.mirrorY = false;                                  // 800x480, portrait is app-side
  BoardConfig::ACTIVE.displayControllerVariant = 0;                                 // :2147 "not probed"
}

// The one probe of the process, by the driver's own code, and what it left behind.
struct PiccoProbe {
  PiccoPanel panel = PiccoPanel::Se0400nqw47;
  const freeink::Ssd1677Config* driverConfig = nullptr;  // what ssd1677ActiveConfig() chose for that panel
};
inline const PiccoProbe& piccoProbe(PiccoPanel firstBoard) {
  static PiccoProbe probe;
  static bool done = false;
  if (done) return probe;
  done = true;
  probe.panel = firstBoard;
  if (const char* pick = std::getenv("SIM_PICCO_PROBE")) {
    const std::string p = pick;
    probe.panel = p == "yrd"    ? PiccoPanel::Yrd0426
                  : p == "depg" ? PiccoPanel::Depg0397
                  : p == "opm"  ? PiccoPanel::Opm040b3
                                : PiccoPanel::Se0400nqw47;
  }
  piccoProfile();
  for (int i = 0; i < 64; ++i) fakeLevels[i] = 1, fakeModes[i] = 0;
  fakePanelCommand = -1;
  const PiccoPanel answering = probe.panel;
  simRegisterRead = [answering](uint8_t command, int index) { return piccoIdByte(answering, command, index); };
  const uint8_t picked = freeink::piccoProbePanel();
  if (picked != uint8_t(probe.panel)) {
    std::printf("picco probe: the driver picked panel %u for the ID of %s\n", unsigned(picked), name(probe.panel));
    std::abort();
  }
  // Constructed here, after the probe: the singleton's config is the probed panel's (the Sticky's generic one when
  // the probe saw the SE0400NQW47, Ssd1677Driver.cpp:372).
  auto& driver = static_cast<freeink::Ssd1677Driver&>(freeink::ssd1677Driver());
  probe.driverConfig = &driver._cfg;
  if (probe.panel != PiccoPanel::Se0400nqw47 && !sameConfig(*probe.driverConfig, piccoConfigFor(probe.panel))) {
    std::printf("picco probe: the replica config of %s is not the driver's\n", name(probe.panel));
    std::abort();
  }
  std::printf("picco probe: the driver read %s; its config %s\n", name(probe.panel),
              probe.panel == PiccoPanel::Se0400nqw47 ? "is not a Picco SSD1677 one" : "equals the replica");
  return probe;
}

class PiccoSsd1677Board : public Board {
 public:
  explicit PiccoSsd1677Board(PiccoPanel panel, const char* idSuffix) : _panel(panel), _model(panel) {
    id = std::string("picco-") + idSuffix;
    title = std::string("Onyx BOOX Picco, ") + name(panel) + " on SSD1677 (not at hand)";
    env = "picco";
    keepsSecondaryBuffer = true;  // BOARD_HAS_PSRAM (HalCapabilities.h:357-363)
    hasRun = false;               // no Picco with this panel has run here
  }
  void prepare() override {
    const PiccoProbe& probe = piccoProbe(_panel);
    piccoProfile();
    BoardConfig::ACTIVE.displayControllerVariant = uint8_t(_panel);  // what piccoProbePanel() stores (:335)
    const PiccoPanel answering = _panel;
    simRegisterRead = [answering](uint8_t command, int index) { return piccoIdByte(answering, command, index); };
    auto& driver = static_cast<freeink::Ssd1677Driver&>(freeink::ssd1677Driver());
    rebuildDriver(driver, probe.panel == _panel ? *probe.driverConfig : piccoReplica(_panel));
  }
  PanelModel& model() override { return _model; }
  PiccoPanel _panel;
  PiccoSsd1677Model _model;
};

class PiccoSe0400Board : public Board {
 public:
  PiccoSe0400Board() {
    id = "picco-se0400nqw47";
    title = "Onyx BOOX Picco, SE0400NQW47 on SSD2677 (the Picco at hand)";
    env = "picco";
    keepsSecondaryBuffer = true;  // BOARD_HAS_PSRAM (HalCapabilities.h:357-363)
  }
  void prepare() override {
    piccoProbe(PiccoPanel::Se0400nqw47);
    piccoProfile();
    BoardConfig::ACTIVE.displayControllerVariant = uint8_t(PiccoPanel::Se0400nqw47);  // FreeInkDisplay.cpp:225
    simRegisterRead = [](uint8_t command, int index) { return piccoIdByte(PiccoPanel::Se0400nqw47, command, index); };
    rebuildDriver(static_cast<freeink::Ssd2677Driver&>(freeink::ssd2677Driver()));
  }
  PanelModel& model() override { return _model; }
  PiccoSe0400Model _model;
};

inline const RegisterBoard kPiccoSe0400([] { return std::make_unique<PiccoSe0400Board>(); });
inline const RegisterBoard kPiccoYrd([] {
  return std::make_unique<PiccoSsd1677Board>(PiccoPanel::Yrd0426, "yrd0426");
});
inline const RegisterBoard kPiccoDepg([] {
  return std::make_unique<PiccoSsd1677Board>(PiccoPanel::Depg0397, "depg0397");
});
inline const RegisterBoard kPiccoOpm([] {
  return std::make_unique<PiccoSsd1677Board>(PiccoPanel::Opm040b3, "opm040b3");
});

}  // namespace sim
#endif  // SIM_FLAVOUR_PICCO
