#pragma once

#include "activities/Activity.h"

// Runs a manual VCOM display calibration on panels whose driver measures VCOM_DC
// (HalCapabilities::vcomCalibrationReadings() > 0, currently the EEGO A4's UC8279C).
//
// Normally SleepActivity::readPanelVcom() collects one reading on each of the first three
// USB-connected sleeps. This screen lets a reader run all readings on demand — for example
// if the device is rarely put to sleep on USB power or if the panel drifts over time.
//
// Manual Display Calibration in Settings is adapted from crosspoint-reader PR #4813
// ("feat: Add VCOM display calibration for EEGO A4", Justin Mitchell & Uri Tauber).
class DisplayCalibrationActivity final : public Activity {
 public:
  explicit DisplayCalibrationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("DisplayCalibration", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return true; }
  bool preventAutoSleep() override { return state == CALIBRATING; }

 private:
  enum State { WARNING, CALIBRATING, DONE };
  State state = WARNING;

  void startCalibration();
  void runCalibration();
};
