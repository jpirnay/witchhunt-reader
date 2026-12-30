#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIIcon.h>

#include <cstdint>
#include <cstdio>

#include "components/icons/lightIcons.h"

// The light drawer's layout, kept out of FrontlightPanelActivity so that it needs FreeInkUI and nothing else of the
// firmware's: the activity draws it, and test/light_drawer_layout lays it out at each lit board's size.
//
// Each level is one flat bar between its step buttons, [-][Brightness 78%][+], black up to the level, with its name and
// value written on it: paper where the black runs under them, ink on the light gray beyond. The bar has no handle, so
// its black edge is where the finger is. Where the name and the value do not fit on the bar in any size (the Murphy's
// is 116 px long, too short for "Brightness 100%"), they stand on a line above it (captionFor).
//
// Two switches, the reading light (bulb) and Dark Mode (contrast disc), both gray plates as the step buttons are, with
// the filled icon while on, so the two read as one pair:
//  - with a warmth channel, each closes a bar: the bulb the brightness row, the disc the warmth row;
//  - without one, the brightness row gives its whole width to its bar, and the two switches stand under it.
//
// The last row acts on the screen below the drawer, which closes for it: sleep, turn the page (over a book whose page
// can be turned), Touch Lock (black while it is on), and a clean refresh. Beside the turn, on a board that feels how it
// is held, Auto-Rotate: a switch like the two above, black while on, and the drawer stays open for it. Without a warmth
// channel the row shares its line with the two switches where the line is wide enough for all of them.
//
// The look of the bars and plates follows the frontlight panel of Kaft, a CrossPoint fork by Tim Van Damme
// (github.com/maxvoltar/kaft-crosspoint, src/components/themes/kaft/KaftControlCenter.cpp, MIT): the name and value on
// the bar in two inks, the joined step buttons, the borderless gray plates, the smaller text where the large does
// not fit, and the row of actions. The code is ours, drawn through FreeInkUI; the icons are Lucide's (lightIcons.h).
namespace LightDrawerLayout {

namespace fui = freeink::ui;

constexpr fui::ActionId ACTION_BRIGHTNESS = 1;
constexpr fui::ActionId ACTION_WARMTH = 2;
constexpr fui::ActionId ACTION_LIGHT = 3;
constexpr fui::ActionId ACTION_BRIGHTNESS_STEP = 4;
constexpr fui::ActionId ACTION_WARMTH_STEP = 5;
constexpr fui::ActionId ACTION_DISMISS = 6;
constexpr fui::ActionId ACTION_DARK_MODE = 7;
constexpr fui::ActionId ACTION_TILE = 8;  // the value is the Tile

// The last row, left to right. One action for all of them: UiAppHost::UiApp keeps eight handlers a screen.
enum class Tile : uint8_t { Sleep, Rotate, AutoRotate, TouchLock, Refresh };
constexpr int MAX_TILES = 5;

// What the drawer shows. The labels are the caller's, already translated.
struct Model {
  uint8_t brightness = 60;
  uint8_t warmth = 50;
  bool lightOn = false;
  bool dark = false;
  bool hasWarmth = false;
  bool canRotate = false;  // the screen below shows a page that turns (Activity::canRotatePage)
  // Auto-Rotate is offered: that page follows the way the device is held (HalCapabilities::hasTiltSensor()).
  bool canAutoRotate = false;
  bool autoRotate = false;
  bool touchLocked = false;
  const char* brightnessLabel = nullptr;
  const char* warmthLabel = nullptr;
};

struct Metrics {
  // The theme header the activity draws over the top of the sheet once the pass is done (topPadding + headerHeight).
  int16_t headerBand = 0;
  // Between the sheet's sides and the controls.
  int16_t sideInset = 0;
  // Height of each [-][bar][+] band, and the side of every square button in it.
  int16_t controlHeight = 0;
  // Between those sides: the width a row of controls has.
  int16_t contentWidth = 0;
};

// `compact` is PanelMetrics::COMPACT, passed in rather than included so the host test can lay out every board.
//
// Elsewhere the kit's finger-sized band, minTouchSize + 12, and twice spaceLg a side. On the compact panel (Murphy:
// 240 px across at about 130 ppi, half the density of the X4 Pro and the T5S3) those made 56 px squares about 11 mm
// wide, and three of them with two 32 px margins left the brightness bar no width at all. There the band is the
// touch floor itself, which is still about 8.5 mm, and the margin is one spaceLg.
//
// The width is what the screen lays out in, the display less the edges the case covers (DeviceContext::safeRect()):
// with the whole display's, the plus ran into the light's switch on a page held sideways, where those edges are wider.
inline Metrics metricsFor(const fui::ThemeTokens& theme, const fui::DeviceContext& device, const int16_t headerBand,
                          const bool compact) {
  Metrics metrics;
  metrics.headerBand = headerBand;
  metrics.sideInset = static_cast<int16_t>(compact ? theme.spaceLg : theme.spaceLg * 2);
  metrics.controlHeight = static_cast<int16_t>(compact ? theme.minTouchSize : theme.minTouchSize + 12);
  metrics.contentWidth = static_cast<int16_t>(device.safeRect().width - 2 * metrics.sideInset);
  return metrics;
}

// Paper between a step button and its bar: they read as one control, and the black of a full bar still ends somewhere.
constexpr int16_t SEAM = 2;
// Between the ends of a bar and the text on it, and the least there is between the name and the value.
constexpr int16_t BAR_PADDING = 12;

// The bar's length: what the two step buttons leave, and the switch that closes the row where there is a warmth row.
inline int16_t barWidth(const fui::ThemeTokens& theme, const Model& model, const Metrics& metrics) {
  const int squares = model.hasWarmth ? 3 : 2;
  return static_cast<int16_t>(metrics.contentWidth - squares * metrics.controlHeight - 2 * SEAM -
                              (model.hasWarmth ? theme.spaceMd : 0));
}

// How the names and values are written: the largest text that fits on the bar, or the small one on a line above it.
// Decided once for both rows and with the widest value, so the two match and a drag never changes it.
struct Caption {
  fui::TextStyle style{};
  bool above = false;
};

inline Caption captionFor(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const Model& model,
                          const Metrics& metrics) {
  const int room = barWidth(theme, model, metrics) - 3 * BAR_PADDING;
  const auto fits = [&](const fui::TextStyle& style) {
    const auto width = [&](const char* text) {
      return text ? static_cast<int>(target.measureText(style.font, text, style).width) : 0;
    };
    const int brightness = width(model.brightnessLabel);
    const int warmth = model.hasWarmth ? width(model.warmthLabel) : 0;
    return (brightness > warmth ? brightness : warmth) + width("100%") <= room;
  };
  Caption caption;
  caption.style = theme.bodyText;
  caption.style.bold = true;
  if (fits(caption.style)) return caption;
  caption.style = theme.smallText;
  caption.style.bold = true;
  caption.above = !fits(caption.style);
  return caption;
}

// One row: the bar's band, and the line above it where the caption does not fit on the bar.
inline int16_t rowHeight(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const Caption& caption,
                         const Metrics& metrics) {
  const int line = caption.above ? target.lineHeight(caption.style.font) + theme.spaceMd : 0;
  return static_cast<int16_t>(line + metrics.controlHeight);
}

// The plates under the bars: the two switches where no warmth row takes them, and the tiles.
inline int switchPlates(const Model& model) { return model.hasWarmth ? 0 : 2; }
inline int tilePlates(const Model& model) {
  return MAX_TILES - (model.canRotate ? 0 : 1) - (model.canAutoRotate ? 0 : 1);
}

inline int16_t plateWidth(const fui::ThemeTokens& theme, const Metrics& metrics, const int count) {
  return static_cast<int16_t>((metrics.contentWidth - (count - 1) * theme.spaceMd) / count);
}

// One line for all of them, unless that leaves them narrower than the square buttons above (the Murphy upright, over a
// book).
inline bool platesShareLine(const fui::ThemeTokens& theme, const Model& model, const Metrics& metrics) {
  const int switches = switchPlates(model);
  return switches == 0 || plateWidth(theme, metrics, switches + tilePlates(model)) >= metrics.controlHeight;
}

// The height to hand Screen::sheet(): what build() takes, row by row, plus spaceLg of air and the grabber band.
inline int16_t sheetHeight(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const Model& model,
                           const Metrics& metrics) {
  const int16_t row = rowHeight(target, theme, captionFor(target, theme, model, metrics), metrics);
  int height = metrics.headerBand + theme.spaceLg;
  // build() leaves spaceMd after each row.
  height += (model.hasWarmth ? 2 : 1) * (row + theme.spaceMd);
  height += (platesShareLine(theme, model, metrics) ? 1 : 2) * (metrics.controlHeight + theme.spaceMd);
  height += theme.spaceLg;
  // Screen::sheet() takes the grabber band out of the height it is given (sheetContentRect), so it is added back
  // here. Read from a default SheetProps rather than restated, so the two cannot drift if the SDK retunes the pill.
  const fui::SheetProps chrome;
  height += chrome.grabberMargin + chrome.grabberHeight + chrome.grabberInset;
  return static_cast<int16_t>(height);
}

inline fui::BitmapRef lightIcon(const bool on) {
  return fui::bitmapFromIcon(on ? icon_lightbulb_filled_32 : icon_lightbulb_32);
}
inline fui::BitmapRef darkModeIcon(const bool on) {
  return fui::bitmapFromIcon(on ? icon_contrast_filled_32 : icon_contrast_32);
}

// A light gray plate without a border, black while pressed so that a tap is seen on a slow panel, and while what it
// switches is on (`on`) where its icon has no filled form to say so.
//
// The focused style is the resting one, not a gray of its own: FreeInkApp draws the pass that answers a tap with it
// (InteractionBuffer::setFlash), over the selected style, and no pass follows. In gray, a switch just turned on looked
// off until the drawer was opened again.
inline fui::StyleSet plateStyles(const Metrics& metrics, const uint8_t corners, const bool on) {
  fui::StyleSet styles;
  styles.explicitlySet = true;
  styles.active.radius = static_cast<uint8_t>(metrics.controlHeight / 5);
  styles.active.corners = corners;
  styles.normal = styles.active;
  styles.active.background = fui::Paint::solid(fui::Color::Black);
  styles.active.foreground = fui::Paint::solid(fui::Color::White);
  if (on) {
    styles.normal = styles.active;
  } else {
    styles.normal.background = fui::Paint::dither(fui::Color::LightGray);
  }
  styles.focused = styles.selected = styles.disabled = styles.normal;
  return styles;
}

template <typename ScreenT>
void plateButton(ScreenT& screen, const Metrics& metrics, const fui::Rect& rect, const fui::BitmapRef& icon,
                 const fui::ActionId action, const int16_t value = 0, const uint8_t corners = fui::CornersAll,
                 const bool on = false) {
  fui::ButtonProps button;
  button.styles = plateStyles(metrics, corners, on);
  button.inputMask = fui::InputTouch;
  button.icon = icon;
  button.action = action;
  button.value = value;
  screen.button(button, rect);
}

// What one plate of the lines under the bars shows and does.
struct Plate {
  fui::BitmapRef icon{};
  fui::ActionId action = fui::NO_ACTION;
  int16_t value = 0;
  bool on = false;
};

inline Plate tilePlate(const Tile tile, const bool on = false) {
  const auto plate = [tile, on](const freeink::Icon& icon) {
    return Plate{fui::bitmapFromIcon(icon), ACTION_TILE, static_cast<int16_t>(tile), on};
  };
  switch (tile) {
    case Tile::Sleep:
      return plate(icon_sleep_32);
    case Tile::Rotate:
      return plate(icon_rotate_page_32);
    case Tile::AutoRotate:
      return plate(icon_auto_rotate_32);
    case Tile::TouchLock:
      return plate(icon_touch_lock_32);
    case Tile::Refresh:
      return plate(icon_refresh_32);
  }
  return {};
}

// One line of `count` plates of the same width, the last one flush with the bars' right end.
template <typename ScreenT>
void buildPlates(ScreenT& screen, const Metrics& metrics, const Plate* plates, const int count) {
  const int16_t gap = screen.theme().spaceMd;
  const int16_t width = plateWidth(screen.theme(), metrics, count);
  const fui::Rect line = screen.takeTop(metrics.controlHeight, gap);
  for (int i = 0; i < count; ++i) {
    const int16_t x = static_cast<int16_t>(line.x + i * (width + gap));
    const int16_t w = i == count - 1 ? static_cast<int16_t>(line.right() - x) : width;
    plateButton(screen, metrics, fui::Rect{x, line.y, w, line.height}, plates[i].icon, plates[i].action,
                plates[i].value, fui::CornersAll, plates[i].on);
  }
}

// The black part of each bar, which build() leaves white with its text in ink: the caller inverts it on the frame once
// the pass is drawn (GfxRenderer::invertRect). That is what writes the text in two inks with the change at the black's
// edge, in the middle of a letter where it falls there; FreeInkUI cannot clip text on this renderer. Empty for a bar at
// 0% and for the warmth bar of a board without one.
struct FilledBars {
  fui::Rect brightness{};
  fui::Rect warmth{};
};

struct BarRow {
  const char* label = nullptr;
  uint8_t percent = 0;
  fui::ActionId slide = fui::NO_ACTION;
  fui::ActionId step = fui::NO_ACTION;
  // The switch that closes the row; none without an action.
  fui::ActionId toggle = fui::NO_ACTION;
  fui::BitmapRef toggleIcon{};
};

// Draws one row at the top of what is left of the sheet and returns the black part of its bar.
template <typename ScreenT>
fui::Rect buildRow(ScreenT& screen, const BarRow& row, const Caption& caption, const Metrics& metrics,
                   const int16_t width) {
  const fui::ThemeTokens& theme = screen.theme();
  fui::DrawTarget& target = screen.frame().target();
  const fui::Rect whole = screen.takeTop(rowHeight(target, theme, caption, metrics), theme.spaceMd);
  const int16_t side = metrics.controlHeight;
  const int16_t y = static_cast<int16_t>(whole.bottom() - side);

  const fui::Rect minus{whole.x, y, side, side};
  const fui::Rect bar{static_cast<int16_t>(minus.right() + SEAM), y, width, side};
  const fui::Rect plus{static_cast<int16_t>(bar.right() + SEAM), y, side, side};
  plateButton(screen, metrics, minus, fui::bitmapFromIcon(icon_minus_32), row.step, -1,
              fui::CornerTopLeft | fui::CornerBottomLeft);
  plateButton(screen, metrics, plus, fui::bitmapFromIcon(icon_plus_32), row.step, 1,
              fui::CornerTopRight | fui::CornerBottomRight);
  if (row.toggle != fui::NO_ACTION) {
    plateButton(screen, metrics, fui::Rect{static_cast<int16_t>(whole.right() - side), y, side, side}, row.toggleIcon,
                row.toggle);
  }

  const int percent = row.percent > 100 ? 100 : row.percent;
  const fui::Rect filled{bar.x, bar.y, static_cast<int16_t>(bar.width * percent / 100), bar.height};
  target.fill(fui::Rect{filled.right(), bar.y, static_cast<int16_t>(bar.width - filled.width), bar.height},
              fui::Paint::dither(fui::Color::LightGray));
  if (!filled.empty()) target.fill(filled, fui::Paint::solid(fui::Color::White));
  screen.frame().hit(bar, row.slide, 0, fui::InputTouch | fui::InputDrag);

  const fui::Rect text = caption.above ? fui::Rect{whole.x, whole.y, whole.width, target.lineHeight(caption.style.font)}
                                       : bar.inset(fui::Insets{0, BAR_PADDING, 0, BAR_PADDING});
  char value[8];
  snprintf(value, sizeof(value), "%d%%", percent);
  fui::TextStyle style = caption.style;
  if (row.label) {
    // The name ends where the widest value begins: above the bar nothing has checked that both fit, and a name too long
    // is cut rather than written into the value.
    const int16_t widest = static_cast<int16_t>(target.measureText(style.font, "100%", style).width + BAR_PADDING);
    target.text(text.inset(fui::Insets{0, widest, 0, 0}), row.label, style);
  }
  style.align = fui::TextAlign::Right;
  target.text(text, value, style);
  return filled;
}

template <typename ScreenT>
[[nodiscard]] FilledBars build(ScreenT& screen, const Model& model, const Metrics& metrics, const int16_t height) {
  const fui::ThemeTokens& theme = screen.theme();

  fui::SheetProps chrome;
  chrome.anchor = fui::SheetEdge::Top;
  // The customary way to close a drawer. Registered by the component over the screen below the sheet, so nothing
  // here has to hit-test the page.
  chrome.dismissAction = ACTION_DISMISS;
  screen.sheet(chrome, height);

  screen.insetContent(fui::Insets{0, metrics.sideInset, 0, metrics.sideInset});
  screen.spacer(static_cast<int16_t>(metrics.headerBand + theme.spaceLg));

  const Caption caption = captionFor(screen.frame().target(), theme, model, metrics);
  const int16_t width = barWidth(theme, model, metrics);
  FilledBars filled;

  BarRow light;
  light.label = model.brightnessLabel;
  light.percent = model.brightness;
  light.slide = ACTION_BRIGHTNESS;
  light.step = ACTION_BRIGHTNESS_STEP;
  if (model.hasWarmth) {
    light.toggle = ACTION_LIGHT;
    light.toggleIcon = lightIcon(model.lightOn);
  }
  filled.brightness = buildRow(screen, light, caption, metrics, width);

  if (model.hasWarmth) {
    BarRow warm;
    warm.label = model.warmthLabel;
    warm.percent = model.warmth;
    warm.slide = ACTION_WARMTH;
    warm.step = ACTION_WARMTH_STEP;
    warm.toggle = ACTION_DARK_MODE;
    warm.toggleIcon = darkModeIcon(model.dark);
    filled.warmth = buildRow(screen, warm, caption, metrics, width);
  }

  Plate plates[2 + MAX_TILES];
  int count = 0;
  if (!model.hasWarmth) {
    plates[count++] = Plate{lightIcon(model.lightOn), ACTION_LIGHT};
    plates[count++] = Plate{darkModeIcon(model.dark), ACTION_DARK_MODE};
    if (!platesShareLine(theme, model, metrics)) {
      buildPlates(screen, metrics, plates, count);
      count = 0;
    }
  }
  plates[count++] = tilePlate(Tile::Sleep);
  if (model.canRotate) plates[count++] = tilePlate(Tile::Rotate);
  if (model.canAutoRotate) plates[count++] = tilePlate(Tile::AutoRotate, model.autoRotate);
  plates[count++] = tilePlate(Tile::TouchLock, model.touchLocked);
  plates[count++] = tilePlate(Tile::Refresh);
  buildPlates(screen, metrics, plates, count);
  return filled;
}

}  // namespace LightDrawerLayout
