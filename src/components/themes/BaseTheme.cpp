#include "BaseTheme.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "I18n.h"
#include "RecentBooksStore.h"
#include "SerialTestApi.h"
#include "UiFontScale.h"
#include "components/BookProgressPresentation.h"
#include "components/UITheme.h"
#include "components/themes/ButtonHintLayout.h"
#include "components/themes/CardTextFit.h"
#include "components/themes/HeaderLayout.h"
#include "components/themes/ListTouchBand.h"
#include "components/themes/PopupLayout.h"
#include "components/themes/TapTargets.h"
#include "fontIds.h"

// Internal constants
namespace {
constexpr int homeMenuMargin = 20;
constexpr int homeMarginTop = 30;

// Helper: draw battery icon at given position
void drawBatteryIcon(const GfxRenderer& renderer, int x, int y, int battWidth, int rectHeight, uint16_t percentage) {
  // Draw battery outline (shared code)
  BaseTheme::drawBatteryOutline(renderer, x, y, battWidth, rectHeight);

  const bool charging = powerManager.isExternalPowerPresent();

  // The +1 is to round up, so that we always fill at least one pixel
  const int maxFillWidth = battWidth - 5;
  const int fillHeight = rectHeight - 4;
  if (maxFillWidth <= 0 || fillHeight <= 0) {
    return;
  }
  int filledWidth = percentage * maxFillWidth / 100 + 1;
  if (filledWidth > maxFillWidth) {
    filledWidth = maxFillWidth;
  }

  // When charging, ensure minimum fill so lightning bolt is fully visible
  constexpr int minFillForBolt = 8;
  if (charging && filledWidth < minFillForBolt) {
    filledWidth = std::min(minFillForBolt, maxFillWidth);
  }

  renderer.fillRect(x + 2, y + 2, filledWidth, fillHeight);

  // Draw lightning bolt when charging (white/inverted on black fill for visibility)
  if (charging) {
    BaseTheme::drawBatteryLightningBolt(renderer, x + 4, y + 2);
  }
}

int progressBarPixelHeight(const uint8_t progressBar, const uint8_t thickness, const ThemeMetrics& metrics) {
  const int reservedHeight = UITheme::getProgressBarHeight(progressBar, thickness);
  return std::max(0, reservedHeight - metrics.progressBarMarginTop);
}

int statusBarProgressPercent(const uint8_t progressBar, const ProgressPpb bookProgress, const int currentPage,
                             const int pageCount) {
  if (progressBar == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS) {
    return bookProgress.percentHalfUp();  // as lround() rounded the float percent
  }
  return ProgressPpb::of(currentPage, pageCount).percentFloor();
}

constexpr int SYNC_INDICATOR_SIZE = 12;

void drawSyncIndicator(const GfxRenderer& renderer, const int x, const int y, const SyncIndicator indicator) {
  const int r = SYNC_INDICATOR_SIZE / 2;
  const int cx = x + r;
  const int cy = y + r;
  switch (indicator) {
    case SyncIndicator::None:
      return;
    case SyncIndicator::Active:
      renderer.drawArc(r, cx, cy, 1, -1, 2, true);
      renderer.drawArc(r, cx, cy, -1, 1, 2, true);
      renderer.fillRect(cx + r - 3, cy - 1, 4, 3, true);
      renderer.fillRect(cx - r, cy - 1, 4, 3, true);
      return;
    case SyncIndicator::Failed:
      renderer.drawArc(r, cx, cy, 1, -1, 1, true);
      renderer.drawArc(r, cx, cy, -1, -1, 1, true);
      renderer.drawArc(r, cx, cy, 1, 1, 1, true);
      renderer.drawArc(r, cx, cy, -1, 1, 1, true);
      renderer.fillRect(cx - 1, cy - 4, 2, 5, true);
      renderer.fillRect(cx - 1, cy + 2, 2, 2, true);
      return;
  }
}

// A memory chip, as wide as the sync indicator: a body with its die, and pins above and below.
void drawLowMemoryIndicator(const GfxRenderer& renderer, const int x, const int y) {
  renderer.drawRect(x + 1, y + 2, SYNC_INDICATOR_SIZE - 2, SYNC_INDICATOR_SIZE - 4, true);
  renderer.fillRect(x + 4, y + 5, SYNC_INDICATOR_SIZE - 8, SYNC_INDICATOR_SIZE - 10, true);
  for (int pin = x + 3; pin < x + SYNC_INDICATOR_SIZE - 2; pin += 2) {
    renderer.fillRect(pin, y, 1, 2, true);
    renderer.fillRect(pin, y + SYNC_INDICATOR_SIZE - 2, 1, 2, true);
  }
}
}  // namespace

void BaseTheme::drawBatteryOutline(const GfxRenderer& renderer, int x, int y, int battWidth, int rectHeight) {
  // Top line
  renderer.drawLine(x + 1, y, x + battWidth - 3, y);
  // Bottom line
  renderer.drawLine(x + 1, y + rectHeight - 1, x + battWidth - 3, y + rectHeight - 1);
  // Left line
  renderer.drawLine(x, y + 1, x, y + rectHeight - 2);
  // Battery end
  renderer.drawLine(x + battWidth - 2, y + 1, x + battWidth - 2, y + rectHeight - 2);
  renderer.drawPixel(x + battWidth - 1, y + 3);
  renderer.drawPixel(x + battWidth - 1, y + rectHeight - 4);
  renderer.drawLine(x + battWidth - 0, y + 4, x + battWidth - 0, y + rectHeight - 5);
}

void BaseTheme::drawBatteryLightningBolt(const GfxRenderer& renderer, int boltX, int boltY) {
  // Draw lightning bolt (white/inverted on black fill for visibility)
  renderer.drawLine(boltX + 4, boltY + 0, boltX + 5, boltY + 0, false);
  renderer.drawLine(boltX + 3, boltY + 1, boltX + 4, boltY + 1, false);
  renderer.drawLine(boltX + 2, boltY + 2, boltX + 5, boltY + 2, false);
  renderer.drawLine(boltX + 3, boltY + 3, boltX + 4, boltY + 3, false);
  renderer.drawLine(boltX + 2, boltY + 4, boltX + 3, boltY + 4, false);
  renderer.drawLine(boltX + 1, boltY + 5, boltX + 4, boltY + 5, false);
  renderer.drawLine(boltX + 2, boltY + 6, boltX + 3, boltY + 6, false);
  renderer.drawLine(boltX + 1, boltY + 7, boltX + 2, boltY + 7, false);
}

void BaseTheme::drawBatteryLeft(const GfxRenderer& renderer, Rect rect, const bool showPercentage) const {
  // Left aligned: icon on left, percentage on right (reader mode)
  const uint16_t percentage = powerManager.getBatteryPercentage();
  const int y = rect.y + 6;

  if (showPercentage) {
    const auto percentageText = std::to_string(percentage) + "%";
    renderer.drawText(SMALL_FONT_ID, rect.x + BaseTheme::batteryPercentSpacing + BaseMetrics::values.batteryWidth,
                      rect.y, percentageText.c_str());
  }

  drawBatteryIcon(renderer, rect.x, y, BaseMetrics::values.batteryWidth, rect.height, percentage);
}

int BaseTheme::statusBarBatteryWidth(const GfxRenderer& renderer, const ThemeMetrics& metrics,
                                     const bool showPercentage) {
  int width = metrics.batteryWidth;
  if (showPercentage) {
    char percentageText[8];
    snprintf(percentageText, sizeof(percentageText), "%u%%",
             static_cast<unsigned>(powerManager.getBatteryPercentage()));
    width += batteryPercentSpacing + renderer.getTextWidth(SMALL_FONT_ID, percentageText);
  }
  return width;
}

void BaseTheme::drawBatteryRight(const GfxRenderer& renderer, Rect rect, const bool showPercentage) const {
  // Right aligned: percentage on left, icon on right (UI headers)
  // rect.x is already positioned for the icon (drawHeader calculated it)
  const uint16_t percentage = powerManager.getBatteryPercentage();
  const int y = rect.y + 6;

  if (showPercentage) {
    const auto percentageText = std::to_string(percentage) + "%";
    const int textWidth = renderer.getTextWidth(SMALL_FONT_ID, percentageText.c_str());
    // Clear the area where we're going to draw the text to prevent ghosting
    const auto textHeight = renderer.getTextHeight(SMALL_FONT_ID);
    renderer.fillRect(rect.x - textWidth - BaseTheme::batteryPercentSpacing, rect.y, textWidth, textHeight, false);
    // Draw text to the left of the icon
    renderer.drawText(SMALL_FONT_ID, rect.x - textWidth - BaseTheme::batteryPercentSpacing, rect.y,
                      percentageText.c_str());
  }

  // Icon is already at correct position from rect.x
  drawBatteryIcon(renderer, rect.x, y, BaseMetrics::values.batteryWidth, rect.height, percentage);
}

int BaseTheme::drawProgressBar(const GfxRenderer& renderer, Rect rect, const size_t current, const size_t total) const {
  // The percentage sits this far below the bar; what follows it starts below its line.
  constexpr int kPercentGap = 15;
  const int percentY = rect.y + rect.height + kPercentGap;
  const int bottom = percentY + renderer.getLineHeight(UI_10_FONT_ID);
  if (total == 0) {
    return bottom;
  }

  // Use 64-bit arithmetic to avoid overflow for large files
  const int percent = static_cast<int>((static_cast<uint64_t>(current) * 100) / total);

  LOG_DBG("UI", "Drawing progress bar: current=%u, total=%u, percent=%d", current, total, percent);
  // Draw outline
  renderer.drawRect(rect.x, rect.y, rect.width, rect.height);

  // Draw filled portion
  const int fillWidth = (rect.width - 4) * percent / 100;
  if (fillWidth > 0) {
    renderer.fillRect(rect.x + 2, rect.y + 2, fillWidth, rect.height - 4);
  }

  // Draw percentage text centered below bar
  const std::string percentText = std::to_string(percent) + "%";
  renderer.drawCenteredText(UI_10_FONT_ID, percentY, percentText.c_str());
  return bottom;
}

