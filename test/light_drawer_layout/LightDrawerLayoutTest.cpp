// The light drawer (FrontlightPanelActivity) laid out by LightDrawerLayout at every lit board's portrait size, with
// the theme tokens and Lyra header band each has at both UI font sizes.
//
// What it holds: the sheet is as tall as what build() takes; every control lies on the sheet; each bar is at least two
// buttons wide (on the Murphy the brightness slider had no width at all, the band being three 56 px squares) and black
// up to its level; its name and value never run into each other, on the bar or above it; and the light and Dark Mode
// switches are both there, one each, big enough for their icons, in the slider rows with a warmth channel and on a line
// of their own without one.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "activities/util/LightDrawerLayout.h"

namespace fui = freeink::ui;
namespace ld = LightDrawerLayout;

namespace {

// Line heights are all the layout reads from the faces.
class LineTarget final : public fui::DrawTarget {
 public:
  LineTarget(int16_t small, int16_t body, int16_t title) : lines{small, body, title} {}
  fui::Size measureText(const fui::FontId font, const char* text, fui::TextStyle) const override {
    return fui::Size{static_cast<int16_t>(std::strlen(text) * lineHeight(font) / 2), lineHeight(font)};
  }
  int16_t lineHeight(const fui::FontId font) const override { return lines[font < 3 ? font : 1]; }
  void fill(const fui::Rect rect, const fui::Paint paint, uint8_t, uint8_t) override {
    if (paint.kind == fui::PaintKind::Solid && paint.color == fui::Color::Black) black.push_back(rect);
  }
  void stroke(fui::Rect, fui::Paint, uint8_t, uint8_t, uint8_t) override {}
  void line(fui::Point, fui::Point, uint8_t, fui::Paint) override {}
  void triangle(fui::Point, fui::Point, fui::Point, fui::Paint) override {}
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    // Cut to its rectangle, as the renderer's target cuts it.
    const int16_t width = std::min(measureText(style.font, text, style).width, rect.width);
    const int16_t x = style.align == fui::TextAlign::Right ? static_cast<int16_t>(rect.right() - width) : rect.x;
    texts.push_back(Text{text, fui::Rect{x, rect.y, width, rect.height}, rect});
  }
  void bitmap(fui::Rect, fui::BitmapRef, fui::BitmapMode, fui::Paint, fui::Rotation) override {}

  struct Text {
    std::string text;
    fui::Rect ink;   // where it is drawn
    fui::Rect room;  // where it may be
  };
  std::vector<Text> texts;
  std::vector<fui::Rect> black;  // filled black

 private:
  int16_t lines[3];
};

struct Board {
  const char* name;
  int16_t width;
  int16_t height;
  bool compact;  // PanelMetrics::COMPACT on that build
  bool warmth;   // Frontlight.hasColorTemperature()
  // UiFontLadder::STEPS for that build and step: SMALL_FONT_ID, UI_10_FONT_ID, UI_12_FONT_ID line heights.
  int16_t small;
  int16_t body;
  int16_t title;
  // Lyra's topPadding + headerHeight (forPanel() caps it on the compact panel; UiFontLadder::applyTo grows it by the
  // title and small growth on the Large step).
  int16_t headerBand;
  bool motion = false;  // HalCapabilities::hasTiltSensor()
};

constexpr Board BOARDS[] = {
    {"Murphy", 240, 416, true, false, 17, 20, 25, 5 + 52},
    {"Murphy Large", 240, 416, true, false, 23, 25, 30, 5 + 52 + 11},
    {"X4 Pro", 480, 800, false, true, 23, 25, 30, 5 + 84},
    {"X4 Pro Large", 480, 800, false, true, 25, 30, 35, 5 + 84 + 7},
    // A book held sideways: the drawer opens in its orientation.
    {"Murphy sideways", 416, 240, true, false, 17, 20, 25, 5 + 52},
    {"Murphy sideways Large", 416, 240, true, false, 23, 25, 30, 5 + 52 + 11},
    {"X4 Pro sideways", 800, 480, false, true, 23, 25, 30, 5 + 84},
    {"Picco", 480, 800, false, true, 23, 25, 30, 5 + 84, true},
    {"Picco Large", 480, 800, false, true, 25, 30, 35, 5 + 84 + 7, true},
    {"Picco sideways", 800, 480, false, true, 23, 25, 30, 5 + 84, true},
    {"T5S3", 540, 960, false, false, 23, 25, 30, 5 + 84},
    {"T5S3 Large", 540, 960, false, false, 25, 30, 35, 5 + 84 + 7},
};

