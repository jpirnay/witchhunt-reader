#include "FullScreenMessageActivity.h"

#include <GfxRenderer.h>

#include "components/UITheme.h"
#include "fontIds.h"

void FullScreenMessageActivity::onEnter() {
  Activity::onEnter();
  RenderLock lock(*this);

  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = (renderer.getScreenHeight() - height) / 2;

  renderer.clearScreen();
  const Rect screen{0, 0, renderer.getScreenWidth(), renderer.getScreenHeight()};
  GUI.drawBodyText(renderer, screen, top, text.c_str(), {.bold = style == EpdFontFamily::BOLD});
  renderer.displayBuffer(refreshMode);
}
