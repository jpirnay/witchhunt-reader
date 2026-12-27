#include "ReadingStatsActivity.h"

#include <Arduino.h>  // millis()
#include <GfxRenderer.h>
#include <I18n.h>
#include <Utf8.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <utility>
#include <vector>

#include "MappedInputManager.h"
#include "ReadingSessionTracker.h"
#include "ReadingStats.h"
#include "ReadingStatsBookListActivity.h"
#include "ReadingStatsDaysActivity.h"
#include "ReadingStatsText.h"
#include "components/BookProgressPresentation.h"
#include "components/CardLayout.h"
#include "components/UITheme.h"
#include "components/themes/PanelMetrics.h"
#include "components/themes/TapTargets.h"
#include "fontIds.h"

namespace {

// "1h 23m" / "23m 45s" / "12s" — compact so a long row fits on the X3.
using BookProgressPresentation::formatPagesPerMinute;
using BookProgressPresentation::formatReadingDuration;

constexpr int kSparkDays = 30;
// The 30-day chart's value in TapTargets::screenActions().
constexpr int kChartTarget = 0;

}  // namespace

void ReadingStatsActivity::loadSummary() {
  ReadingStatsStore::Summary summary;
  std::vector<BookReadingStats> top;
  const auto result = READING_STATS.querySummary(summary, /*withIndex=*/true);
  if (result == ReadingStatsStore::ReadResult::Ok) {
    const size_t shown = std::min<size_t>(summary.index.size(), 3);
    if (READING_STATS.queryBooksAt(summary.index, 0, shown, summary.seq, top) != ReadingStatsStore::ReadResult::Ok) {
      top.clear();
    }
    for (BookReadingStats& book : top) book.days.clear();  // the card shows title and time only
    std::vector<ReadingStatsStore::IndexEntry>().swap(summary.index);
  }
  RenderLock lock(*this);
  summary_ = std::move(summary);
  topBooks_ = std::move(top);
  emptyText_ = noStatsText(result);
}

void ReadingStatsActivity::onEnter() {
  Activity::onEnter();
  loadSummary();
  requestUpdate();
}

void ReadingStatsActivity::openDays(const uint16_t focusDay) {
  startActivityForResult(std::make_unique<ReadingStatsDaysActivity>(renderer, mappedInput, focusDay),
                         [](const ActivityResult&) {});  // the manager redraws this screen on return
}

#if CP_TOUCH_UI
// The chart's bars share its width evenly, oldest on the left, as render() draws them.
uint16_t ReadingStatsActivity::chartDayAt(const int x, const int y) const {
  TapTargets::Set targets;
  if (!TapTargets::screenActions().snapshot(targets)) return 0;
  for (int i = 0; i < targets.count && i < TapTargets::kMaxTargets; ++i) {
    const TapTargets::Target& t = targets.items[i];
    if (t.value != kChartTarget || t.w <= 0 || t.h <= 0) continue;
    if (x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) continue;
    const uint16_t today = currentLocalDayIndex();
    const int bar = std::clamp((x - t.x) * kSparkDays / t.w, 0, kSparkDays - 1);
    const int day = static_cast<int>(today) - (kSparkDays - 1 - bar);
    return today != 0 && day > 0 ? static_cast<uint16_t>(day) : 0;
  }
  return 0;
}
#endif  // CP_TOUCH_UI

void ReadingStatsActivity::loop() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  // The day list, from its hint, or from a tap on the chart, on the day tapped. Only when there
  // are days to list, so the hint never lies.
  if (!summary_.globalDays.empty()) {
    if (mappedInput.wasPressed(MappedInputManager::frontStripPrevious())) {
      openDays(0);
      return;
    }
#if CP_TOUCH_UI
    int tapX = 0;
    int tapY = 0;
    if (mappedInput.hasTouch() && mappedInput.wasScreenTapped(tapX, tapY)) {
      const uint16_t day = chartDayAt(tapX, tapY);
      if (day != 0) {
        openDays(day);
        return;
      }
    }
#endif
  }
  // Confirm opens the all-books list when there's anything to drill into.
  // Suppressed when the store is empty so the button hint never lies.
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm) && summary_.bookCount > 0) {
    startActivityForResult(std::make_unique<ReadingStatsBookListActivity>(renderer, mappedInput),
                           [this](const ActivityResult&) {
                             // The list may have removed books.
                             loadSummary();
                             requestUpdate();
                           });
    return;
  }
  // If a reading session happens to be live, tick at most once per second so
  // "this session" moves visibly without hammering the e-ink panel.
  if (globalReadingSessionTracker().isActive()) {
    const uint32_t now = millis();
    if (now - lastLiveRefreshMs >= 1000) {
      lastLiveRefreshMs = now;
      requestUpdate();
    }
  }
}

void ReadingStatsActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, /*hasBottomHints=*/true, /*hasSideHints=*/false);

  renderer.clearScreen();

  GUI.drawHeader(renderer,
                 Rect{contentRect.x, contentRect.y + metrics.topPadding, contentRect.width, metrics.headerHeight},
                 tr(STR_READING_STATS), nullptr);

  const int startY = contentRect.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  CardLayout::Config cfg;
  cfg.outerMarginX = PanelMetrics::capped(metrics.verticalSpacing * 2, 4);
  CardLayout layout(renderer, contentRect, startY, cfg);

  auto& tracker = globalReadingSessionTracker();

  // ---- Live session card ----
  if (tracker.isActive()) {
    layout.card(tr(STR_READING_STATS_CURRENT_SESSION), [&](CardLayout::Body& b) {
      b.rowLR(tr(STR_READING_STATS_TOTAL_TIME), formatReadingDuration(tracker.getLiveSeconds()));
      b.rowLR(tr(STR_READING_STATS_PAGES), std::to_string(tracker.getLivePages()));
    });
  }

  // ---- All-time card ----
  layout.card(tr(STR_READING_STATS_TOTAL_TIME), [&](CardLayout::Body& b) {
    if (summary_.totalSeconds == 0) {
      b.centeredMessage(I18N.get(emptyText_));
      return;
    }

    // 4-cell stat grid: sessions / books / current streak / longest streak.
    // Streaks read "—" when the clock has never been wall-anchored.
    const uint16_t today = currentLocalDayIndex();
    const bool haveStreak = today != 0 && !summary_.globalDays.empty();
    const std::string curStreak = haveStreak
                                      ? std::to_string(ReadingStatsStore::currentStreakIn(summary_.globalDays, today))
                                      : std::string(tr(STR_READING_STATS_UNKNOWN));
    const std::string maxStreak =
        haveStreak ? std::to_string(ReadingStatsStore::longestStreakIn(summary_.globalDays, summary_.longestStreak))
                   : std::string(tr(STR_READING_STATS_UNKNOWN));
    b.statGrid({{{std::to_string(summary_.totalSessions), tr(STR_READING_STATS_SESSIONS)},
                 {std::to_string(summary_.bookCount), tr(STR_READING_STATS_BOOKS)},
                 {curStreak, tr(STR_READING_STATS_STREAK)},
                 {maxStreak, tr(STR_READING_STATS_LONGEST)}}});

    b.rowLR(tr(STR_READING_STATS_TOTAL_TIME), formatReadingDuration(summary_.totalSeconds));
    b.rowLR(tr(STR_READING_STATS_PAGES), std::to_string(summary_.totalPagesTurned));
    b.rowLR(tr(STR_READING_STATS_PAGES_PER_MIN),
            formatPagesPerMinute(summary_.totalPagesTurned, summary_.totalSeconds));
    // Only show the finished row once the user has actually finished a book —
    // otherwise it's just clutter saying "0".
    if (summary_.finishedBookCount > 0) {
      b.rowLR(tr(STR_BOOK_FINISHED), std::to_string(summary_.finishedBookCount));
    }
  });

  // ---- 30-day sparkline card ----
  // The chart's tap target is the card's full height under the bars, not the bars alone: they are
  // too thin a strip to aim a finger at.
  TapTargets::Recorder::Builder targets;
  const uint16_t today = currentLocalDayIndex();
  if (today != 0 && !summary_.globalDays.empty()) {
    const int cardTop = layout.cursorY();
    int chartX = 0;
    int chartWidth = 0;
    layout.card(tr(STR_READING_STATS_LAST_30D), [&](CardLayout::Body& b) {
      constexpr int kSparkHeight = 32;
      constexpr int kBarGap = 1;
      const int innerWidth = b.innerWidth();
      const int innerLeft = b.innerLeft();
      const int barWidth = std::max(2, (innerWidth - (kSparkDays - 1) * kBarGap) / kSparkDays);
      const int totalSpan = barWidth * kSparkDays + kBarGap * (kSparkDays - 1);
      const int sparkOriginX = innerLeft + (innerWidth - totalSpan) / 2;
      const int sparkOriginY = b.currentY();
      chartX = sparkOriginX;
      chartWidth = totalSpan;

      uint32_t maxSeconds = 1;
      for (int i = 0; i < kSparkDays; ++i) {
        const uint16_t d = (today > static_cast<uint16_t>(kSparkDays - 1 - i))
                               ? static_cast<uint16_t>(today - (kSparkDays - 1 - i))
                               : 0;
        const uint32_t s = ReadingStatsStore::secondsOn(summary_.globalDays, d);
        if (s > maxSeconds) maxSeconds = s;
      }

      renderer.drawLine(sparkOriginX, sparkOriginY + kSparkHeight, sparkOriginX + totalSpan,
                        sparkOriginY + kSparkHeight, true);
      for (int i = 0; i < kSparkDays; ++i) {
        const uint16_t d = (today > static_cast<uint16_t>(kSparkDays - 1 - i))
                               ? static_cast<uint16_t>(today - (kSparkDays - 1 - i))
                               : 0;
        const uint32_t s = ReadingStatsStore::secondsOn(summary_.globalDays, d);
        const int barX = sparkOriginX + i * (barWidth + kBarGap);
        const int h = s == 0 ? 1 : std::max<int>(2, (s * kSparkHeight) / maxSeconds);
        renderer.fillRect(barX, sparkOriginY + kSparkHeight - h, barWidth, h, true);
      }
      b.advance(kSparkHeight + 2);
    });
    targets.add(chartX, cardTop, chartWidth, layout.cursorY() - cardTop, kChartTarget);
  }
  // Every pass, so a chart this pass does not draw leaves no target behind.
  TapTargets::screenActions().record(targets);

  // ---- Top books card ----
  if (!topBooks_.empty()) {
    layout.card(tr(STR_READING_STATS_TOP_BOOKS), [&](CardLayout::Body& b) {
      const int ellipsisWidth = renderer.getTextWidth(UI_10_FONT_ID, "…");
      constexpr int kTitleGap = 8;
      const int innerLeft = b.innerLeft();
      const int innerRight = b.innerRight();
      // The cards do not page, so the list stops where the screen does.
      const int bottom = contentRect.y + contentRect.height - metrics.verticalSpacing;
      for (const auto& bk : topBooks_) {
        if (b.currentY() + b.rowStep() > bottom) break;
        const std::string time = formatReadingDuration(bk.totalSeconds);
        const int timeWidth = renderer.getTextWidth(UI_10_FONT_ID, time.c_str());
        renderer.drawText(UI_10_FONT_ID, innerRight - timeWidth, b.currentY(), time.c_str());

        std::string label = bk.title.empty() ? bk.docId : bk.title;
        const int maxLabelWidth = (innerRight - timeWidth - kTitleGap) - innerLeft;
        if (maxLabelWidth > 0 && renderer.getTextWidth(UI_10_FONT_ID, label.c_str()) > maxLabelWidth) {
          while (!label.empty() &&
                 renderer.getTextWidth(UI_10_FONT_ID, label.c_str()) + ellipsisWidth > maxLabelWidth) {
            utf8RemoveLastChar(label);
          }
          label += "…";
        }
        renderer.drawText(UI_10_FONT_ID, innerLeft, b.currentY(), label.c_str(), true, EpdFontFamily::BOLD);
        b.advance(b.rowStep());
      }
    });
  }

  const char* btn2 = summary_.bookCount == 0 ? "" : tr(STR_READING_STATS_BOOK_LIST);
  const char* btn3 = summary_.globalDays.empty() ? "" : tr(STR_READING_STATS_DAYS);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), btn2, btn3, "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer();
}
