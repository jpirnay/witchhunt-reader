// The LilyGo T5S3's LgfxEpdConfig for the simulator (flavour lilygo; run_sim.py links stubs/<flavour>_extra.cpp).
//
// The real freeink::lilygoT5S3LgfxConfig() is freeink-sdk/libs/hardware/BoardT5S3/src/LilyGoT5S3LgfxConfig.cpp. It is
// not plain data: buildConfig() (:200-302) reads the panel temperature from the TPS65185 over I2C (:76-83) and its
// power hooks drive the PCA9535 expander (:105-198), so it cannot compile here. This file restates what it returns,
// field by field (:249-301), and compiles the REAL waveform tables (ED047TC2Waveform.cpp) unchanged.
// Line numbers are LilyGoT5S3LgfxConfig.cpp's at SDK e04f5f6b.
//
// Temperature: the real config falls back to 25 C when the thermistor read fails (:21 kAssumedTemperatureC, :201-203).
// The simulator uses 25 C, or SIM_T5S3_TEMP_C from the environment, read once: the config is built once a process, as
// on the device (:313-316).
#include <Arduino.h>
#include <ED047TC2Waveform.h>
#include <LgfxEpdConfig.h>

#include <cstdlib>

#include "lgfx/v1/platforms/esp32/Panel_EPD.hpp"

// run_sim.py copies the board library's tables under the build root, and its header beside the display library's.
#include "t5s3/ED047TC2Waveform.cpp"

namespace {

// The hooks' contract only (LgfxEpdConfig.h power hooks; LilyGoT5S3LgfxConfig.cpp:105-198): each reports success.
// The PMIC sequence itself is not simulated.
bool prepareEpdPower() { return true; }
bool epdPowerOn() { return true; }
bool epdPowerOff() { return true; }

int simTemperatureC() {
  const char* env = std::getenv("SIM_T5S3_TEMP_C");
  return env && *env ? std::atoi(env) : 25;
}

freeink::LgfxEpdConfig buildConfig() {
  static constexpr uint32_t kUnusedLut[] = {0u};                              // :219
  const size_t range = freeink::ed047tc2::tempRangeIndex(simTemperatureC());  // :220
  const uint32_t* fast = freeink::ed047tc2::kFastLut[range];
  const size_t fastStep = freeink::ed047tc2::kFastLutStep[range];
  const uint32_t* clean = freeink::ed047tc2::kCleanLut[range];
  const size_t cleanStep = freeink::ed047tc2::kCleanLutStep[range];
  const uint8_t grayDark = freeink::grayLevelByte(freeink::ed047tc2::kGrayLevelDark[range]);    // :228
  const uint8_t grayLight = freeink::grayLevelByte(freeink::ed047tc2::kGrayLevelLight[range]);  // :229
  return {
      {5, 6, 7, 15, 16, 17, 18, 8},  // EP_D0..EP_D7, BoardT5S3Pins.h:45-52
      41,                            // EP_STH
      45,                            // EP_STV
      -1,
      42,  // EP_LEH
      4,   // EP_CKH
      48,  // EP_CKV
      46,  // T5S3_LORA_CS, as :267 passes it
      16000000,
      8,
      0,  // rotation
      {&prepareEpdPower, &epdPowerOn, &epdPowerOff},
      kUnusedLut,  // lutQuality: write-only mode here, never refreshed with (:272)
      1,
      clean,  // lutText: Full/Half refreshes (:274)
      cleanStep,
      fast,  // lutFast: page turns and the single-push AA (:276)
      fastStep,
      kUnusedLut,  // lutFastest: one end row, so normalizeForCleanBank re-tags without driving (LgfxEpdDriver.cpp:747)
      1,
      grayDark,
      grayLight,
      true,  // grayNudgeInFastBank
      true,  // cleanBankNeedsFreshBackground
  };
}

}  // namespace

namespace freeink {
const LgfxEpdConfig& lilygoT5S3LgfxConfig() {
  static const LgfxEpdConfig cfg = buildConfig();
  return cfg;
}
}  // namespace freeink
