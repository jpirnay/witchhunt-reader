#include "RoundedRaffTheme.h"

#include <GfxRenderer.h>

void RoundedRaffTheme::drawHeader(const GfxRenderer& renderer, const Rect rect, const char* title,
                                  const char* subtitle) const {
  LyraTheme::drawHeader(renderer, rect, title, subtitle);
  if (title != nullptr) {
    const int y = rect.y + rect.height - 2;
    renderer.drawLine(rect.x + 20, y, rect.x + rect.width - 20, y, 2, true);
  }
}