int BaseTheme::hintLabelWidth(const GfxRenderer& renderer, const int fontId, const char* label) {
  return label != nullptr && label[0] != '\0' ? renderer.getTextWidth(fontId, label) : 0;
}

BaseTheme::FittedHintLabel BaseTheme::fitHintLabel(const GfxRenderer& renderer, const int fontId, const char* label,
                                                   const int maxWidth) {
  if (renderer.getTextWidth(fontId, label) <= maxWidth) return {fontId, label};
  if (renderer.getTextWidth(FIT_SMALL_FONT_ID, label) > maxWidth) label = HintLayout::withoutArrow(label);
  return {FIT_SMALL_FONT_ID, renderer.truncatedText(FIT_SMALL_FONT_ID, label, maxWidth)};
}

BaseTheme::FittedMessage BaseTheme::fitMessage(const GfxRenderer& renderer, const char* text, const int fontId,
                                               const int smallerFontId, const int maxWidth, const int maxLines,
                                               const bool bold) {
  const EpdFontFamily::Style style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const int width = std::max(1, maxWidth);
  const int fitted = renderer.getTextWidth(fontId, text, style) <= width ? fontId : smallerFontId;
  return {fitted, renderer.wrappedText(fitted, text, width, maxLines, style)};
}

namespace {

EpdFontFamily::Style fontStyle(const bool bold) { return bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR; }

// The column a body text takes in `area`, inside the margins a screen keeps its texts to. A centred one stands in the
// middle of the screen, as drawCenteredText() has it, and is clear of a hint column on both sides then.
Rect textColumn(const GfxRenderer& renderer, const Rect& area, const bool centered) {
  const int margin = UITheme::getInstance().getMetrics().contentSidePadding;
  int left = area.x;
  int right = renderer.getScreenWidth() - area.x - area.width;
  if (centered) left = right = std::max(left, right);
  return Rect{left + margin, area.y, std::max(1, renderer.getScreenWidth() - left - right - margin * 2), area.height};
}

}  // namespace

BodyText::Fitted BaseTheme::fitBodyText(const GfxRenderer& renderer, const Rect& area, const char* text,
                                        const int height, const BodyText::Style& style) {
  const int width = textColumn(renderer, area, style.centered).width;
  return BodyText::fit(renderer, text, style.fontId, fontStyle(style.bold), width, height);
}

int BaseTheme::drawFittedText(const GfxRenderer& renderer, const Rect& area, const int y, const BodyText::Fitted& text,
                              const BodyText::Style& style) {
  const Rect column = textColumn(renderer, area, style.centered);
  return BodyText::draw(renderer, text, fontStyle(style.bold), style.centered, column.x, column.width, y);
}

int BaseTheme::drawBodyText(const GfxRenderer& renderer, const Rect& area, const int y, const char* text,
                            const BodyText::Style& style) {
  return drawFittedText(renderer, area, y, fitBodyText(renderer, area, text, area.y + area.height - y, style), style);
}

void BaseTheme::drawOverlayTitle(const GfxRenderer& renderer, const Rect& content, const char* title) {
  // As wide as the theme header (UITheme::getHeaderRect): the side boxes sit below it.
  const Rect wide = UITheme::getContentRect(renderer, /*hasBottomHints=*/true, /*hasSideHints=*/false);
  const BodyText::Fitted fitted = BodyText::fitTitle(renderer, title, UI_12_FONT_ID, EpdFontFamily::BOLD, wide.width);
  // Two lines grow up into the space above the title; the body starts right below it.
  const int titleY = HeaderLayout::overlayTitleY(content);
  const int bottom = HeaderLayout::overlayTitleBottom(content, renderer.getLineHeight(UI_12_FONT_ID));
  BodyText::draw(renderer, fitted, EpdFontFamily::BOLD, /*centered=*/true, wide.x, wide.width,
                 std::min(titleY, bottom - BodyText::heightOf(renderer, fitted)));
}

BodyText::Row BaseTheme::fitBodyRow(const GfxRenderer& renderer, const Rect& area, const int valueX, const char* label,
                                    const char* value) {
  return BodyText::fitRow(renderer, label, value, UI_10_FONT_ID, EpdFontFamily::BOLD, EpdFontFamily::REGULAR,
                          valueX - area.x, area.width);
}

void BaseTheme::drawBodyRow(const GfxRenderer& renderer, const Rect& area, const int valueX, const int y,
                            const BodyText::Row& row) {
  BodyText::drawRow(renderer, row, EpdFontFamily::BOLD, EpdFontFamily::REGULAR, area.x, valueX, y);
}

BaseTheme::CoverThumb BaseTheme::withCoverThumb(const std::string& thumbPath,
                                                const std::function<void(Bitmap&)>& draw) {
  if (thumbPath.empty()) return CoverThumb::Absent;
  FsFile file;
  if (!Storage.openFileForRead("HOME", thumbPath, file)) return CoverThumb::Pending;
  Bitmap bitmap(file);
  if (bitmap.parseHeaders() != BmpReaderError::Ok ||
      UITheme::isCoverPlaceholderBmp(bitmap.getWidth(), bitmap.getHeight())) {
    return CoverThumb::Absent;
  }
  draw(bitmap);
  return CoverThumb::Drawn;
}

void BaseTheme::drawCoverLoading(const GfxRenderer& renderer, const Rect box) {
  const char* loading = tr(STR_LOADING);
  renderer.drawText(SMALL_FONT_ID, box.x + (box.width - renderer.getTextWidth(SMALL_FONT_ID, loading)) / 2,
                    box.y + (box.height - renderer.getLineHeight(SMALL_FONT_ID)) / 2, loading, true);
}

void BaseTheme::layOutButtonHints(const GfxRenderer& renderer, const int fontId, const int base, const int (&tuned)[4],
                                  const char* const (&labels)[4], int (&x)[4], int (&width)[4]) {
  const auto labelWidth = [&](const int i, const HintLayout::LabelForm form) {
    if (labels[i] == nullptr) return 0;
    return hintLabelWidth(renderer, form == HintLayout::LabelForm::Full ? fontId : FIT_SMALL_FONT_ID,
                          form == HintLayout::LabelForm::Bare ? HintLayout::withoutArrow(labels[i]) : labels[i]);
  };
  HintLayout::fitBottom(renderer.getScreenWidth(), base, tuned, HalCapabilities::hasFourDirectionKeys(), labelWidth,
                        width);
  HintLayout::placeBottom(renderer.getScreenWidth(), base, tuned, width, x);
}

HintLayout::Span BaseTheme::sideHintSpan(const GfxRenderer& renderer) {
  // The header sits at the logical top, which crosses the side column only in the two portrait
  // frames; the landscape ones run it along another panel edge.
  const GfxRenderer::Orientation orientation = renderer.getOrientation();
  const bool landscape = orientation == GfxRenderer::Orientation::LandscapeClockwise ||
                         orientation == GfxRenderer::Orientation::LandscapeCounterClockwise;
  const HintLayout::HeaderEdge header =
      orientation == GfxRenderer::Orientation::Portrait           ? HintLayout::HeaderEdge::PanelTop
      : orientation == GfxRenderer::Orientation::PortraitInverted ? HintLayout::HeaderEdge::PanelBottom
                                                                  : HintLayout::HeaderEdge::None;
  // Read live: the bottom strip and the header both grow with the UI font size.
  const ThemeMetrics& metrics = UITheme::getInstance().getMetrics();
  const int panelHeight = landscape ? renderer.getScreenWidth() : renderer.getScreenHeight();
  return HintLayout::sideFreeSpan(panelHeight, metrics.buttonHintsHeight, metrics.topPadding + metrics.headerHeight,
                                  header);
}

int BaseTheme::sideHintNeededLength(const GfxRenderer& renderer, const int fontId, const char* upLabel,
                                    const char* downLabel) {
  return std::max(hintLabelWidth(renderer, fontId, upLabel), hintLabelWidth(renderer, fontId, downLabel)) +
         HintLayout::SIDE_LABEL_PADDING;
}

void BaseTheme::drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                                const char* btn4) const {
  const GfxRenderer::Orientation orig_orientation = renderer.getOrientation();
  // The strip is laid out in panel coordinates so each box lands beside the button it names. In
  // PortraitInverted the panel is simply turned 180°, so drawing it inverted instead of upright
  // keeps the boxes on the same panel edge AND lets the reader read the labels — drawing them
  // upright there put every word upside down. (The landscape modes are a different problem: their
  // strip is a vertical column, which needs rotated text rather than a rotated page.)
  const bool inverted = orig_orientation == GfxRenderer::Orientation::PortraitInverted;
  renderer.setDrawOrientation(inverted ? GfxRenderer::Orientation::PortraitInverted
                                       : GfxRenderer::Orientation::Portrait);

  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const int buttonWidth = HintLayout::bottomBase(pageWidth, 106);
  // Read live rather than from the constexpr table: the strip grows with the UI font size.
  const int buttonHeight = UITheme::getInstance().getMetrics().buttonHintsHeight;
  const int buttonY = buttonHeight;  // Distance from bottom
  constexpr int textYOffset = 7;     // Distance from top of button to text baseline
  // Hand-tuned for the widths named in ButtonHintLayout; other panels spread evenly.
  constexpr int x4ButtonPositions[] = {25, 130, 245, 350};
  constexpr int x3ButtonPositions[] = {38, 154, 268, 384};
  int buttonPositions[4];
  ButtonHintLayout::positions(renderer.getScreenWidth(), buttonWidth, x4ButtonPositions, x3ButtonPositions,
                              buttonPositions);
  const char* labels[] = {btn1, btn2, btn3, btn4};
  // A box grows when its label needs it, and the strip makes room around it. Laid out into what touch is matched
  // against and drawn from there, so the tap target cannot drift from the painted box.
  ButtonHintStrip::Strip strip;
  strip.y = pageHeight - buttonY;
  strip.height = buttonHeight;
  layOutButtonHints(renderer, UI_10_FONT_ID, buttonWidth, buttonPositions, labels, strip.x, strip.width);
  // Inverted flips both axes, so the strip's panel-bottom band becomes the top one and each slot
  // mirrors across the width. Labels keep their hardware index — the mirroring is what carries
  // each box back to its own button.
  const int stripY = inverted ? 0 : pageHeight - buttonY;

  for (int i = 0; i < 4; i++) strip.active[i] = labels[i] != nullptr && labels[i][0] != '\0';
  ButtonHintStrip::record(strip);

  for (int i = 0; i < 4; i++) {
    // Only draw if the label is non-empty
    if (labels[i] != nullptr && labels[i][0] != '\0') {
      const int width = strip.width[i];
      const int x = inverted ? pageWidth - strip.x[i] - width : strip.x[i];
      renderer.fillRect(x, stripY, width, buttonHeight, false);
      const FittedHintLabel label =
          fitHintLabel(renderer, UI_10_FONT_ID, labels[i], width - HintLayout::BOTTOM_LABEL_PADDING);
      const int textWidth = renderer.getTextWidth(label.fontId, label.text.c_str());
      const int textX = x + (width - 1 - textWidth) / 2;
      renderer.drawText(label.fontId, textX, stripY + textYOffset, label.text.c_str());
      renderer.drawRect(x, stripY, width, buttonHeight);
    }
  }

  renderer.setDrawOrientation(orig_orientation);
}

