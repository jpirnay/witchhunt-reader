// Cover for ServerScreenLayout: File Transfer's running screens keep clear of the header above and the key hints
// below, whatever the theme, the UI font step and the panel's height. On the EEGO A4 (768 px) the Exit button of the
// screen with the QR code was drawn into the hints.
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "UiFontScale.h"
#include "components/ServerScreenLayout.h"
#include "components/themes/BaseTheme.h"
#include "components/themes/lyra/LyraCarouselTheme.h"
#include "components/themes/lyra/LyraTheme.h"
#include "components/themes/lyra/LyraTilesTheme.h"

namespace {

namespace layout = ServerScreenLayout;

struct Case {
  std::string name;
  layout::Input in;
};

// Portrait heights of the full-size panels: EEGO A4, X3, the 800 px ones, T5S3.
constexpr int kPanelHeights[] = {768, 792, 800, 960};

layout::Input inputFor(const ThemeMetrics& theme, const size_t step, const int panelHeight, const bool touch) {
  ThemeMetrics m = theme;
  UiFontLadder::applyTo(m, UiFontLadder::growthAt(static_cast<uint8_t>(step)));
  const UiFontLadder::Step& fonts = UiFontLadder::STEPS[step];
  layout::Input in;
  in.top = layout::contentTop(m);
  in.bottom = panelHeight - m.buttonHintsHeight;
  in.bodyLine = fonts.body;
  in.smallLine = fonts.small;
  in.exitHeight = touch ? m.menuRowHeight : 0;
  in.spacing = m.verticalSpacing;
  return in;
}

std::vector<Case> allCases(const bool touch) {
  const std::pair<const char*, ThemeMetrics> themes[] = {
      {"Classic", BaseMetrics::values},
      {"Lyra", LyraMetrics::values},
      {"LyraTiles", LyraTilesMetrics::values},
      {"LyraCarousel", LyraCarouselMetrics::values},
  };
  std::vector<Case> out;
  for (const auto& [name, metrics] : themes) {
    for (size_t step = 0; step < UiFontLadder::STEP_COUNT; step++) {
      for (const int height : kPanelHeights) {
        out.push_back({std::string(name) + " step " + std::to_string(step) + " height " + std::to_string(height),
                       inputFor(metrics, step, height, touch)});
      }
    }
  }
  return out;
}

TEST(ServerScreenLayout, TheStationScreensExitButtonStaysClearOfTheHints) {
  for (const Case& c : allCases(true)) {
    SCOPED_TRACE(c.name);
    const layout::Station s = layout::station(c.in);
    EXPECT_GT(s.hintY, c.in.top);
    EXPECT_GT(s.codeY, s.hintY + 2 * c.in.bodyLine);
    EXPECT_GT(s.urlY, s.codeY + layout::kQrSize);
    EXPECT_GT(s.signalY, s.hostnameY + c.in.smallLine);
    EXPECT_GT(s.exitY, s.signalLabelY + c.in.smallLine);
    EXPECT_LT(s.exitY + c.in.exitHeight, c.in.bottom);
  }
}

TEST(ServerScreenLayout, TheHotspotScreensExitButtonStaysClearOfTheHints) {
  for (const Case& c : allCases(true)) {
    SCOPED_TRACE(c.name);
    const layout::Hotspot h = layout::hotspot(c.in);
    EXPECT_GT(h.joinHintY, c.in.top);
    EXPECT_GT(h.joinCodeY, h.joinHintY + c.in.bodyLine);
    EXPECT_GT(h.openHintY, h.joinCodeY + layout::kQrSize);
    EXPECT_GT(h.openCodeY, h.openHintY + c.in.bodyLine);
    EXPECT_GT(h.exitY, h.openCodeY + layout::kQrSize);
    EXPECT_LT(h.exitY + c.in.exitHeight, c.in.bottom);
  }
}

TEST(ServerScreenLayout, WithoutAnExitButtonTheCodesStayOnTheContent) {
  for (const Case& c : allCases(false)) {
    SCOPED_TRACE(c.name);
    const layout::Station s = layout::station(c.in);
    EXPECT_LE(s.signalLabelY + c.in.smallLine, c.in.bottom);
    EXPECT_LE(layout::hotspot(c.in).openCodeY + layout::kQrSize, c.in.bottom);
  }
}

// The X4 and X3 have the room and no button: every line where it was before the gaps could give way.
TEST(ServerScreenLayout, AnX4KeepsItsFullSpacing) {
  const layout::Input in = inputFor(LyraMetrics::values, 0, 800, false);
  const int two = in.spacing * 2;
  const layout::Station s = layout::station(in);
  EXPECT_EQ(s.hintY, in.top + 2 * two);
  EXPECT_EQ(s.codeY, s.hintY + 2 * in.bodyLine + two);
  EXPECT_EQ(s.urlY, s.codeY + layout::kQrSize + two);
  EXPECT_EQ(s.signalY, s.hostnameY + in.bodyLine + two);

  const layout::Hotspot h = layout::hotspot(in);
  EXPECT_EQ(h.joinHintY, in.top + two);
  EXPECT_EQ(h.openHintY, h.joinCodeY + layout::kQrSize + two);
  EXPECT_EQ(h.openCodeY, h.openHintY + in.bodyLine + two);
}

}  // namespace
