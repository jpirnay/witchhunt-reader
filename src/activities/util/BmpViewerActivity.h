#pragma once

#include <Epub/converters/ImageToFramebufferDecoder.h>
#include <I18nKeys.h>

#include <functional>
#include <string>

#include "../Activity.h"
#include "ConfirmationActivity.h"
#include "MappedInputManager.h"

class BmpViewerActivity final : public Activity {
 public:
  BmpViewerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string filePath);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // Force Refresh: the picture is drawn again. The raw flush of the B/W frame took its grays off. After
  // crosspoint-reader PR #4797 (mattcarter11), which does so for its image viewer.
  bool handleForcedRefresh(HalDisplay::RefreshMode) override {
    requestUpdate();
    return true;
  }
  // No clock here, and a picture is several seconds of refreshes: not on the minute's tick.
  bool shouldSkipPeriodicUpdate() const override { return true; }
  // A picture viewer: in Dark Mode its picture would lose its grays (inverted output is B/W), so it shows as always.
  DarkMode::ScreenPolarity outputPolarity() const override { return DarkMode::ScreenPolarity::Normal; }

 private:
  std::string filePath;
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  // Per-session, like grayscaleDisplay below. It used to be held in
  // CrossPointSettings::imageDithering and "saved" — but that field had no
  // registry row and no serializer line, so every save wrote nothing and every
  // boot reset it. Keeping it here says what it has always actually done.
  uint8_t imageDitherMode;
#endif
  // What render() draws, and what it found: read and written under the RenderLock.
  // Per-session toggle: monochrome (1-bit Atkinson, single decode) vs grayscale (4-level dither, multipass).
  // Not persisted — defaults to grayscale every time the viewer opens.
  bool grayscaleDisplay = true;
  // True after a successful BMP render iff the bitmap actually carries greyscale data.
  // Used to gate the BW/Gray toggle in loop() — pure 1-bit BMPs cannot be toggled.
  bool bmpHasGreyscale = false;
  // The next pass clears the panel first (toggleDisplayMode()).
  bool clearPanelFirst = false;
  // How "Set as sleep screen" went. The next pass says so over the picture, once.
  enum class SleepScreenOutcome : uint8_t { None, Set, Failed };
  SleepScreenOutcome sleepScreenOutcome = SleepScreenOutcome::None;
  // The capture for the sleep screen has just put the picture on the panel: the next pass draws the popup only.
  bool pictureOnPanel = false;

  // These draw and push; the caller holds the RenderLock.
  void drawPictureOrError();
  bool drawBmpImage(bool showControls = true);
  // With savedForSleep the view changes to black and white, and the picture is written to SleepBmp::kTempPath without
  // the button hints; whether that worked goes there. Returns whether the picture is on the panel.
  bool drawDecodedImage(bool* savedForSleep = nullptr);
  void drawError(const char* message);
  void toggleDisplayMode();
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  void cycleDitherMode();
  StrId getCurrentDitherModeLabel() const;
#endif
  void confirmSetAsSleepScreen();
  void setAsSleepScreen();
  bool captureAsSleepScreen();

 public:
  // Sets a BMP file as the sleep screen without needing an open viewer instance.
  // Returns true on success.  Only works for .bmp files; for JPG/PNG open BmpViewerActivity.
  static bool setBmpFileAsSleepScreen(const std::string& filePath);

  // Asked before an image replaces /sleep.bmp, which keeps no copy of the image it held.
  static ConfirmationActivity::Question sleepScreenQuestion(const std::string& imagePath);
};