void BaseTheme::drawSideButtonHints(GfxRenderer& renderer, const char* upBtn, const char* downBtn) const {
  if (BaseMetrics::values.sideButtonHintsWidth == 0) return;  // no side column on this panel
  // Like drawButtonHints: the geometry below is written in PANEL coordinates, so each box stays
  // beside the button it names whichever way the device is held. The side buttons sit on the
  // panel's right edge (BTN_UP nearest the top) — which is the edge getContentRect() reserves in
  // every orientation, while the logical right edge is a different one in three of the four.
  //
  // The labels run bottom-to-top along the panel, which reads correctly in Portrait and in
  // LandscapeClockwise but turned 180° in the other two. Drawing inverted fixes both: the
  // mirroring below keeps every box on the same panel spot and turns only the text round, which
  // is all LandscapeCounterClockwise needs too (issue #336).
  const GfxRenderer::Orientation orig_orientation = renderer.getOrientation();
  // How far the boxes may grow along the column, and how far their labels want them to. The span
  // reads the live orientation, so it is taken before the draw is forced into the panel frame.
  const HintLayout::Span span = sideHintSpan(renderer);
  const int needed = sideHintNeededLength(renderer, SMALL_FONT_ID, upBtn, downBtn);
  const bool inverted = orig_orientation == GfxRenderer::Orientation::PortraitInverted ||
                        orig_orientation == GfxRenderer::Orientation::LandscapeCounterClockwise;
  renderer.setDrawOrientation(inverted ? GfxRenderer::Orientation::PortraitInverted
                                       : GfxRenderer::Orientation::Portrait);

  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getScreenHeight();
  constexpr int buttonWidth = BaseMetrics::values.sideButtonHintsWidth;  // Width on screen (height when rotated)
  constexpr int buttonHeight = 80;  // Tuned height on screen (width when rotated); a longer label grows it
  constexpr int buttonMargin = HeaderLayout::BASE_SIDE_BOX_INSET;
  const bool hasUp = upBtn != nullptr && upBtn[0] != '\0';
  const bool hasDown = downBtn != nullptr && downBtn[0] != '\0';

  // Panel -> drawing space. Upright, that is the identity; inverted, both axes mirror, and these
  // three wrappers are the only place that has to know. Text is anchored at the left edge of its
  // rotated column and at the END of the run (it extends upwards), so its anchor mirrors to the
  // opposite corner of the box it occupies rather than point-for-point.
  const auto mx = [&](const int x) { return inverted ? screenWidth - 1 - x : x; };
  const auto my = [&](const int y) { return inverted ? screenHeight - 1 - y : y; };
  const auto line = [&](const int x1, const int y1, const int x2, const int y2) {
    renderer.drawLine(mx(x1), my(y1), mx(x2), my(y2));
  };
  const auto rect = [&](const int x, const int y, const int w, const int h) {
    renderer.drawRect(inverted ? screenWidth - x - w : x, inverted ? screenHeight - y - h : y, w, h);
  };
  // Fits the label to its box (y, length) and centres it there.
  const auto label = [&](const int x, const int y, const int length, const char* text) {
    const FittedHintLabel fitted = fitHintLabel(renderer, SMALL_FONT_ID, text, length - HintLayout::SIDE_LABEL_PADDING);
    const int textWidth = renderer.getTextWidth(fitted.fontId, fitted.text.c_str());
    const int textHeight = renderer.getTextHeight(fitted.fontId);
    const int textX = x + (buttonWidth - textHeight) / 2;
    const int textY = y + (length + textWidth) / 2;
    renderer.drawTextRotated90CW(fitted.fontId, inverted ? screenWidth - textX - textHeight : textX,
                                 inverted ? screenHeight - 1 - textY + textWidth : textY, fitted.text.c_str());
  };

  if (ButtonGeometry::sideKeysStandApart()) {
    // One box at each key: on both edges (the X3, the X4 Pro), or on the right one with a gap between them (the A4)
    const ButtonGeometry::Layout keys = ButtonGeometry::forActiveBoard();
    const int leftX = buttonMargin;
    const int rightX = screenWidth - buttonMargin - buttonWidth;
    const int upX = keys.up.edge == ButtonGeometry::Edge::Left ? leftX : rightX;
    const int downX = keys.down.edge == ButtonGeometry::Edge::Left ? leftX : rightX;
    const auto [up, down] = ButtonHintLayout::sideBoxes(screenHeight, buttonHeight, needed, span);

    // Publish geometry for touch, in the same un-mirrored logical coordinates rect() mirrors
    // from -- see BaseTheme::drawButtonHints for why the strip is recorded un-inverted even
    // when the draw itself flips for PortraitInverted.
    ButtonHintStrip::SideStrip strip;
    strip.x[0] = upX;
    strip.y[0] = up.y;
    strip.width[0] = buttonWidth;
    strip.height[0] = up.height;
    strip.active[0] = hasUp;
    strip.x[1] = downX;
    strip.y[1] = down.y;
    strip.width[1] = buttonWidth;
    strip.height[1] = down.height;
    strip.active[1] = hasDown;
    ButtonHintStrip::Side::record(strip);

    if (hasUp) {
      rect(upX, up.y, buttonWidth, up.height);
      label(upX, up.y, up.height, upBtn);
    }

    if (hasDown) {
      rect(downX, down.y, buttonWidth, down.height);
      label(downX, down.y, down.height, downBtn);
    }
  } else {
    // X4 layout: Both buttons stacked on right side, sharing the line between them
    constexpr int topButtonY = 345;
    const int x = screenWidth - buttonMargin - buttonWidth;
    const HintLayout::Stack stack =
        HintLayout::sideStacked(topButtonY + buttonHeight, /*gap=*/0, buttonHeight, needed, span);
    const HintLayout::Box& up = stack.up;
    const HintLayout::Box& down = stack.down;
    const int junction = down.y;
    const int bottom = down.y + down.height - 1;

    ButtonHintStrip::SideStrip strip;
    strip.x[0] = x;
    strip.y[0] = up.y;
    strip.width[0] = buttonWidth;
    strip.height[0] = up.height;
    strip.active[0] = hasUp;
    strip.x[1] = x;
    strip.y[1] = down.y;
    strip.width[1] = buttonWidth;
    strip.height[1] = down.height;
    strip.active[1] = hasDown;
    ButtonHintStrip::Side::record(strip);

    if (hasUp) {
      line(x, up.y, x + buttonWidth - 1, up.y);
      line(x, up.y, x, junction - 1);
      line(x + buttonWidth - 1, up.y, x + buttonWidth - 1, junction - 1);
      label(x, up.y, up.height, upBtn);
    }

    if (hasUp || hasDown) {
      line(x, junction, x + buttonWidth - 1, junction);
    }

    if (hasDown) {
      line(x, junction, x, bottom);
      line(x + buttonWidth - 1, junction, x + buttonWidth - 1, bottom);
      line(x, bottom, x + buttonWidth - 1, bottom);
      label(x, down.y, down.height, downBtn);
    }
  }

  renderer.setDrawOrientation(orig_orientation);
}

void BaseTheme::drawListOverflowArrows(const GfxRenderer& renderer, const Rect rect) {
  constexpr int indicatorWidth = 20;
  constexpr int arrowSize = 6;
  constexpr int margin = 15;  // Offset from right edge

  const int centerX = rect.x + rect.width - indicatorWidth / 2 - margin;
  const int indicatorTop = rect.y;  // Offset to avoid overlapping side button hints
  const int indicatorBottom = rect.y + rect.height - arrowSize;

  // Draw up arrow at top (^) - narrow point at top, wide base at bottom
  for (int i = 0; i < arrowSize; ++i) {
    const int lineWidth = 1 + i * 2;
    const int startX = centerX - i;
    renderer.drawLine(startX, indicatorTop + i, startX + lineWidth - 1, indicatorTop + i);
  }

  // Draw down arrow at bottom (v) - wide base at top, narrow point at bottom
  for (int i = 0; i < arrowSize; ++i) {
    const int lineWidth = 1 + (arrowSize - 1 - i) * 2;
    const int startX = centerX - (arrowSize - 1 - i);
    renderer.drawLine(startX, indicatorBottom - arrowSize + 1 + i, startX + lineWidth - 1,
                      indicatorBottom - arrowSize + 1 + i);
  }
}

