#pragma once

#include <algorithm>

#include "components/themes/BaseTheme.h"

// Where File Transfer's two running screens put their lines, codes and Exit button on a full-size panel
// (CrossPointWebServerActivity::renderServerRunning(); a compact panel has a layout of its own).
//
// The stacks were spaced for the 800 px of an X4, without the Exit button that touch boards add at the foot. On the
// EEGO A4, 768 px tall, the button ran 7 px into the key hints, and a hotspot's button overlapped them on every
// 800 px touch board as well. So the gaps give way to the room there is, and keep their full size where they fit.
//
// Pure and header-only: test/server_screen_layout lays it out for each theme, UI font step and panel height.
namespace ServerScreenLayout {

inline constexpr int kQrSize = 198;
inline constexpr int kSignalHeight = 22;
inline constexpr int kSignalLabelGap = 2;
inline constexpr int kUrlLineGap = 5;

struct Input {
  int top = 0;         // under the sub-header
  int bottom = 0;      // where the content ends and the key hints begin
  int bodyLine = 0;    // UI_10_FONT_ID's line height
  int smallLine = 0;   // SMALL_FONT_ID's line height
  int exitHeight = 0;  // the Exit button, 0 where none is drawn
  int spacing = 0;     // the theme's vertical spacing
};

// Where the content of these screens starts, under the header and the sub-header.
constexpr int contentTop(const ThemeMetrics& m) { return m.topPadding + m.headerHeight + m.tabBarHeight; }

// The gap for a stack of `fixed` px with `gaps` gaps in it: two spacings, or an even share of the room when that is
// less.
constexpr int gapFor(const Input& in, const int fixed, const int gaps) {
  return std::clamp((in.bottom - in.top - fixed) / gaps, 0, in.spacing * 2);
}

// Joined to a network.
struct Station {
  int hintY = 0;  // two body lines
  int codeY = 0;
  int urlY = 0;
  int hostnameY = 0;
  int signalY = 0;
  int signalLabelY = 0;
  int exitY = 0;
};

constexpr Station station(const Input& in) {
  const int fixed = in.bodyLine * 2 + kQrSize + in.bodyLine + kUrlLineGap + in.bodyLine + kSignalHeight +
                    kSignalLabelGap + in.smallLine + in.exitHeight;
  // Above the hint, the code, the address and the signal; with the button, above and below that too.
  const int gaps = in.exitHeight > 0 ? 6 : 4;
  const int gap = gapFor(in, fixed, gaps);
  // The hint stands a second gap below the sub-header, out of the room that is left over.
  const int extra = std::clamp(in.bottom - in.top - fixed - gaps * gap, 0, in.spacing * 2);

  Station out;
  out.hintY = in.top + gap + extra;
  out.codeY = out.hintY + in.bodyLine * 2 + gap;
  out.urlY = out.codeY + kQrSize + gap;
  out.hostnameY = out.urlY + in.bodyLine + kUrlLineGap;
  out.signalY = out.hostnameY + in.bodyLine + gap;
  out.signalLabelY = out.signalY + kSignalHeight + kSignalLabelGap;
  out.exitY = out.signalLabelY + in.smallLine + gap;
  return out;
}

// The reader's own hotspot: one code to join it, one to open the page.
struct Hotspot {
  int joinHintY = 0;
  int joinCodeY = 0;
  int openHintY = 0;
  int openCodeY = 0;
  int exitY = 0;
};

constexpr Hotspot hotspot(const Input& in) {
  const int fixed = (in.bodyLine + kQrSize) * 2 + in.exitHeight;
  const int gap = gapFor(in, fixed, in.exitHeight > 0 ? 6 : 4);

  Hotspot out;
  out.joinHintY = in.top + gap;
  out.joinCodeY = out.joinHintY + in.bodyLine + gap;
  out.openHintY = out.joinCodeY + kQrSize + gap;
  out.openCodeY = out.openHintY + in.bodyLine + gap;
  out.exitY = out.openCodeY + kQrSize + gap;
  return out;
}

}  // namespace ServerScreenLayout
