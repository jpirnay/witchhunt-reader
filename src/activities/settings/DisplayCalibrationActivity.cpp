#include "DisplayCalibrationActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalDisplay.h>
#include <I18n.h>
#include <Logging.h>

#include "MappedInputManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"

void DisplayCalibrationActivity::onEnter() {
  Activity::onEnter();
  state = WARNING;
  ConfirmationActivity::Question question;
  question.headline = tr(STR_CALIBRATE_DISPLAY);
  question.message = tr(STR_CALIBRATE_DISPLAY_BODY);
  question.acceptLabel = StrId::STR_START;
  startActivityForResult(std::make_unique<ConfirmationActivity>(renderer, mappedInput, std::move(question)),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             finish();
                             return;
                           }
                           startCalibration();
                         });
}

void DisplayCalibrationActivity::startCalibration() {
  {
    RenderLock lock(*this);
    state = CALIBRATING;
  }
  // Paint the status message and wait for it before driving the panel's VCOM auto-measure,
  // which blocks for ~9.4 s per reading and lightens dark areas on screen.
  requestUpdateAndWait();
  runCalibration();
}

void DisplayCalibrationActivity::loop() {
  if (state == DONE && mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
  }
}

void DisplayCalibrationActivity::runCalibration() {
  const uint8_t readings = HalCapabilities::vcomCalibrationReadings();
  LOG_INF("CALIB", "Display VCOM calibration: %u reading(s)", static_cast<unsigned>(readings));

  // Keep other renders off the panel until all readings finish.
  RenderLock lock(*this);
  for (uint8_t i = 0; i < readings; ++i) {
    display.refreshVcom();
  }

  LOG_INF("CALIB", "Display VCOM calibration complete");
  state = DONE;
  requestUpdate();
}

void DisplayCalibrationActivity::render(RenderLock&&) {
  if (state == WARNING) return;

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{contentRect.x, metrics.topPadding, contentRect.width, metrics.headerHeight},
                 tr(STR_CALIBRATE_DISPLAY));

  const int midY = contentRect.y + contentRect.height / 2;

  if (state == CALIBRATING) {
    GUI.drawBodyText(renderer, contentRect, midY, tr(STR_CALIBRATE_DISPLAY_RUNNING));
    renderer.displayBuffer();
    return;
  }

  GUI.drawBodyText(renderer, contentRect, midY, tr(STR_CALIBRATE_DISPLAY_DONE), {.bold = true});
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  // FULL so the completion screen clears any fading left by the VCOM measurement passes.
  renderer.displayBuffer(HalDisplay::FULL_REFRESH);
}