void BaseTheme::drawList(const GfxRenderer& renderer, Rect rect, int itemCount, int selectedIndex,
                         const std::function<std::string(int index)>& rowTitle,
                         const std::function<std::string(int index)>& rowSubtitle,
                         const std::function<UIIcon(int index)>& rowIcon,
                         const std::function<std::string(int index)>& rowValue, bool highlightValue) const {
  const ThemeMetrics& metrics = UITheme::getInstance().getMetrics();
  const UiFontLadder::Step growth = UITheme::fontGrowth();
  int rowHeight = (rowSubtitle != nullptr) ? metrics.listWithSubtitleRowHeight : metrics.listRowHeight;
  int pageItems = rect.height / rowHeight;
  // Never paint more rows than the touch band can register: a painted row past the cap is drawn
  // but recorded by nothing, so it answers to no tap. That is not hypothetical -- the reader
  // menu on the T5S3's 540x960 portrait frame fits 28 rows against a cap of 24, and its bottom
  // four rows were dead. Clamping here costs blank space at the foot of an over-tall list
  // instead, and keeps "every painted row is a tappable row" true on any future panel.
  pageItems = std::min(pageItems, ListTouchBand::kMaxRows);
  if (pageItems <= 0 || itemCount <= 0 || rowTitle == nullptr) {
    ListTouchBand::invalidate();
    return;
  }

  const int totalPages = (itemCount + pageItems - 1) / pageItems;
  if (totalPages > 1) {
    drawListOverflowArrows(renderer, rect);
  }

  bool selectedIsSeparator = false;
  if (selectedIndex >= 0 && selectedIndex < itemCount) {
    selectedIsSeparator = UITheme::isSeparatorTitle(rowTitle(selectedIndex));
  }

  // Draw selection
  int contentWidth = rect.width - 5;
  if (selectedIndex >= 0 && !selectedIsSeparator) {
    renderer.fillRect(rect.x, rect.y + selectedIndex % pageItems * rowHeight - 2, rect.width, rowHeight);
  }
  // Draw all items
  const auto pageStartIndex = selectedIndex / pageItems * pageItems;
  // The rows are published for touch as they are painted, from the same
  // values the draw uses. The row rect is the full `rect.width` rather than `contentWidth`,
  // which stops 5 px short for the scroll strip -- the selection fill already spans the full
  // width here, so that is what a finger sees as the row.
  ListTouchBand::Builder touchBand;
  touchBand.begin(rect.x, rect.width, pageStartIndex);

  for (int i = pageStartIndex; i < itemCount && i < pageStartIndex + pageItems; i++) {
    const int itemY = rect.y + (i % pageItems) * rowHeight;
    int textWidth = contentWidth - BaseMetrics::values.contentSidePadding * 2;
    auto font = (rowSubtitle != nullptr) ? UI_12_FONT_ID : UI_10_FONT_ID;

    // Draw name
    auto itemName = rowTitle(i);
    BodyText::Fitted value;
    int valueWidth = 0;
    if (rowValue != nullptr) {
      constexpr int gap = 10;
      const std::string valueText = rowValue(i);
      value = BodyText::fitRowValue(renderer, valueText.c_str(), UI_10_FONT_ID, EpdFontFamily::REGULAR,
                                    renderer.getTextWidth(font, itemName.c_str()), gap, textWidth);
      if (!value.lines.empty()) valueWidth = renderer.getTextWidth(value.fontId, value.lines.front().c_str());
      textWidth -= std::max(60, valueWidth + gap);
    }
    if (i == selectedIndex) SerialTestApi::noteSelection(i, itemName.c_str());  // CMD:STATE sel=, label=
    const bool isSeparator = UITheme::isSeparatorTitle(itemName);
    touchBand.addRow(itemY, rowHeight, !isSeparator);
    if (isSeparator) {
      itemName = UITheme::stripSeparatorTitle(itemName);
      drawListSeparator(renderer,
                        Rect{rect.x + BaseMetrics::values.contentSidePadding, itemY,
                             contentWidth - BaseMetrics::values.contentSidePadding * 2, rowHeight},
                        rect.x + BaseMetrics::values.contentSidePadding, textWidth, itemName);
      continue;
    }

    BodyText::drawLine(renderer, BodyText::fitLine(renderer, itemName.c_str(), font, EpdFontFamily::REGULAR, textWidth),
                       font, EpdFontFamily::REGULAR, rect.x + BaseMetrics::values.contentSidePadding, itemY,
                       i != selectedIndex);

    if (rowSubtitle != nullptr) {
      // Draw subtitle; if the text is newline-separated (author\nseries), join with • for single-line display
      std::string subtitleText = rowSubtitle(i);
      const auto nl = subtitleText.find('\n');
      if (nl != std::string::npos) {
        subtitleText.replace(nl, 1, " \u2022 ");
      }
      auto subtitle = renderer.truncatedText(UI_10_FONT_ID, subtitleText.c_str(), textWidth);
      // Pushed down by however much the title line above it grew, so the pair keeps the spacing
      // the 30 px was tuned for instead of colliding at the larger UI font size. growth.title,
      // not growth.body: this theme draws a row that HAS a subtitle in UI_12 (see `font` above),
      // where the Lyra themes draw every row title in UI_10.
      renderer.drawText(UI_10_FONT_ID, rect.x + BaseMetrics::values.contentSidePadding, itemY + 30 + growth.title,
                        subtitle.c_str(), i != selectedIndex);
    }

    // Draw value
    BodyText::drawLine(renderer, value, UI_10_FONT_ID, EpdFontFamily::REGULAR,
                       rect.x + contentWidth - BaseMetrics::values.contentSidePadding - valueWidth, itemY,
                       i != selectedIndex);
  }

  touchBand.commit();
}

void BaseTheme::drawListSeparator(const GfxRenderer& renderer, Rect rowRect, int textX, int textWidth,
                                  const std::string& title) const {
  const std::string item = renderer.truncatedText(SMALL_FONT_ID, title.c_str(), textWidth);
  const int lineY = rowRect.y + rowRect.height - 2;
  renderer.drawLine(rowRect.x, lineY, rowRect.x + rowRect.width - 1, lineY, true);
  renderer.drawText(SMALL_FONT_ID, textX, rowRect.y + 7, item.c_str(), true, EpdFontFamily::BOLD);
}

BaseTheme::HeaderStatusLine BaseTheme::headerStatusLine(const GfxRenderer& renderer, const Rect& header,
                                                        const int sidePadding) {
  constexpr int topPadding = 5;
  constexpr int batteryPadding = 12;
  const int y = header.y + topPadding + BoardConfig::ACTIVE.headerOffsetY;
  const PanelCorners::Sides corners = renderer.getCornerClearance(y, renderer.getLineHeight(SMALL_FONT_ID));
  return HeaderStatusLine{
      y, std::max(header.x + sidePadding, corners.left),
      std::min(header.x + header.width - batteryPadding, renderer.getScreenWidth() - corners.right)};
}

void BaseTheme::drawHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* subtitle) const {
  const HeaderStatusLine status = headerStatusLine(renderer, rect, BaseMetrics::values.contentSidePadding);
  const int batteryX = status.right - BaseMetrics::values.batteryWidth;

  // Hide last battery draw
  constexpr int maxBatteryWidth = 80;
  const int batteryAreaX = status.right + 12 - maxBatteryWidth;
  renderer.fillRect(batteryAreaX, status.y, rect.x + rect.width - batteryAreaX, BaseMetrics::values.batteryHeight + 10,
                    false);

  const bool showBatteryPercentage =
      SETTINGS.hideBatteryPercentage != CrossPointSettings::HIDE_BATTERY_PERCENTAGE::HIDE_ALWAYS;
  // The icon at the right end; drawBatteryRight places the text to its left
  drawBatteryRight(renderer,
                   Rect{batteryX, status.y, BaseMetrics::values.batteryWidth, BaseMetrics::values.batteryHeight},
                   showBatteryPercentage);

  // Draw clock in header
  if (SETTINGS.useClock) {
    char clockStr[16];
    HalClock::formatTime(clockStr, sizeof(clockStr), !SETTINGS.clockFormat12h);
    renderer.drawText(SMALL_FONT_ID, status.left, status.y, clockStr);
  }

  if (title) {
    int padding = rect.width - batteryX + BaseMetrics::values.batteryWidth;
    const BodyText::Fitted fitted =
        BodyText::fitLine(renderer, title, UI_12_FONT_ID, EpdFontFamily::BOLD,
                          rect.width - padding * 2 - BaseMetrics::values.contentSidePadding * 2);
    const int titleWidth =
        fitted.lines.empty() ? 0
                             : renderer.getTextWidth(fitted.fontId, fitted.lines.front().c_str(), EpdFontFamily::BOLD);
    int titleX = (renderer.getScreenWidth() - titleWidth) / 2;  // as drawCenteredText() has it
    if (PanelMetrics::COMPACT) {
      // Centred where it fits, but a narrow panel has the battery text in the title's way.
      const int centredX = rect.x + (rect.width - titleWidth) / 2;
      const int clearOfBattery = rect.x + rect.width - maxBatteryWidth - titleWidth;
      titleX = std::max(rect.x, std::min(centredX, clearOfBattery));
    }
    BodyText::drawLine(renderer, fitted, UI_12_FONT_ID, EpdFontFamily::BOLD, titleX, status.y);
  }

  // The band has no room for a second line, so the subtitle goes in the line kept for it at the foot
  // of the content, right-aligned under the header's right edge. A screen whose header has one takes
  // its body from UITheme::getBodyRect() with the same subtitle, which ends above that line.
  if (HeaderLayout::hasText(subtitle)) {
    auto truncatedSubtitle = renderer.truncatedText(
        SMALL_FONT_ID, subtitle, rect.width - BaseMetrics::values.contentSidePadding * 2, EpdFontFamily::REGULAR);
    int truncatedSubtitleWidth = renderer.getTextWidth(SMALL_FONT_ID, truncatedSubtitle.c_str());
    renderer.drawText(SMALL_FONT_ID,
                      rect.x + rect.width - BaseMetrics::values.contentSidePadding - truncatedSubtitleWidth,
                      UITheme::getSubtitleLine(renderer).y, truncatedSubtitle.c_str(), true);
  }
}

