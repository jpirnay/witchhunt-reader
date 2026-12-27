#include "SleepBookDetails.h"

#include <GfxRenderer.h>

#include "fontIds.h"

namespace SleepBookDetails {
namespace {

constexpr int kLineSpacing = 3;
constexpr int kSectionSpacing = 10;
constexpr int kSideMargin = 10;

// The last line. The chapter's name gives way before the pages behind it, and the whole stays within `width`.
std::string fittedProgress(const GfxRenderer& renderer, const BookOverlayInfo& info, const int width) {
  if (info.chapterName.empty()) return renderer.truncatedText(UI_10_FONT_ID, info.progressText.c_str(), width);
  const int room = width - renderer.getTextWidth(UI_10_FONT_ID, info.progressSuffix.c_str());
  if (room <= 0) return renderer.truncatedText(UI_10_FONT_ID, info.progressSuffix.c_str(), width);
  return renderer.truncatedText(UI_10_FONT_ID, info.chapterName.c_str(), room) + info.progressSuffix;
}

Band bandFor(const GfxRenderer& renderer, const BookOverlayInfo& info, const Colour colour) {
  // The progress is what the band is for: a book without one gets none.
  if (colour == Colour::Off || info.progressText.empty()) return {};
  const int titleHeight = renderer.getLineHeight(SERIF_12_FONT_ID);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  int height = titleHeight / 3 + lineHeight + lineHeight * 2 / 3;
  if (!info.title.empty()) height += titleHeight + (info.author.empty() ? kSectionSpacing : kLineSpacing);
  if (!info.author.empty()) height += lineHeight + kSectionSpacing;
  return {renderer.getScreenHeight() - height, height};
}

void drawTexts(const GfxRenderer& renderer, const BookOverlayInfo& info, const Band& band, const bool black) {
  const int titleHeight = renderer.getLineHeight(SERIF_12_FONT_ID);
  const int width = renderer.getScreenWidth() - 2 * kSideMargin;
  int y = band.y + titleHeight / 3;
  if (!info.title.empty()) {
    const std::string title = renderer.truncatedText(SERIF_12_FONT_ID, info.title.c_str(), width, EpdFontFamily::BOLD);
    renderer.drawCenteredText(SERIF_12_FONT_ID, y, title.c_str(), black, EpdFontFamily::BOLD);
    y += titleHeight + (info.author.empty() ? kSectionSpacing : kLineSpacing);
  }
  if (!info.author.empty()) {
    const std::string author = renderer.truncatedText(UI_10_FONT_ID, info.author.c_str(), width);
    renderer.drawCenteredText(UI_10_FONT_ID, y, author.c_str(), black);
    y += renderer.getLineHeight(UI_10_FONT_ID) + kSectionSpacing;
  }
  renderer.drawCenteredText(UI_10_FONT_ID, y, fittedProgress(renderer, info, width).c_str(), black);
}

}  // namespace

Band draw(const GfxRenderer& renderer, const BookOverlayInfo& info, const Colour colour) {
  const Band band = bandFor(renderer, info, colour);
  if (band.height == 0) return band;
  const int width = renderer.getScreenWidth();
  renderer.fillRect(0, band.y, width, band.height, colour == Colour::Black);
  // On the white ground: the light gray's rows without a dark pixel are skipped, and the picture stayed in them.
  if (colour == Colour::Gray) renderer.fillRectDither(0, band.y, width, band.height, Color::LightGray);
  drawTexts(renderer, info, band, colour != Colour::Black);
  return band;
}

void drawOnCorrectingPlane(const GfxRenderer& renderer, const BookOverlayInfo& info, const Colour colour) {
  const Band band = bandFor(renderer, info, colour);
  if (band.height == 0) return;
  renderer.fillRect(0, band.y, renderer.getScreenWidth(), band.height, true);  // black: every bit clear
  // White text is in the black-and-white frame already, and a plane's grays are corrections of black.
  if (colour != Colour::Black) drawTexts(renderer, info, band, true);
}

}  // namespace SleepBookDetails
