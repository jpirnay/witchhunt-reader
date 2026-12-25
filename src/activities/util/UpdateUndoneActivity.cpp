#include "UpdateUndoneActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "UpdateTrial.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"
#include "components/themes/PanelMetrics.h"
#include "fontIds.h"

void UpdateUndoneActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void UpdateUndoneActivity::loop() {
  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    if (ev.type != ButtonEventManager::PressType::Short) continue;
    if (ev.button == MappedInputManager::Button::Back || ev.button == MappedInputManager::Button::Confirm) {
      update_trial::forgetGivenWay();
      activityManager.goHome();
      return;
    }
  }
}

void UpdateUndoneActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_UPDATE_UNDONE_TITLE), nullptr);

  const Rect body = UITheme::getBodyRect(renderer, true, false);
  const int font = PanelMetrics::COMPACT ? SMALL_FONT_ID : UI_10_FONT_ID;
  const int lineHeight = renderer.getLineHeight(font);
  const int left = body.x + metrics.contentSidePadding;
  const int width = std::max(0, body.width - metrics.contentSidePadding * 2);
  int y = body.y;
  // One line is kept for the version.
  const int maxLines = std::max(1, body.height / lineHeight - 1);
  for (const auto& line : renderer.wrappedText(font, tr(STR_UPDATE_UNDONE), width, maxLines)) {
    renderer.drawText(font, left, y, line.c_str());
    y += lineHeight;
  }
  renderer.drawText(font, left, y, CROSSPOINT_VERSION, true, EpdFontFamily::BOLD);

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_CONFIRM), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