void BaseTheme::drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label, const char* rightLabel) const {
  constexpr int underlineHeight = 2;  // Height of selection underline
  constexpr int underlineGap = 4;     // Gap between text and underline
  constexpr int labelGap = 10;
  const int contentWidth = std::max(0, rect.width - BaseMetrics::values.contentSidePadding * 2);

  // The right label is truncated against the space actually available, not a fixed 200px cap.
  // The cap predates any caller that puts something long there: the Calibre screen's right label
  // is the device IP, and a three-digit-octet address clipped to a stub the user cannot type in.
  // Ported from crosspoint-reader PR #3235 (FDKevin / @fdkevin0).
  int labelWidth = contentWidth;
  if (rightLabel) {
    auto truncatedRightLabel = renderer.truncatedText(SMALL_FONT_ID, rightLabel, contentWidth, EpdFontFamily::REGULAR);
    const int rightLabelWidth = renderer.getTextWidth(SMALL_FONT_ID, truncatedRightLabel.c_str());
    renderer.drawText(SMALL_FONT_ID, rect.x + rect.width - BaseMetrics::values.contentSidePadding - rightLabelWidth,
                      rect.y + 7, truncatedRightLabel.c_str());
    labelWidth = std::max(0, contentWidth - rightLabelWidth - labelGap);
  }

  if (labelWidth > 0) {
    const auto fitted = BodyText::fitLine(renderer, label, UI_12_FONT_ID, EpdFontFamily::REGULAR, labelWidth);
    BodyText::drawLine(renderer, fitted, UI_12_FONT_ID, EpdFontFamily::REGULAR,
                       rect.x + BaseMetrics::values.contentSidePadding, rect.y);
  }
}

HomeLayout BaseTheme::homeLayout(const GfxRenderer& /*renderer*/, const Rect content, const int menuCount,
                                 int /*menuTrailing*/) const {
  const ThemeMetrics& metrics = UITheme::getInstance().getMetrics();
  const StackedHomeRules rules = stackedHomeRules();
  int tileHeight = metrics.homeCoverTileHeight;
  int gap = metrics.verticalSpacing;

  const int menuRequired = menuCount * metrics.menuRowHeight + std::max(0, menuCount - 1) * metrics.menuSpacing;
  const auto menuHeightLeft = [&] { return content.height - (metrics.homeTopPadding + tileHeight + gap); };

  // The tile keeps its height while the rows fit; the gap gives way first, then the tile.
  int menuHeight = menuHeightLeft();
  if (menuHeight < menuRequired) {
    const int gapReduction = std::min(gap - rules.minGap, menuRequired - menuHeight);
    if (gapReduction > 0) {
      gap -= gapReduction;
      menuHeight = menuHeightLeft();
    }
  }
  if (menuHeight < menuRequired) {
    const int tileReduction = std::min(tileHeight - rules.minTileHeight, menuRequired - menuHeight);
    if (tileReduction > 0) {
      tileHeight -= tileReduction;
      menuHeight = menuHeightLeft();
    }
  }

  HomeLayout layout;
  layout.books = Rect{content.x, metrics.homeTopPadding, content.width, tileHeight};
  layout.menu = Rect{content.x, metrics.homeTopPadding + tileHeight + gap, content.width, std::max(0, menuHeight)};
  layout.coverSnapshot = layout.books;
  layout.coverHeight = stackedCoverHeight(tileHeight);
  const auto sizes = getCoverThumbSizes(layout.coverHeight);
  layout.thumbSizeCount = std::min(static_cast<int>(sizes.size()), HomeLayout::kMaxThumbSizes);
  std::copy_n(sizes.begin(), layout.thumbSizeCount, layout.thumbSizes);
  return layout;
}