// BoardConfig::ViewableInsets' defaults, which the lit boards have, turned as GfxRenderer::getOrientedViewableTRBL()
// turns them for a page held sideways. `padding` is the reader's own on top
// (CrossPointSettings::getEdgeMarginPadding()).
constexpr int16_t EDGE_PADDINGS[] = {0, 5, 10};
fui::Insets edgesOf(const Board& board, const int16_t padding = 0) {
  const auto edge = [&](const int px) { return static_cast<int16_t>(px + padding); };
  return board.width > board.height ? fui::Insets{edge(3), edge(9), edge(3), edge(3)}
                                    : fui::Insets{edge(9), edge(3), edge(3), edge(3)};
}

struct Laid {
  fui::Insets edges;
  ld::Metrics metrics;
  int16_t sheetHeight = 0;
  int16_t contentBottom = 0;  // where the sheet's grabber band starts
  int16_t leftOver = 0;       // body height Screen had left after build()
  std::vector<fui::Interaction> hits;
  std::vector<LineTarget::Text> texts;
  std::vector<fui::Rect> black;
  ld::FilledBars filled;
  bool captionAbove = false;
  bool overflowed = false;
};

ld::Model modelFor(const Board& board) {
  ld::Model model;
  model.hasWarmth = board.warmth;
  model.canRotate = true;
  model.canAutoRotate = board.motion;
  model.brightnessLabel = "Brightness";
  model.warmthLabel = "Warmth";
  return model;
}

// `tapped`: the tile whose tap this pass answers, which FreeInkApp marks for it (InteractionBuffer::setFlash).
Laid layOut(const Board& board, const ld::Model& model, const int16_t padding = 0,
            const std::optional<ld::Tile> tapped = std::nullopt) {
  LineTarget target(board.small, board.body, board.title);
  // uiThemeTokens(): the SDK's tokens for the UI_10 line height.
  const fui::ThemeTokens tokens = fui::themeTokensForLineHeight(board.body);
  fui::DeviceContext device;
  device.width = board.width;
  device.height = board.height;
  device.hasTouch = true;
  device.safeArea = edgesOf(board, padding);
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<24> interactions;  // UiAppHost::UiApp's interaction cap
  if (tapped) interactions.setFlash(ld::ACTION_TILE, static_cast<int16_t>(*tapped));
  fui::Frame<24> frame(target, device, input, interactions);
  fui::Screen<24> screen(frame, tokens);

  Laid laid;
  laid.edges = device.safeArea;
  laid.metrics = ld::metricsFor(tokens, device, board.headerBand, board.compact);
  laid.sheetHeight = ld::sheetHeight(target, tokens, model, laid.metrics);
  laid.captionAbove = ld::captionFor(target, tokens, model, laid.metrics).above;
  laid.filled = ld::build(screen, model, laid.metrics, laid.sheetHeight);
  laid.texts = target.texts;
  laid.black = target.black;
  laid.leftOver = screen.body().height;
  const fui::SheetProps chrome;
  laid.contentBottom = static_cast<int16_t>(device.safeArea.top + laid.sheetHeight - chrome.grabberMargin -
                                            chrome.grabberHeight - chrome.grabberInset);
  laid.hits.assign(interactions.data(), interactions.data() + interactions.count());
  laid.overflowed = interactions.overflowed();
  return laid;
}

Laid layOut(const Board& board) { return layOut(board, modelFor(board)); }

std::vector<fui::Interaction> hitsFor(const Laid& laid, const fui::ActionId action) {
  std::vector<fui::Interaction> found;
  for (const auto& hit : laid.hits) {
    if (hit.action == action) found.push_back(hit);
  }
  return found;
}

bool isBlack(const Laid& laid, const fui::Rect& plate) {
  return std::any_of(laid.black.begin(), laid.black.end(), [&](const fui::Rect& rect) {
    return rect.x == plate.x && rect.y == plate.y && rect.width == plate.width;
  });
}

}  // namespace

