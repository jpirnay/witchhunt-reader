#pragma once

namespace InxTabGeometry {
inline constexpr int count = 5;

constexpr int indexAt(const int barX, const int barWidth, const int x) {
  if (barWidth <= 0 || x < barX || x >= barX + barWidth) return -1;
  const int index = (x - barX) * count / barWidth;
  return index < count ? index : count - 1;
}
}  // namespace InxTabGeometry