// Draw the "Recent Book" cover card on the home screen
// TODO: Refactor method to make it cleaner, split into smaller methods
void BaseTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                    const int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                    bool& bufferRestored, std::function<bool()> storeCoverBuffer) const {
  const bool hasContinueReading = !recentBooks.empty();
  const bool bookSelected = hasContinueReading && selectorIndex == 0;

  // --- Top "book" card for the current title (selectorIndex == 0) ---
  // When there's no cover image, use fixed size (half screen)
  // When there's cover image, adapt width to image aspect ratio, keep height fixed at 400px
  const int baseHeight = rect.height;  // The tile height the layout settled on, not the metric

  // The cover thumbnail's height is part of its filename, and HomeActivity generates the file
  // from this same rect (homeLayout() -> stackedCoverHeight()). Asking for BaseMetrics::homeCoverHeight
  // instead is equivalent only while the tile is never trimmed -- and homeLayout() trims it as soon
  // as the menu needs the room, at which point this side asks the card for a file the other side
  // never wrote and the cover reads "Loading..." for ever.
  const int coverThumbHeight = stackedCoverHeight(rect.height);

  int bookWidth, bookX;
  bool hasCoverImage = false;

  if (hasContinueReading) {
    // The card takes the thumbnail's own aspect ratio at baseHeight; without one, the no-cover card below.
    withCoverThumb(UITheme::getCoverThumbPath(recentBooks[0].coverBmpPath, coverThumbHeight), [&](Bitmap& bitmap) {
      hasCoverImage = true;
      const int imgWidth = bitmap.getWidth();
      const int imgHeight = bitmap.getHeight();

      // Calculate width based on aspect ratio, maintaining baseHeight
      if (imgWidth > 0 && imgHeight > 0) {
        bookWidth = static_cast<int>(static_cast<int64_t>(baseHeight) * imgWidth / imgHeight);

        // Ensure width doesn't exceed reasonable limits (max 90% of screen width)
        const int maxWidth = rect.width * 9 / 10;
        if (bookWidth > maxWidth) {
          bookWidth = maxWidth;
        }
      } else {
        bookWidth = rect.width / 2;  // Fallback
      }
    });
  }

  if (!hasCoverImage) {
    // No cover: use half screen size
    bookWidth = rect.width / 2;
  }

  bookX = rect.x + (rect.width - bookWidth) / 2;
  const int bookY = rect.y;
  const int bookHeight = baseHeight;

  // Publish the tile for touch. Recorded here rather than inside the draw below, because that
  // half is skipped on a cached repaint (coverRendered) while the geometry above is recomputed
  // every call -- so this is the one point that is true on both paths. Value 0: this theme shows
  // only the most recent book, and HomeActivity's selector numbers the covers from 0.
  {
    TapTargets::Recorder::Builder coverTargets;
    if (hasContinueReading) coverTargets.add(bookX, bookY, bookWidth, bookHeight, 0);
    TapTargets::homeCovers().record(coverTargets);
  }

  // Bookmark dimensions (used in multiple places)
  const int bookmarkWidth = bookWidth / 8;
  const int bookmarkHeight = bookHeight / 5;
  const int bookmarkX = bookX + bookWidth - bookmarkWidth - 10;
  const int bookmarkY = bookY + 5;

  // Draw book card regardless, fill with message based on `hasContinueReading`
  {
    // Draw cover image as background if available (inside the box)
    // Only load from SD on first render, then use stored buffer

    if (hasContinueReading && !coverRendered) {
      // First time: load cover from SD and render
      withCoverThumb(UITheme::getCoverThumbPath(recentBooks[0].coverBmpPath, coverThumbHeight), [&](Bitmap& bitmap) {
        LOG_DBG("THEME", "Rendering bmp");

        renderer.fillRect(bookX, bookY, bookWidth, bookHeight, false);
        renderer.drawBitmap(bitmap, bookX, bookY, bookWidth, bookHeight);

        // Draw border around the card
        renderer.drawRect(bookX, bookY, bookWidth, bookHeight);

        // No bookmark ribbon when cover is shown - it would just cover the art

        // Store the buffer with cover image for fast navigation
        coverBufferStored = storeCoverBuffer();
        coverRendered = coverBufferStored;  // Only consider it rendered if we successfully stored the buffer

        // First render: if selected, draw selection indicators now
        if (bookSelected) {
          LOG_DBG("THEME", "Drawing selection");
          renderer.drawRect(bookX + 1, bookY + 1, bookWidth - 2, bookHeight - 2);
          renderer.drawRect(bookX + 2, bookY + 2, bookWidth - 4, bookHeight - 4);
        }
      });
    }

    if (!bufferRestored && !coverRendered) {
      // No cover image: draw border or fill, plus bookmark as visual flair
      if (bookSelected) {
        renderer.fillRect(bookX, bookY, bookWidth, bookHeight);
      } else {
        renderer.drawRect(bookX, bookY, bookWidth, bookHeight);
      }

      // Draw bookmark ribbon when no cover image (visual decoration)
      if (hasContinueReading) {
        const int notchDepth = bookmarkHeight / 3;
        const int centerX = bookmarkX + bookmarkWidth / 2;

        const int xPoints[5] = {
            bookmarkX,                  // top-left
            bookmarkX + bookmarkWidth,  // top-right
            bookmarkX + bookmarkWidth,  // bottom-right
            centerX,                    // center notch point
            bookmarkX                   // bottom-left
        };
        const int yPoints[5] = {
            bookmarkY,                                // top-left
            bookmarkY,                                // top-right
            bookmarkY + bookmarkHeight,               // bottom-right
            bookmarkY + bookmarkHeight - notchDepth,  // center notch point
            bookmarkY + bookmarkHeight                // bottom-left
        };

        // Draw bookmark ribbon (inverted if selected)
        renderer.fillPolygon(xPoints, yPoints, 5, !bookSelected);
      }
    }

    // If buffer was restored, draw selection indicators if needed
    if (bufferRestored && bookSelected && coverRendered) {
      // Draw selection border (no bookmark inversion needed since cover has no bookmark)
      renderer.drawRect(bookX + 1, bookY + 1, bookWidth - 2, bookHeight - 2);
      renderer.drawRect(bookX + 2, bookY + 2, bookWidth - 4, bookHeight - 4);
    } else if (!coverRendered && !bufferRestored) {
      // Selection border already handled above in the no-cover case
    }
  }

  if (hasContinueReading) {
    const std::string& lastBookTitle = recentBooks[0].title;
    const std::string& lastBookAuthor = recentBooks[0].author;
    const std::string& lastBookSeries = recentBooks[0].series;

    // Invert text colors based on selection state:
    // - With cover: selected = white text on black box, unselected = black text on white box
    // - Without cover: selected = white text on black card, unselected = black text on white card

    auto lines = renderer.wrappedText(UI_12_FONT_ID, lastBookTitle.c_str(), bookWidth - 40, 3);

    // What you have put into the book, under the title block rather than over the cover art.
    // The card is a little over half the screen wide, so the sentence gets up to two lines, set
    // in the non-scaling small face: this block is centred inside a fixed-height card and sits
    // above the "Continue Reading" label, so it must not grow with the UI font setting.
    const std::string history = BookProgressPresentation::historyLine(recentBooks[0]);
    const int historyLineHeight = renderer.getLineHeight(FIT_SMALL_FONT_ID);
    auto historyLines = history.empty() ? std::vector<std::string>{}
                                        : renderer.wrappedText(FIT_SMALL_FONT_ID, history.c_str(), bookWidth - 40, 2);

    const auto truncatedAuthor = lastBookAuthor.empty()
                                     ? std::string{}
                                     : renderer.truncatedText(UI_10_FONT_ID, lastBookAuthor.c_str(), bookWidth - 40);
    auto truncatedSeries = lastBookSeries.empty()
                               ? std::string{}
                               : renderer.truncatedText(UI_10_FONT_ID, lastBookSeries.c_str(), bookWidth - 40);

    constexpr int boxPadding = 8;
    constexpr int continuePadding = 6;
    const int titleLineHeight = renderer.getLineHeight(UI_12_FONT_ID);
    const int smallLineHeight = renderer.getLineHeight(UI_10_FONT_ID);
    const int continueY = bookY + bookHeight - smallLineHeight * 3 / 2;

    // The block has to end above the "Continue Reading" label, with the box drawn round it over a
    // cover clear of the label's own box. A card trimmed for a long menu at a large UI font has
    // less room there than a three-line title, author, series and history take, and they ran
    // into the label; CardTextFit decides what gives way (#375).
    const int textTop = bookY + boxPadding;
    const int textBottom = continueY - continuePadding / 2 - 2 * boxPadding;
    CardTextFit::Parts parts{};
    parts[CardTextFit::Title] = {titleLineHeight, static_cast<int>(lines.size()), 0};
    parts[CardTextFit::Author] = {smallLineHeight, truncatedAuthor.empty() ? 0 : 1, smallLineHeight / 2};
    parts[CardTextFit::Series] = {smallLineHeight, truncatedSeries.empty() ? 0 : 1, 0};
    parts[CardTextFit::History] = {historyLineHeight, static_cast<int>(historyLines.size()), historyLineHeight / 2};
    const CardTextFit::Result fit = CardTextFit::fit(parts, textBottom - textTop, /*tightGap=*/4);

    if (fit.lines[CardTextFit::Title] < static_cast<int>(lines.size())) {
      lines = renderer.wrappedText(UI_12_FONT_ID, lastBookTitle.c_str(), bookWidth - 40, fit.lines[CardTextFit::Title]);
    }
    if (fit.lines[CardTextFit::Series] == 0) {
      truncatedSeries.clear();
    }
    if (fit.lines[CardTextFit::History] < static_cast<int>(historyLines.size())) {
      historyLines.clear();
      if (fit.lines[CardTextFit::History] > 0) {
        const std::string compact = BookProgressPresentation::historyLineCompact(recentBooks[0]);
        historyLines.push_back(renderer.truncatedText(FIT_SMALL_FONT_ID, compact.c_str(), bookWidth - 40));
      }
    }

    // Vertically center the title block within the card, but never down into the label
    const int totalTextHeight = fit.height;
    const int titleYStart =
        std::max(textTop, std::min(bookY + (bookHeight - totalTextHeight) / 2, textBottom - totalTextHeight));

    // If cover image was rendered, draw box behind title, author, and series
    if (coverRendered) {
      // Calculate the max text width for the box
      int maxTextWidth = 0;
      for (const auto& line : lines) {
        const int lineWidth = renderer.getTextWidth(UI_12_FONT_ID, line.c_str());
        if (lineWidth > maxTextWidth) {
          maxTextWidth = lineWidth;
        }
      }
      if (!truncatedAuthor.empty()) {
        const int authorWidth = renderer.getTextWidth(UI_10_FONT_ID, truncatedAuthor.c_str());
        if (authorWidth > maxTextWidth) {
          maxTextWidth = authorWidth;
        }
      }
      if (!truncatedSeries.empty()) {
        const int seriesWidth = renderer.getTextWidth(UI_10_FONT_ID, truncatedSeries.c_str());
        if (seriesWidth > maxTextWidth) {
          maxTextWidth = seriesWidth;
        }
      }
      for (const auto& line : historyLines) {
        const int historyWidth = renderer.getTextWidth(FIT_SMALL_FONT_ID, line.c_str());
        if (historyWidth > maxTextWidth) {
          maxTextWidth = historyWidth;
        }
      }

      const int boxWidth = maxTextWidth + boxPadding * 2;
      const int boxHeight = totalTextHeight + boxPadding * 2;
      const int boxX = rect.x + (rect.width - boxWidth) / 2;
      const int boxY = titleYStart - boxPadding;

      // Draw box (inverted when selected: black box instead of white)
      renderer.fillRect(boxX, boxY, boxWidth, boxHeight, bookSelected);
      // Draw border around the box (inverted when selected: white border instead of black)
      renderer.drawRect(boxX, boxY, boxWidth, boxHeight, !bookSelected);
    }

    int lineY = titleYStart + fit.tops[CardTextFit::Title];
    for (const auto& line : lines) {
      renderer.drawCenteredText(UI_12_FONT_ID, lineY, line.c_str(), !bookSelected);
      lineY += titleLineHeight;
    }

    if (!truncatedAuthor.empty()) {
      renderer.drawCenteredText(UI_10_FONT_ID, titleYStart + fit.tops[CardTextFit::Author], truncatedAuthor.c_str(),
                                !bookSelected);
    }

    if (!truncatedSeries.empty()) {
      renderer.drawCenteredText(UI_10_FONT_ID, titleYStart + fit.tops[CardTextFit::Series], truncatedSeries.c_str(),
                                !bookSelected);
    }

    lineY = titleYStart + fit.tops[CardTextFit::History];
    for (const auto& line : historyLines) {
      renderer.drawCenteredText(FIT_SMALL_FONT_ID, lineY, line.c_str(), !bookSelected);
      lineY += historyLineHeight;
    }

    // "Continue Reading" label at the bottom
    if (coverRendered) {
      // Draw box behind "Continue Reading" text (inverted when selected: black box instead of white)
      const char* continueText = tr(STR_CONTINUE_READING);
      const int continueTextWidth = renderer.getTextWidth(UI_10_FONT_ID, continueText);
      const int continueBoxWidth = continueTextWidth + continuePadding * 2;
      const int continueBoxHeight = renderer.getLineHeight(UI_10_FONT_ID) + continuePadding;
      const int continueBoxX = rect.x + (rect.width - continueBoxWidth) / 2;
      const int continueBoxY = continueY - continuePadding / 2;
      renderer.fillRect(continueBoxX, continueBoxY, continueBoxWidth, continueBoxHeight, bookSelected);
      renderer.drawRect(continueBoxX, continueBoxY, continueBoxWidth, continueBoxHeight, !bookSelected);
      renderer.drawCenteredText(UI_10_FONT_ID, continueY, continueText, !bookSelected);
    } else {
      renderer.drawCenteredText(UI_10_FONT_ID, continueY, tr(STR_CONTINUE_READING), !bookSelected);
    }
  } else {
    // No book to continue reading. Each line stays inside the card: a size smaller when it does not
    // fit, wrapped only when even that does not. German's "Aktuell kein Buch geöffnet" is twice
    // the length of "No open book". Ported from crosspoint-reader PR #4330 (Mikalai Kryvusha).
    const int textWidth = bookWidth - 16;
    const FittedMessage title = fitMessage(renderer, tr(STR_NO_OPEN_BOOK), UI_12_FONT_ID, UI_10_FONT_ID, textWidth, 3);
    const FittedMessage hint = fitMessage(renderer, tr(STR_START_READING), UI_10_FONT_ID, SMALL_FONT_ID, textWidth, 3);
    const int titleLineHeight = renderer.getLineHeight(title.fontId);
    const int hintLineHeight = renderer.getLineHeight(hint.fontId);
    const int blockHeight =
        static_cast<int>(title.lines.size()) * titleLineHeight + static_cast<int>(hint.lines.size()) * hintLineHeight;
    int y = bookY + (bookHeight - blockHeight) / 2;
    for (const auto& line : title.lines) {
      renderer.drawCenteredText(title.fontId, y, line.c_str());
      y += titleLineHeight;
    }
    for (const auto& line : hint.lines) {
      renderer.drawCenteredText(hint.fontId, y, line.c_str());
      y += hintLineHeight;
    }
  }
}

void BaseTheme::drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                               const std::function<std::string(int index)>& buttonLabel,
                               const std::function<UIIcon(int index)>& rowIcon) const {
  int rowHeight = UITheme::getInstance().getMetrics().menuRowHeight;
  int rowSpacing = BaseMetrics::values.menuSpacing;
  if (buttonCount > 0 && rect.height > 0) {
    const int defaultHeight = buttonCount * rowHeight + std::max(0, buttonCount - 1) * rowSpacing;
    if (defaultHeight > rect.height) {
      rowSpacing = std::max(0, (rect.height - buttonCount * rowHeight) / std::max(1, buttonCount - 1));
      if (buttonCount * rowHeight + std::max(0, buttonCount - 1) * rowSpacing > rect.height) {
        rowHeight = std::max(30, (rect.height - std::max(0, buttonCount - 1) * rowSpacing) / buttonCount);
      }
      if (buttonCount * rowHeight + std::max(0, buttonCount - 1) * rowSpacing > rect.height) {
        rowHeight = std::max(1, rect.height / buttonCount);
        rowSpacing = 0;
      }
    }
  }

  // Publish the rows for touch from the same geometry the draw uses. Values are MENU-LOCAL
  // indices; HomeActivity adds the cover offset, since a theme drawing the menu has no idea how
  // many covers sit above it.
  TapTargets::Recorder::Builder menuTargets;

  for (int i = 0; i < buttonCount; ++i) {
    const int tileY = rect.y + static_cast<int>(i) * (rowHeight + rowSpacing);
    menuTargets.add(rect.x + BaseMetrics::values.contentSidePadding, tileY,
                    rect.width - BaseMetrics::values.contentSidePadding * 2, rowHeight, i);

    const bool selected = selectedIndex == i;

    if (selected) {
      renderer.fillRect(rect.x + BaseMetrics::values.contentSidePadding, tileY,
                        rect.width - BaseMetrics::values.contentSidePadding * 2, rowHeight);
    } else {
      renderer.drawRect(rect.x + BaseMetrics::values.contentSidePadding, tileY,
                        rect.width - BaseMetrics::values.contentSidePadding * 2, rowHeight);
    }

    std::string labelStr = buttonLabel(i);
    const char* label = labelStr.c_str();
    const int textWidth = renderer.getTextWidth(UI_10_FONT_ID, label);
    const int textX = rect.x + (rect.width - textWidth) / 2;
    const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
    const int textY = tileY + (rowHeight - lineHeight) / 2;  // vertically centered assuming y is top of text
    // Invert text when the tile is selected, to contrast with the filled background
    renderer.drawText(UI_10_FONT_ID, textX, textY, label, selectedIndex != i);
  }

  TapTargets::homeMenu().record(menuTargets);
}