TEST(LightDrawerLayout, SheetIsAsTallAsWhatBuildTakes) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const Laid laid = layOut(board);
    // sheetHeight() reserves spaceLg of air under the last row; anything else means the two disagree.
    EXPECT_EQ(laid.leftOver, fui::themeTokensForLineHeight(board.body).spaceLg);
    EXPECT_LT(laid.edges.top + laid.sheetHeight, board.height);
  }
}

TEST(LightDrawerLayout, EveryControlIsOnTheSheet) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const Laid laid = layOut(board);
    EXPECT_FALSE(laid.overflowed);
    for (const auto& hit : laid.hits) {
      if (hit.action == ld::ACTION_DISMISS) continue;  // the page below the sheet
      SCOPED_TRACE(hit.action);
      EXPECT_GE(hit.rect.x, laid.edges.left + laid.metrics.sideInset);
      EXPECT_LE(hit.rect.right(), board.width - laid.edges.right - laid.metrics.sideInset);
      EXPECT_GE(hit.rect.y, laid.metrics.headerBand);
      EXPECT_LE(hit.rect.bottom(), laid.contentBottom);
    }
  }
}

TEST(LightDrawerLayout, NoControlTouchesItsNeighbour) {
  for (const Board& board : BOARDS) {
    for (const int16_t padding : EDGE_PADDINGS) {
      SCOPED_TRACE(std::string(board.name) + ", padding " + std::to_string(padding));
      const Laid laid = layOut(board, modelFor(board), padding);
      std::vector<fui::Interaction> controls;
      for (const auto& hit : laid.hits) {
        if (hit.action != ld::ACTION_DISMISS) controls.push_back(hit);
      }
      for (size_t i = 0; i < controls.size(); ++i) {
        for (size_t j = i + 1; j < controls.size(); ++j) {
          const fui::Rect& a = controls[i].rect;
          const fui::Rect& b = controls[j].rect;
          SCOPED_TRACE("actions " + std::to_string(controls[i].action) + " and " + std::to_string(controls[j].action));
          EXPECT_TRUE(a.right() + ld::SEAM <= b.x || b.right() + ld::SEAM <= a.x || a.bottom() + ld::SEAM <= b.y ||
                      b.bottom() + ld::SEAM <= a.y);
        }
      }
      if (!board.warmth) continue;
      // The switch that closes a slider row stands clear of the step button before it, as the plates below do.
      const auto steps = hitsFor(laid, ld::ACTION_BRIGHTNESS_STEP);
      ASSERT_EQ(steps.size(), 2u);
      EXPECT_EQ(hitsFor(laid, ld::ACTION_LIGHT)[0].rect.x - std::max(steps[0].rect.right(), steps[1].rect.right()),
                fui::themeTokensForLineHeight(board.body).spaceMd);
    }
  }
}

TEST(LightDrawerLayout, EveryLevelKeepsItsBar) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const Laid laid = layOut(board);
    const auto brightness = hitsFor(laid, ld::ACTION_BRIGHTNESS);
    ASSERT_EQ(brightness.size(), 1u);
    EXPECT_GE(brightness[0].rect.width, 2 * laid.metrics.controlHeight);
    const auto warmth = hitsFor(laid, ld::ACTION_WARMTH);
    ASSERT_EQ(warmth.size(), board.warmth ? 1u : 0u);
    if (board.warmth) {
      EXPECT_GE(warmth[0].rect.width, 2 * laid.metrics.controlHeight);
    }
  }
}

