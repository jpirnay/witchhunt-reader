#pragma once

#include <algorithm>

namespace InxGridGeometry {
inline constexpr int columns = 3;
inline constexpr int rows = 4;
inline constexpr int itemsPerPage = columns * rows;
inline constexpr int cellInset = 4;

struct Bounds {
  int x;
  int y;
  int width;
  int height;
};

inline Bounds cellBounds(const int areaX, const int areaY, const int areaWidth, const int areaHeight, const int slot) {
  const int column = slot % columns;
  const int row = slot / columns;
  const int left = column * areaWidth / columns;
  const int top = row * areaHeight / rows;
  return {areaX + left + cellInset, areaY + top + cellInset,
          std::max(1, (column + 1) * areaWidth / columns - left - cellInset * 2),
          std::max(1, (row + 1) * areaHeight / rows - top - cellInset * 2)};
}

inline int indexFromPoint(const int areaX, const int areaY, const int areaWidth, const int areaHeight, const int x,
                          const int y, const int pageStart, const int itemCount) {
  if (areaWidth <= 0 || areaHeight <= 0 || x < areaX || y < areaY || x >= areaX + areaWidth ||
      y >= areaY + areaHeight)
    return -1;

  for (int slot = 0; slot < itemsPerPage && pageStart + slot < itemCount; ++slot) {
    const Bounds cell = cellBounds(areaX, areaY, areaWidth, areaHeight, slot);
    if (x >= cell.x && x < cell.x + cell.width && y >= cell.y && y < cell.y + cell.height)
      return pageStart + slot;
  }
  return -1;
}
}  // namespace InxGridGeometry
