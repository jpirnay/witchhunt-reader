#pragma once

#include <algorithm>

// The rounded corners of a panel whose case cuts into it (the EEGO A4), and what keeps clear of them.
//
// The radii are the board profile's (BoardProfile::cornerRadius, bottomCornerRadius), 0 on every board with square
// corners, where all of this comes out as 0. GfxRenderer::getPanelCorners() gives them in the frame being drawn.
//
// The rule is the profile's own: chrome in a corner -- a status line, a clock -- stays the corner's radius away from
// the side edge, which is more than the arc itself takes at the line's height. After CrossPoint's handling of the same
// corners (PR #3986, Justin Mitchell).
namespace PanelCorners {

struct Radii {
  int topLeft = 0;
  int topRight = 0;
  int bottomRight = 0;
  int bottomLeft = 0;
};

// Portrait: one radius for the upper pair and one for the lower, which takes the upper's when it is 0.
constexpr Radii portrait(const int cornerRadius, const int bottomCornerRadius) {
  const int lower = bottomCornerRadius > 0 ? bottomCornerRadius : cornerRadius;
  return Radii{cornerRadius, cornerRadius, lower, lower};
}

// The same corners in the next orientation of GfxRenderer::Orientation: portrait, landscape clockwise, portrait
// inverted, landscape counter-clockwise. What was the left edge is the top edge then, as in getOrientedViewableTRBL().
constexpr Radii turned(const Radii& r) { return Radii{r.bottomLeft, r.topLeft, r.topRight, r.bottomRight}; }

constexpr Radii turned(Radii r, int quarters) {
  for (; quarters > 0; quarters--) r = turned(r);
  return r;
}

struct Sides {
  int left = 0;
  int right = 0;
};

// What a row of chrome from `y`, `height` tall, keeps clear of the left and the right edge.
constexpr Sides rowClearance(const Radii& r, const int screenHeight, const int y, const int height) {
  Sides sides;
  if (y < r.topLeft) sides.left = r.topLeft;
  if (y < r.topRight) sides.right = r.topRight;
  if (y + height > screenHeight - r.bottomLeft) sides.left = std::max(sides.left, r.bottomLeft);
  if (y + height > screenHeight - r.bottomRight) sides.right = std::max(sides.right, r.bottomRight);
  return sides;
}

// How far in from both edges a picture in the corner starts, so that its own corner is on the arc at the least:
// radius * (1 - 1/sqrt(2)), up to the next multiple of 8, the step GfxRenderer::drawImage() can place a picture on.
constexpr int pictureInset(const int radius) { return radius > 0 ? ((radius * 75 + 255) / 256 + 7) / 8 * 8 : 0; }

}  // namespace PanelCorners