TEST(LightDrawerLayout, BothSwitchesAreThereAndFitTheirIcons) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const Laid laid = layOut(board);
    const auto light = hitsFor(laid, ld::ACTION_LIGHT);
    const auto dark = hitsFor(laid, ld::ACTION_DARK_MODE);
    ASSERT_EQ(light.size(), 1u);
    ASSERT_EQ(dark.size(), 1u);
    for (const auto& hit : {light[0], dark[0]}) {
      // ButtonProps::padding is {2, 4, 2, 4}; the icons are 32 px.
      EXPECT_GE(hit.rect.height - 4, 32);
      EXPECT_GE(hit.rect.width - 8, 32);
    }
    const fui::Rect& a = light[0].rect;
    const fui::Rect& b = dark[0].rect;
    EXPECT_TRUE(a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y);

    const fui::Rect bar = hitsFor(laid, ld::ACTION_BRIGHTNESS)[0].rect;
    if (board.warmth) {
      // Each closes a slider row: the bulb the brightness row, the contrast disc the warmth row.
      const fui::Rect warmth = hitsFor(laid, ld::ACTION_WARMTH)[0].rect;
      EXPECT_EQ(light[0].rect.y, bar.y);
      EXPECT_EQ(dark[0].rect.y, warmth.y);
      EXPECT_GT(light[0].rect.x, bar.right());
      EXPECT_GT(dark[0].rect.x, warmth.right());
    } else {
      // A line of their own under the brightness row, side by side.
      EXPECT_GT(light[0].rect.y, bar.bottom());
      EXPECT_EQ(light[0].rect.y, dark[0].rect.y);
      EXPECT_LT(light[0].rect.x, dark[0].rect.x);
    }
  }
}

TEST(LightDrawerLayout, CompactPanelUsesTheTouchFloor) {
  const fui::ThemeTokens tokens = fui::themeTokensForLineHeight(20);
  const fui::DeviceContext device;
  EXPECT_EQ(ld::metricsFor(tokens, device, 57, true).controlHeight, tokens.minTouchSize);
  EXPECT_EQ(ld::metricsFor(tokens, device, 89, false).controlHeight, tokens.minTouchSize + 12);
}

TEST(LightDrawerLayout, TheTilesFillTheLastLine) {
  for (const Board& board : BOARDS) {
    for (const bool canRotate : {true, false}) {
      SCOPED_TRACE(std::string(board.name) + (canRotate ? " in a book" : " elsewhere"));
      ld::Model model = modelFor(board);
      model.canRotate = canRotate;
      model.canAutoRotate = canRotate && board.motion;
      const Laid laid = layOut(board, model);
      const auto tiles = hitsFor(laid, ld::ACTION_TILE);
      std::vector<ld::Tile> want{ld::Tile::Sleep};
      if (canRotate) want.push_back(ld::Tile::Rotate);
      if (canRotate && board.motion) want.push_back(ld::Tile::AutoRotate);
      want.push_back(ld::Tile::TouchLock);
      want.push_back(ld::Tile::Refresh);
      ASSERT_EQ(tiles.size(), want.size());
      for (size_t i = 0; i < tiles.size(); ++i) {
        EXPECT_EQ(static_cast<ld::Tile>(tiles[i].value), want[i]);
        EXPECT_GE(tiles[i].rect.width, laid.metrics.controlHeight);
        EXPECT_EQ(tiles[i].rect.y, tiles[0].rect.y);
        if (i > 0) {
          EXPECT_GT(tiles[i].rect.x, tiles[i - 1].rect.right());
        }
      }
      EXPECT_EQ(tiles.back().rect.right(), board.width - laid.edges.right - laid.metrics.sideInset);
      // Under the bars; beside the two switches where the line has the room, and under them where it has not.
      const bool shares = !board.warmth && hitsFor(laid, ld::ACTION_LIGHT)[0].rect.y == tiles[0].rect.y;
      // Upright, the Murphy has the room for four plates on a line, not for five.
      EXPECT_EQ(shares, !board.warmth && board.width > 240);
      EXPECT_GT(tiles[0].rect.y, hitsFor(laid, ld::ACTION_BRIGHTNESS)[0].rect.bottom());
    }
  }
}

