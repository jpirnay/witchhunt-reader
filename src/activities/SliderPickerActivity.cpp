#include "SliderPickerActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <I18n.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "activities/ActivityResult.h"
#include "components/SliderGeometry.h"
#include "components/UITheme.h"
#include "components/themes/HeaderLayout.h"
#include "fontIds.h"

namespace {
constexpr int kSmallStep = 1;
constexpr int kLargeStep = 10;

// The bar, in one place. render() paints it and handleSliderTouch() hit-tests it, and the two
// must agree to the pixel or the knob lands somewhere other than the fingertip. Derived rather
// than recorded: it depends only on the content rect, the title's line height and a few constants,
// so both tasks can compute it and there is no snapshot to go stale.
constexpr int kMaxBarWidth = 360;
constexpr int kBarHeight = 16;
// Below the top of the body under the title: the value line, then the bar.
constexpr int kValueOffset = 40;
constexpr int kBarOffset = 90;

// Finger-sized hit band around a 16 px bar. The SDK's own components use 44 px as the minimum
// touch target (CoverGridProps::minTouchSize) and a slider is the control where a near-miss is
// most annoying, so the band is centred on the bar and padded to at least that.
constexpr int kTouchBandHeight = 56;

int barWidth(const GfxRenderer& renderer) {
  const int padding = UITheme::getInstance().getMetrics().contentSidePadding;
  return std::min(kMaxBarWidth, UITheme::getContentRect(renderer, true, false).width - padding * 2);
}

int barLeft(const GfxRenderer& renderer) {
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);
  return contentRect.x + (contentRect.width - barWidth(renderer)) / 2;
}

// The title and everything under it, measured from the top of the content area this screen's hint
// strips leave: opened over the reader (the percent jump), the picker is in the book's orientation,
// where the bottom strip lies across the logical top in PortraitInverted, and the side boxes do in
// landscape on boards whose side keys sit on that edge. Upright the top is 0, as it always was.
Rect contentArea(const GfxRenderer& renderer) { return UITheme::getContentRect(renderer, true, true); }

int bodyTop(const GfxRenderer& renderer) {
  return HeaderLayout::overlayBody(contentArea(renderer), renderer.getLineHeight(UI_12_FONT_ID)).y;
}

int barTop(const GfxRenderer& renderer) { return bodyTop(renderer) + kBarOffset; }
Rect actionButton(const GfxRenderer& renderer, bool confirm) {
  constexpr int gap = 12;
  const int width = (barWidth(renderer) - gap) / 2;
  return Rect(barLeft(renderer) + (confirm ? width + gap : 0), barTop(renderer) + 48, width, 52);
}
}  // namespace

void SliderPickerActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void SliderPickerActivity::onExit() { Activity::onExit(); }

void SliderPickerActivity::adjustValue(const int delta) {
  const int before = value;
  value += delta;
  if (value < cfg.minValue) value = cfg.minValue;
  if (value > cfg.maxValue) value = cfg.maxValue;
  if (value != before && cfg.onPreview) cfg.onPreview(value);
  requestUpdate();
}

void SliderPickerActivity::setValue(const int newValue) {
  const int clamped = newValue < cfg.minValue ? cfg.minValue : (newValue > cfg.maxValue ? cfg.maxValue : newValue);
  // Only repaint on a real change. Load-bearing for the drag below: isScreenTouchHeld() reports
  // on EVERY loop pass while the finger is down, and a repaint per pass would queue e-paper
  // refreshes far faster than the panel can retire them.
  if (clamped == value) return;
  value = clamped;
  // Inside the no-change guard on purpose: a drag reports on every loop pass, and previewing
  // the same value again would drive the hardware at the polling rate for no visible gain.
  if (cfg.onPreview) cfg.onPreview(value);
  requestUpdate();
}

// Tap or drag the bar to name a value outright, instead of stepping to it.
//
// Drag is handled, and on e-paper that needs saying: each repaint is a panel refresh of several
// hundred ms, so a slider cannot track a finger the way an LCD one does. What makes it usable
// is that the VALUE follows the finger every pass while the repaint only happens when the value
// actually changes, and the render task supersedes a pending update when a newer one arrives.
// The number therefore lands where the finger stopped, even though the screen shows only some
// of the intermediate positions. That is the right trade here: the alternative, refusing drag
// and accepting taps only, makes fine adjustment on a 100-step range unpleasant.
//
// A tap does NOT confirm. It moves the value and leaves committing to Confirm, exactly as the
// buttons do — and Confirm is reachable by touch through the hint strip. Jumping straight to a
// tapped percentage would make a mis-tap a navigation the reader has to undo.
bool SliderPickerActivity::handleSliderTouch() {
  if (!mappedInput.hasTouch()) return false;

  const int barX = barLeft(renderer);
  // Deliberately more generous than the drawn bar in both axes: 16 px is far below a finger
  // target, and a contact just past either end reads as "go to that end" rather than as a miss
  // (SliderGeometry::valueForX clamps). Horizontal slack matches the vertical padding so the
  // band is a comfortable rectangle rather than a hairline.
  const int barW = barWidth(renderer);
  const int bandPad = (kTouchBandHeight - kBarHeight) / 2;
  const int bandTop = barTop(renderer) - bandPad;
  const int bandLeft = barX - bandPad;
  const int bandRight = barX + barW + bandPad;
  const auto touchX = [&](const int x, const int left) {
    return cfg.reversed ? SliderGeometry::mirroredX(x, left, barW) : x;
  };
  const auto inBand = [&](const int x, const int y) {
    return y >= bandTop && y < bandTop + kTouchBandHeight && x >= bandLeft && x < bandRight;
  };

  int x = 0;
  int y = 0;
  // Held first: a drag is a live contact, and isScreenTouchHeld() has no tap-slop gate, so it
  // reports the finger's position from the moment it lands rather than only on release.
  if (mappedInput.isScreenTouchHeld(x, y) && inBand(x, y)) {
    setValue(SliderGeometry::valueForX(touchX(x, barX), barX, barW, cfg.minValue, cfg.maxValue));
    return true;
  }
  // Then the release edge, which catches a tap too brief to have been seen as held.
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  if (inBand(x, y)) {
    setValue(SliderGeometry::valueForX(touchX(x, barX), barX, barW, cfg.minValue, cfg.maxValue));
    return true;
  }
  if constexpr (HalCapabilities::powerAndTouchOnly()) {
    for (bool confirm : {false, true}) {
      const Rect r = actionButton(renderer, confirm);
      if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) {
        finishSelection(confirm);
        return true;
      }
    }
  }
  return false;
}