void BaseTheme::overlayOnDisplayedFrame(const GfxRenderer& renderer, const char* what) {
  if (!renderer.restoreDisplayedFrame()) LOG_DBG("GUI", "%s over a frame the display does not know", what);
}

void BaseTheme::shipPopup(const GfxRenderer& renderer, const PopupShip ship) {
  if (ship == PopupShip::Caller) return;  // drawn only; the caller's displayBuffer() ships it
  // A popup leaves an owed clean, and a pending checkpoint, to the screen's own frame (RefreshPolicy.h).
  const GfxRenderer::CheckpointHold hold(renderer);
  if (ship == PopupShip::Async) {
    renderer.triggerDisplayAsync();
  } else {
    renderer.displayBuffer();
  }
}

Rect BaseTheme::drawPopup(const GfxRenderer& renderer, const char* message, const bool overlayDisplayedFrame,
                          const PopupShip ship) const {
  SerialTestApi::notePopup(message);  // for CMD:STATE and EVT:POPUP; LyraTheme::drawPopup does the same
  // Re-seed the write buffer from the frame on screen so the box overlays current content, not the
  // stale two-refreshes-ago frame left by the last buffer swap. Compose-then-popup callers skip this.
  if (overlayDisplayedFrame) overlayOnDisplayedFrame(renderer, "Popup");
  constexpr PopupLayout::Look look = PopupLayout::CLASSIC;
  const PopupLayout::Box box = PopupLayout::layOut(renderer, message, look, EpdFontFamily::BOLD);

  renderer.fillRect(box.x - look.frame, box.y - look.frame, box.width + 2 * look.frame, box.height + 2 * look.frame,
                    true);
  renderer.fillRect(box.x, box.y, box.width, box.height, false);

  BodyText::draw(renderer, box.text, EpdFontFamily::BOLD, /*centered=*/true, box.x, box.width,
                 box.y + look.marginY - 2);
  shipPopup(renderer, ship);
  return Rect{box.x, box.y, box.width, box.height};
}

// Lucide's "hourglass" on its native 24x24 grid, drawn as STROKES rather than blitted from a
// bitmap, so it scales with `size`. It was drawn so first because GfxRenderer::drawImage() rotated
// a bitmap's position but not its bits; it has turned them since (2026-12-01). drawLine() goes
// through rotateCoordinates() and is upright in all four orientations.
static void drawHourglass(const GfxRenderer& renderer, const int originX, const int originY, const int size) {
  // Grid coordinates in thousandths (the arcs' chords end at 6.172 and 17.828), scaled by size / 24 and rounded.
  const int stroke = std::max(2, (size + 6) / 12);  // Lucide stroke-width 2
  const auto px = [&](const int u) { return originX + (u * size + 12000) / 24000; };
  const auto py = [&](const int v) { return originY + (v * size + 12000) / 24000; };
  const auto line = [&](const int x1, const int y1, const int x2, const int y2) {
    renderer.drawLine(px(x1), py(y1), px(x2), py(y2), stroke, true);
  };
  line(5000, 2000, 19000, 2000);    // top bar
  line(5000, 22000, 19000, 22000);  // bottom bar
  // Upper funnel, then lower. The two 2-unit corner arcs are taken as their chords, which is
  // sub-pixel at this size.
  line(7000, 2000, 7000, 6172);
  line(7000, 6172, 12000, 12000);
  line(12000, 12000, 17000, 6172);
  line(17000, 6172, 17000, 2000);
  line(7000, 22000, 7000, 17828);
  line(7000, 17828, 12000, 12000);
  line(12000, 12000, 17000, 17828);
  line(17000, 17828, 17000, 22000);
}

Rect BaseTheme::drawBusyIndicator(const GfxRenderer& renderer, const bool overlayDisplayedFrame,
                                  const PopupShip ship) const {
  // Same reasoning as drawPopup(): re-seed from the frame on screen so the box overlays current
  // content rather than the stale two-refreshes-ago frame the last swap left behind.
  if (overlayDisplayedFrame) overlayOnDisplayedFrame(renderer, "Busy indicator");
  constexpr int margin = 15;
  constexpr int icon = 32;
  constexpr int w = icon + margin * 2;
  constexpr int h = icon + margin * 2;
  // Screen-centred, unlike drawPopup()'s fixed y: this one is not read alongside other chrome,
  // and centre is where the eye already is when a screen fails to change.
  const int x = (renderer.getScreenWidth() - w) / 2;
  const int y = (renderer.getScreenHeight() - h) / 2;

  renderer.fillRect(x - 2, y - 2, w + 4, h + 4, true);  // frame thickness 2, matching drawPopup
  renderer.fillRect(x, y, w, h, false);
  drawHourglass(renderer, x + margin, y + margin, icon);

  shipPopup(renderer, ship);
  return Rect{x, y, w, h};
}

