#pragma once

#include "components/themes/BaseTheme.h"
#include "InxTabGeometry.h"

namespace InxNavigation {
enum class Tab { None = -1, Recent, Library, Apps, Settings, Statistics };
constexpr int count = InxTabGeometry::count;
constexpr int height = 56;
constexpr int tabIndexAt(const int barX, const int barWidth, const int x) {
  return InxTabGeometry::indexAt(barX, barWidth, x);
}
Rect bar(const GfxRenderer& renderer);
Rect cell(Rect bar, int index);
Tab hit(Rect bar, int x, int y);
void draw(const GfxRenderer& renderer, Rect bar, Tab active);
}