void SliderPickerActivity::finishSelection(bool confirm) {
  if (confirm) {
    setResult(PercentResult{value});
  } else {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
  }
  finish();
}

void SliderPickerActivity::loop() {
  // Ahead of the button queue: while a finger is dragging the bar, a queued step press would
  // fight it for the same value.
  if (handleSliderTouch()) return;

  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    if (ev.button == MappedInputManager::Button::Back && ev.type == ButtonEventManager::PressType::Short) {
      finishSelection(false);
      return;
    }

    if (ev.button == MappedInputManager::Button::Confirm && ev.type == ButtonEventManager::PressType::Short) {
      finishSelection(true);
      return;
    }

    // Fine step on logical Left/Right, coarse on logical Up/Down (below) — four directions, four
    // buttons, one meaning each. The PageBack/PageForward names that used to be matched here as
    // well are the SIDE buttons under a second name, i.e. the coarse pair: a single press of the
    // side back button ran both arms and moved the value by +10 then -1.
    if (MappedInputManager::isDirection(ev.button, MappedInputManager::Direction::Left) &&
        ev.type == ButtonEventManager::PressType::Short) {
      adjustValue(cfg.reversed ? kSmallStep : -kSmallStep);
      return;
    }

    if (MappedInputManager::isDirection(ev.button, MappedInputManager::Direction::Right) &&
        ev.type == ButtonEventManager::PressType::Short) {
      adjustValue(cfg.reversed ? -kSmallStep : kSmallStep);
      return;
    }
  }

  buttonNavigator.onPressAndContinuous(ButtonNavigator::getStepPreviousButtons(), [this] { adjustValue(kLargeStep); });
  buttonNavigator.onPressAndContinuous(ButtonNavigator::getStepNextButtons(), [this] { adjustValue(-kLargeStep); });
}

void SliderPickerActivity::render(RenderLock&&) {
  renderer.clearScreen();

  renderer.drawCenteredText(UI_12_FONT_ID, HeaderLayout::overlayTitleY(contentArea(renderer)), I18N.get(cfg.titleId),
                            true, EpdFontFamily::BOLD);

  std::string valueText;
  if (!cfg.zeroLabel.empty() && value == cfg.minValue) {
    valueText = cfg.zeroLabel;
  } else if (!cfg.maxLabel.empty() && value == cfg.maxValue) {
    valueText = cfg.maxLabel;
  } else {
    valueText = std::to_string(value) + cfg.suffix;
  }
  renderer.drawCenteredText(UI_12_FONT_ID, bodyTop(renderer) + kValueOffset, valueText.c_str(), true,
                            EpdFontFamily::BOLD);

  const int barX = barLeft(renderer);
  const int barY = barTop(renderer);
  const int barW = barWidth(renderer);

  renderer.drawRect(barX, barY, barW, kBarHeight);

  // Same mapping the hit test inverts — see SliderGeometry.
  const int fillWidth = SliderGeometry::fillWidthFor(value, barW, cfg.minValue, cfg.maxValue);
  const int fillX = cfg.reversed ? SliderGeometry::reversedFillX(value, barX, barW, cfg.minValue, cfg.maxValue)
                                 : SliderGeometry::trackX(barX);
  if (fillWidth > 0) {
    renderer.fillRect(fillX, barY + 2, fillWidth, kBarHeight - 4);
  }

  const int knobX = (cfg.reversed ? fillX : fillX + fillWidth) - 2;
  renderer.fillRect(knobX, barY - 4, 4, kBarHeight + 8, true);

  if constexpr (HalCapabilities::powerAndTouchOnly()) {
    for (bool confirm : {false, true}) {
      const Rect r = actionButton(renderer, confirm);
      const char* label = confirm ? tr(STR_CONFIRM) : tr(STR_CANCEL);
      renderer.drawRect(r.x, r.y, r.width, r.height);
      renderer.drawText(UI_12_FONT_ID, r.x + (r.width - renderer.getTextWidth(UI_12_FONT_ID, label)) / 2,
                        r.y + (r.height - renderer.getLineHeight(UI_12_FONT_ID)) / 2, label);
    }
  } else {
    renderer.drawCenteredText(SMALL_FONT_ID, barY + 30, I18N.get(cfg.hintId), true);

    // The slider runs across the screen, so - / + ride logical Left/Right and move to whichever
    // button pair lies on that axis; the coarse step rides logical Up/Down and is unlabelled.
    const auto hints =
        mappedInput.mapHints(tr(STR_BACK), tr(STR_SELECT), cfg.reversed ? "+" : "-", cfg.reversed ? "-" : "+", "", "");
    GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
    GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);
  }

  renderer.displayBuffer();
}