void BaseTheme::fillPopupProgress(const GfxRenderer& renderer, const Rect& layout, const int progress) const {
  constexpr int barHeight = 4;
  const int barWidth = layout.width - 30;  // twice the margin in drawPopup to match text width
  const int barX = layout.x + (layout.width - barWidth) / 2;
  const int barY = layout.y + layout.height - 10;

  int fillWidth = barWidth * progress / 100;

  renderer.fillRect(barX, barY, fillWidth, barHeight, true);

  const GfxRenderer::CheckpointHold hold(renderer);  // a popup's progress: see shipPopup()
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void BaseTheme::drawStatusBar(GfxRenderer& renderer, const ProgressPpb bookProgress, const int currentPage,
                              const int pageCount, std::string title, const int paddingBottom, const bool isStarred,
                              const std::string& printedPageLabel, const bool fillMargin,
                              const bool pageCountApproximate, const SyncIndicator syncIndicator, const bool lowMemory,
                              const bool fillFromRight) const {
  // While a section is still being laid out the total page count is a byte-based estimate, shown
  // with a leading "~" so the reader knows it will firm up as the chapter finishes building.
  const char* pageCountPrefix = pageCountApproximate ? "~" : "";
  auto metrics = UITheme::getInstance().getMetrics();
  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  renderer.getOrientedViewableTRBL(&orientedMarginTop, &orientedMarginRight, &orientedMarginBottom,
                                   &orientedMarginLeft);

  const auto screenHeight = renderer.getScreenHeight();
  const auto screenWidth = renderer.getScreenWidth();
  // fillMargin: extend bar edge-to-edge under the bezel, adapted from upstream PR #2138
  const int barMarginLeft = fillMargin ? 0 : orientedMarginLeft;
  const int barMarginRight = fillMargin ? 0 : orientedMarginRight;
  const int progressBarMaxWidth = screenWidth - barMarginLeft - barMarginRight;

  auto drawEdgeProgressBar = [&](const uint8_t progressBar, const uint8_t thickness, const bool topEdge) {
    const int barHeight = progressBarPixelHeight(progressBar, thickness, metrics);
    if (barHeight <= 0) {
      return;
    }
    const int progress = statusBarProgressPercent(progressBar, bookProgress, currentPage, pageCount);
    const int barWidth = progressBarMaxWidth * progress / 100;
    const int extraBottom = (!topEdge && fillMargin) ? orientedMarginBottom - 1 : 0;
    const int y =
        topEdge ? orientedMarginTop + paddingBottom : screenHeight - orientedMarginBottom - paddingBottom - barHeight;
    const int barX = fillFromRight ? barMarginLeft + progressBarMaxWidth - barWidth : barMarginLeft;
    renderer.fillRect(barX, y, barWidth, barHeight + extraBottom, true);
  };

  // Draw progress bars first; status items are then placed inside the reserved band for their selected edge.
  drawEdgeProgressBar(SETTINGS.statusBarUpperProgressBar, SETTINGS.statusBarUpperProgressBarThickness, true);
  drawEdgeProgressBar(SETTINGS.statusBarLowerProgressBar, SETTINGS.statusBarLowerProgressBarThickness, false);

  const bool hasProgressText = SETTINGS.statusBarBookProgressPercentage || SETTINGS.statusBarChapterPageCount;
  const bool hasStatusItems = hasProgressText || SETTINGS.statusBarBattery || !title.empty() ||
                              SETTINGS.statusBarTitle != CrossPointSettings::STATUS_BAR_TITLE::HIDE_TITLE ||
                              (SETTINGS.useClock && SETTINGS.statusBarClock) || !printedPageLabel.empty() ||
                              syncIndicator != SyncIndicator::None || lowMemory;
  if (!hasStatusItems) {
    return;
  }

  const bool statusItemsAtTop =
      SETTINGS.statusBarItemsPosition == CrossPointSettings::STATUS_BAR_ITEMS_POSITION::STATUS_BAR_ITEMS_TOP;
  const int adjacentProgressHeight = statusItemsAtTop
                                         ? UITheme::getProgressBarHeight(SETTINGS.statusBarUpperProgressBar,
                                                                         SETTINGS.statusBarUpperProgressBarThickness)
                                         : UITheme::getProgressBarHeight(SETTINGS.statusBarLowerProgressBar,
                                                                         SETTINGS.statusBarLowerProgressBarThickness);
  const int statusItemsHeight = UITheme::getStatusBarItemsHeight();

  const int textY = statusItemsAtTop ? orientedMarginTop + paddingBottom + adjacentProgressHeight + 4
                                     : screenHeight - orientedMarginBottom - paddingBottom - adjacentProgressHeight -
                                           statusItemsHeight + 4;

  // The line's ends: the theme's margin inside the bezel, or a rounded corner's clearance where that is more.
  const PanelCorners::Sides corners = renderer.getCornerClearance(textY, statusItemsHeight);
  const int leftEdge = std::max(metrics.statusBarHorizontalMargin + orientedMarginLeft, corners.left);
  const int rightEdge = screenWidth - std::max(metrics.statusBarHorizontalMargin + orientedMarginRight, corners.right);

  constexpr int statusItemGap = 8;  // gap between adjacent items within one cluster
  constexpr int starGap = 6;        // the star sits tighter against the progress text

  // Resolve the clock before anything is placed: whichever end it sits on has to reserve its width
  // before the title is centred in what is left over.
  char clockStr[16] = "";
  int clockTextWidth = 0;
  if (SETTINGS.useClock && SETTINGS.statusBarClock) {
    HalClock::formatTime(clockStr, sizeof(clockStr), !SETTINGS.clockFormat12h);
    clockTextWidth = renderer.getTextWidth(SMALL_FONT_ID, clockStr);
  }
  const bool clockOnRight =
      SETTINGS.statusBarClockPosition == CrossPointSettings::STATUS_BAR_CLOCK_POSITION::STATUS_BAR_CLOCK_RIGHT;

  // Right-aligned device page counter / progress percentage. The printed-page label, if any,
  // is drawn to the LEFT of this counter as a parenthesised hint — the device counter on the
  // right always reflects spine pagination.
  char progressStr[32] = "";
  if (hasProgressText) {
    // The percent rounds as printf's "%.0f" rounded the float it was: a half to the even neighbour.
    if (SETTINGS.statusBarBookProgressPercentage && SETTINGS.statusBarChapterPageCount) {
      snprintf(progressStr, sizeof(progressStr), "%d/%s%d  %d%%", currentPage, pageCountPrefix, pageCount,
               bookProgress.percentHalfEven());
    } else if (SETTINGS.statusBarBookProgressPercentage) {
      snprintf(progressStr, sizeof(progressStr), "%d%%", bookProgress.percentHalfEven());
    } else {
      snprintf(progressStr, sizeof(progressStr), "%d/%s%d", currentPage, pageCountPrefix, pageCount);
    }
  }
  const int progressStrWidth = hasProgressText ? renderer.getTextWidth(SMALL_FONT_ID, progressStr) : 0;

  // Draw Battery
  const bool showBatteryPercentage =
      SETTINGS.hideBatteryPercentage == CrossPointSettings::HIDE_BATTERY_PERCENTAGE::HIDE_NEVER;
  int batterySize = 0;
  if (SETTINGS.statusBarBattery) {
    GUI.drawBatteryLeft(renderer, Rect{leftEdge + 1, textY, metrics.batteryWidth, metrics.batteryHeight},
                        showBatteryPercentage);
    // Measure the drawn footprint instead of estimating it: a three digit percentage ("100%")
    // is wider than a fixed guess, and the clock/title placed to the right would overlap it.
    // The leading 1 is the icon's own inset from the horizontal margin, above.
    batterySize = 1 + statusBarBatteryWidth(renderer, metrics, showBatteryPercentage);
  }

  const int starWidth = isStarred ? renderer.getTextWidth(SMALL_FONT_ID, "*") : 0;

  // The label is the book's text, of any length. It takes a third of the line at most, or what two long numbers need on
  // a narrow panel, and never another item's room.
  std::string printedLabel;
  if (!printedPageLabel.empty()) {
    const int lineWidth = rightEdge - leftEdge;
    int room = lineWidth;
    for (const int width :
         {progressStrWidth, batterySize, clockTextWidth, starWidth,
          syncIndicator != SyncIndicator::None ? SYNC_INDICATOR_SIZE : 0, lowMemory ? SYNC_INDICATOR_SIZE : 0}) {
      if (width > 0) room -= width + statusItemGap;
    }
    room = std::min(room, std::max(lineWidth / 3, renderer.getTextWidth(SMALL_FONT_ID, "(xxxviii/xxxix)")));
    printedLabel = renderer.truncatedText(SMALL_FONT_ID, printedPageLabel.c_str(), room);
  }
  const int printedLabelWidth = printedLabel.empty() ? 0 : renderer.getTextWidth(SMALL_FONT_ID, printedLabel.c_str());
  const int printedLabelGap = printedLabelWidth > 0 && hasProgressText ? statusItemGap : 0;
  const int progressTextWidth = progressStrWidth + printedLabelGap + printedLabelWidth;

  if (hasProgressText) renderer.drawText(SMALL_FONT_ID, rightEdge - progressStrWidth, textY, progressStr);
  if (printedLabelWidth > 0) {
    renderer.drawText(SMALL_FONT_ID, rightEdge - progressTextWidth, textY, printedLabel.c_str());
  }

  // Right cluster, laid out from the right edge inwards: progress text (already drawn), then the
  // star, then the sync indicator, then the low-memory one, then the clock when it is right-positioned.
  const int starReserve = isStarred ? starWidth + (progressTextWidth > 0 ? starGap : 0) : 0;
  const int syncReserve = syncIndicator != SyncIndicator::None
                              ? SYNC_INDICATOR_SIZE + (progressTextWidth + starReserve > 0 ? statusItemGap : 0)
                              : 0;
  const int memoryReserve =
      lowMemory ? SYNC_INDICATOR_SIZE + (progressTextWidth + starReserve + syncReserve > 0 ? statusItemGap : 0) : 0;
  int rightClusterWidth = progressTextWidth + starReserve + syncReserve + memoryReserve;

  // Draw Clock at whichever end it was assigned. Left: just past the battery. Right: just past the
  // star / progress text, so it can never land on top of either.
  int leftClusterWidth = batterySize;
  if (clockTextWidth > 0) {
    int clockX;
    if (clockOnRight) {
      rightClusterWidth += (rightClusterWidth > 0 ? statusItemGap : 0) + clockTextWidth;
      clockX = rightEdge - rightClusterWidth;
    } else {
      clockX = leftEdge + leftClusterWidth + statusItemGap;
      leftClusterWidth += statusItemGap + clockTextWidth;
    }
    renderer.drawText(SMALL_FONT_ID, clockX, textY, clockStr);
  }

  // Draw Title
  if (SETTINGS.statusBarTitle != CrossPointSettings::STATUS_BAR_TITLE::HIDE_TITLE && !title.empty()) {
    const int rendererableScreenWidth = rightEdge - leftEdge;

    // Kept free on each side of the title. On a compact panel 30 px a side left the title about 60 of the 240 px.
    constexpr int titleGap = PanelMetrics::capped(30, 10);
    const int titleMarginLeft = leftClusterWidth + titleGap;
    const int titleMarginRight = rightClusterWidth + titleGap;

    // Attempt to center title on the screen, but if title is too wide then later we will center it within the
    // available space.
    int titleMarginLeftAdjusted = std::max(titleMarginLeft, titleMarginRight);
    int availableTitleSpace = rendererableScreenWidth - 2 * titleMarginLeftAdjusted;

    int titleWidth = renderer.getTextWidth(SMALL_FONT_ID, title.c_str());
    if (titleWidth > availableTitleSpace) {
      // Not enough space to center on the screen, center it within the remaining space instead
      availableTitleSpace = rendererableScreenWidth - titleMarginLeft - titleMarginRight;
      titleMarginLeftAdjusted = titleMarginLeft;
    }
    if (titleWidth > availableTitleSpace) {
      title = renderer.truncatedText(SMALL_FONT_ID, title.c_str(), availableTitleSpace);
      titleWidth = renderer.getTextWidth(SMALL_FONT_ID, title.c_str());
    }

    renderer.drawText(SMALL_FONT_ID, titleMarginLeftAdjusted + leftEdge + (availableTitleSpace - titleWidth) / 2, textY,
                      title.c_str());
  }

  // Draw star indicator between title and progress text
  if (isStarred) {
    renderer.drawText(SMALL_FONT_ID, rightEdge - progressTextWidth - starReserve, textY, "*");
  }
  drawSyncIndicator(renderer, rightEdge - progressTextWidth - starReserve - syncReserve, textY + 6, syncIndicator);
  if (lowMemory) {
    drawLowMemoryIndicator(renderer, rightEdge - progressTextWidth - starReserve - syncReserve - memoryReserve,
                           textY + 6);
  }
}

void BaseTheme::drawHelpText(const GfxRenderer& renderer, Rect rect, const char* label) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const FittedHintLabel fitted =
      fitHintLabel(renderer, SMALL_FONT_ID, label, rect.width - metrics.contentSidePadding * 2);
  renderer.drawCenteredText(fitted.fontId, rect.y, fitted.text.c_str());
}

void BaseTheme::drawTextField(const GfxRenderer& renderer, Rect rect, const int textWidth, bool cursorMode,
                              int contentStartX, int contentWidth) const {
  (void)textWidth;
  (void)contentStartX;
  (void)contentWidth;
  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int bracketHeight = lineHeight;
  const int fieldLeft = rect.x + 15;
  const int fieldRight = rect.x + rect.width - 15;
  const int topY = rect.y - 7;
  const int bottomY = rect.y + rect.height + lineHeight + 7;
  const int tickLen = bracketHeight / 2;
  const int thickness = cursorMode ? 3 : 1;

  renderer.fillRect(fieldLeft, topY, thickness, bottomY - topY + 1, true);
  renderer.drawLine(fieldLeft, topY, fieldLeft + tickLen, topY, thickness, true);
  renderer.drawLine(fieldLeft, bottomY, fieldLeft + tickLen, bottomY, thickness, true);

  renderer.fillRect(fieldRight - thickness + 1, topY, thickness, bottomY - topY + 1, true);
  renderer.drawLine(fieldRight, topY, fieldRight - tickLen, topY, thickness, true);
  renderer.drawLine(fieldRight, bottomY, fieldRight - tickLen, bottomY, thickness, true);
}