TEST(LightDrawerLayout, ATileIsBlackOnlyWhileWhatItSwitchesIsOn) {
  for (const Board& board : BOARDS) {
    for (const bool locked : {false, true}) {
      for (const bool autoRotate : {false, true}) {
        // The pass that answers a tap shows the new state too: Auto-Rotate switched back on stayed gray until the
        // drawer was opened again (Picco, 2026-12-30).
        for (const std::optional<ld::Tile> tapped : {std::optional<ld::Tile>{}, std::optional{ld::Tile::AutoRotate}}) {
          SCOPED_TRACE(std::string(board.name) + (locked ? " locked" : "") + (autoRotate ? " auto-rotating" : "") +
                       (tapped ? " just tapped" : ""));
          ld::Model model = modelFor(board);
          model.touchLocked = locked;
          model.autoRotate = autoRotate;
          const Laid laid = layOut(board, model, 0, tapped);
          for (const auto& tile : hitsFor(laid, ld::ACTION_TILE)) {
            const auto what = static_cast<ld::Tile>(tile.value);
            EXPECT_EQ(isBlack(laid, tile.rect),
                      (locked && what == ld::Tile::TouchLock) || (autoRotate && what == ld::Tile::AutoRotate));
          }
        }
      }
    }
  }
}

TEST(LightDrawerLayout, TheBarIsBlackUpToItsLevel) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    ld::Model model = modelFor(board);
    for (const uint8_t percent : {0, 1, 50, 100}) {
      SCOPED_TRACE(static_cast<int>(percent));
      model.brightness = percent;
      model.warmth = percent;
      const Laid laid = layOut(board, model);
      const auto check = [&](const fui::Rect& filled, const fui::Rect& bar) {
        EXPECT_EQ(filled.x, bar.x);
        EXPECT_EQ(filled.y, bar.y);
        EXPECT_EQ(filled.height, bar.height);
        EXPECT_EQ(filled.width, bar.width * percent / 100);
      };
      check(laid.filled.brightness, hitsFor(laid, ld::ACTION_BRIGHTNESS)[0].rect);
      if (board.warmth) {
        check(laid.filled.warmth, hitsFor(laid, ld::ACTION_WARMTH)[0].rect);
      } else {
        EXPECT_TRUE(laid.filled.warmth.empty());
      }
      // Each step reaches the panel: the lowest brightness is 1%, and it has to show.
      EXPECT_EQ(laid.filled.brightness.empty(), percent == 0);
    }
  }
}

TEST(LightDrawerLayout, NameAndValueStayApart) {
  // The longest names among the translations, and a value as wide as it gets.
  for (const char* name : {"Brightness", "Luminozitate", "Sz\u00ednmelegs\u00e9g"}) {
    SCOPED_TRACE(name);
    for (const Board& board : BOARDS) {
      SCOPED_TRACE(board.name);
      ld::Model model = modelFor(board);
      model.brightnessLabel = name;
      model.brightness = 100;
      model.warmth = 100;
      const Laid laid = layOut(board, model);
      ASSERT_EQ(laid.texts.size(), board.warmth ? 4u : 2u);
      for (size_t i = 0; i < laid.texts.size(); i += 2) {
        const auto& label = laid.texts[i];
        const auto& value = laid.texts[i + 1];
        EXPECT_EQ(value.text, "100%");
        EXPECT_GE(label.ink.x, label.room.x);
        EXPECT_LE(label.ink.right() + ld::BAR_PADDING, value.ink.x);
        EXPECT_LE(value.ink.right(), value.room.right());
        // On the bar, or clear above it.
        const fui::Rect bar = hitsFor(laid, i == 0 ? ld::ACTION_BRIGHTNESS : ld::ACTION_WARMTH)[0].rect;
        if (laid.captionAbove) {
          EXPECT_LE(label.room.bottom(), bar.y);
        } else {
          EXPECT_GE(label.ink.x, bar.x + ld::BAR_PADDING);
          EXPECT_LE(value.ink.right(), bar.right() - ld::BAR_PADDING);
        }
      }
    }
  }
}

TEST(LightDrawerLayout, TheCaptionStandsAboveOnlyWhereTheBarIsTooShort) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    EXPECT_EQ(layOut(board).captionAbove, board.width == 240);
  }
}

TEST(LightDrawerLayout, TheLevelDoesNotMoveTheCaption) {
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    ld::Model low = modelFor(board);
    low.brightness = 1;
    low.warmth = 0;
    ld::Model high = low;
    high.brightness = 100;
    high.warmth = 100;
    EXPECT_EQ(layOut(board, low).sheetHeight, layOut(board, high).sheetHeight);
    EXPECT_EQ(layOut(board, low).texts[0].ink.width, layOut(board, high).texts[0].ink.width);
  }
}
