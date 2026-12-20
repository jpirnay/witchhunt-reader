#include "BookProgressPresentation.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Txt.h>
#include <Xtc.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

#include "FinishedCoverMark.h"
#include "KOReaderDocumentId.h"
#include "ReadingStats.h"
#include "activities/reader/EpubProgressRecord.h"
#include "fontIds.h"

namespace BookProgressPresentation {
namespace {
// Compact "hours/minutes" formatter for progress status lines, e.g. "1h 20m"
// or "45m". Never shows "0m" — a sub-minute estimate rounds up to "1m".
std::string formatEtaShort(uint32_t totalSeconds) {
  const uint32_t h = totalSeconds / 3600;
  const uint32_t m = (totalSeconds % 3600) / 60;
  char buf[16];
  if (h > 0) {
    snprintf(buf, sizeof(buf), "%uh %02um", h, m);
  } else {
    snprintf(buf, sizeof(buf), "%um", m > 0 ? m : 1u);
  }
  return buf;
}

// The cached figures for a recent book (HomeActivity::onEnter() prefetched them), or null when the
// book has no history. Never reads the card: this runs from the themes' render().
const ReadingStatsStore::RecentSnapshot* historyOf(const RecentBook& book) {
  const auto* snapshot = READING_STATS.recent(KOReaderDocumentId::calculateFromFilename(book.path));
  return snapshot != nullptr && snapshot->known ? snapshot : nullptr;
}

// Pace-based "time to finish" suffix for a book, e.g. "~45m". Empty when the
// book is finished, has no progress data, or has too little history to estimate.
std::string bookEtaSuffix(const RecentBook& book, int progressPercent) {
  if (progressPercent < 0 || progressPercent >= 100) {
    return {};
  }
  const auto* history = historyOf(book);
  const ReadingStatsStore::SecondsPerPercent own =
      history != nullptr ? ReadingStatsStore::ownSecondsPerPercent(history->totalSeconds, history->progress)
                         : ReadingStatsStore::SecondsPerPercent{};
  const uint32_t etaSeconds =
      ReadingStatsStore::etaSeconds(own.known() ? own : READING_STATS.recentPooledPace(), 100 - progressPercent);
  if (etaSeconds == 0) {
    return {};
  }
  return "~" + formatEtaShort(etaSeconds);
}

// Finished: a black band across the foot of the cover with a white tick and the word, laid out by
// FinishedCoverMark. A white line above the band keeps it apart from dark cover art. UI_10 bold, not
// the cover labels' SMALL: SMALL has no bold face, and its thin regular strokes break up white on black.
void drawFinishedMark(const GfxRenderer& renderer, const Rect& coverRect) {
  constexpr int font = UI_10_FONT_ID;
  const char* const word = tr(STR_BOOK_FINISHED);
  const FinishedCoverMark::Layout mark =
      FinishedCoverMark::place({coverRect.x, coverRect.y, coverRect.width, coverRect.height},
                               {renderer.getLineHeight(font), renderer.getFontAscenderSize(font),
                                renderer.getTextWidth(font, word, EpdFontFamily::BOLD)});
  const FinishedCoverMark::Box& band = mark.band;
  if (band.width <= 0 || band.height <= 0) return;
  if (band.y - 1 > coverRect.y) renderer.fillRect(band.x, band.y - 1, band.width, 1, false);
  renderer.fillRect(band.x, band.y, band.width, band.height, true);

  const FinishedCoverMark::Box& tick = mark.tick;
  if (tick.width > 0) {
    // drawLine thickens downwards, so the strokes' top edges keep `stroke` px clear of the tick's foot.
    const int foot = tick.y + tick.height - mark.stroke;
    const int elbowX = tick.x + tick.width / 3;
    renderer.drawLine(tick.x, tick.y + (foot - tick.y) / 2 + 1, elbowX, foot, mark.stroke, false);
    renderer.drawLine(elbowX, foot, tick.x + tick.width - 1, tick.y, mark.stroke, false);
  }
  if (mark.showWord) renderer.drawText(font, mark.wordX, mark.wordY, word, false, EpdFontFamily::BOLD);
}
}  // namespace

int readPercent(const RecentBook& book) { return readPercent(book.path); }

int readPercent(const std::string& bookPath) {
  if (bookPath.empty()) {
    return -1;
  }

  std::string cachePath;
  int percentByteOffset = 0;  // byte index of the percent field in progress.bin

  if (FsHelpers::hasEpubExtension(bookPath)) {
    cachePath = Epub(bookPath, "/.crosspoint").getCachePath();
    percentByteOffset = 6;  // epub: [spineIdx(2), page(2), chapterPageCount(2), percent(1)]
  } else if (FsHelpers::hasXtcExtension(bookPath)) {
    cachePath = Xtc(bookPath, "/.crosspoint").getCachePath();
    percentByteOffset = 4;  // xtc: [page(4), percent(1)]
  } else if (FsHelpers::hasTxtExtension(bookPath) || FsHelpers::hasMarkdownExtension(bookPath)) {
    cachePath = Txt(bookPath, "/.crosspoint").getCachePath();
    percentByteOffset = 6;  // txt: [page(2), offset(4), percent(1)]
  } else {
    return -1;
  }

  FsFile progressFile;
  if (!Storage.openFileForRead("UIT", cachePath + "/progress.bin", progressFile)) {
    return -1;
  }

  uint8_t data[7];
  const int dataSize = progressFile.read(data, 7);
  const bool fromCrossPoint =
      FsHelpers::hasEpubExtension(bookPath) && progressFile.size() == EpubProgressRecord::kCrossPointSize;
  progressFile.close();

  if (dataSize < percentByteOffset + 1 || fromCrossPoint) {
    return -1;  // old format (or pre-render placeholder, or CrossPoint's) without the percent byte
  }

  int percent = static_cast<int>(data[percentByteOffset]);
  if (percent > 100) percent = 100;
  return percent;
}

void drawIndicator(const GfxRenderer& renderer, Rect coverRect, int progressPercent) {
  if (progressPercent <= 0) {
    return;  // unread or no data — no indicator
  }

  if (progressPercent >= 100) {
    drawFinishedMark(renderer, coverRect);
    return;
  }

  // In progress: a bar along the bottom edge, black outline + black fill on a
  // white halo so the empty portion stays visible over dark art.
  constexpr int barH = 5;
  const int barX = coverRect.x + 3;
  const int barW = coverRect.width - 6;
  const int barY = coverRect.y + coverRect.height - barH - 3;
  if (barW < 6) {
    return;
  }
  renderer.fillRect(barX - 1, barY - 1, barW + 2, barH + 2, false);
  renderer.drawRect(barX, barY, barW, barH, true);
  const int fillW = (barW - 2) * progressPercent / 100;
  if (fillW > 0) {
    renderer.fillRect(barX + 1, barY + 1, fillW, barH - 2, true);
  }
}

std::string formatStatus(const RecentBook& book, int progressPercent) {
  if (progressPercent < 0) {
    return {};
  }
  std::string line = std::to_string(progressPercent) + "%";
  const std::string eta = bookEtaSuffix(book, progressPercent);
  if (!eta.empty()) {
    line += " · " + eta;
  }
  return line;
}

void drawBadge(const GfxRenderer& renderer, Rect coverRect, const RecentBook& book, int progressPercent,
               const std::string& history) {
  if (progressPercent < 0 && history.empty()) {
    return;
  }
  // Stacked pill: percent, then the pace-based ETA, then -- when the caller had no room for it
  // under the cover -- the compact reading history. Short lines stacked read narrower than one
  // long "62% · ~45m" string. Any of them may be empty and is then skipped.
  const std::string percent = progressPercent >= 0 ? std::to_string(progressPercent) + "%" : std::string{};
  const std::string eta = progressPercent >= 0 ? bookEtaSuffix(book, progressPercent) : std::string{};
  const std::string* const candidates[] = {&percent, &eta, &history};
  const std::string* lines[3];
  int lineCount = 0;
  int textW = 0;
  for (const std::string* line : candidates) {
    if (line->empty()) continue;
    lines[lineCount++] = line;
    textW = std::max(textW, renderer.getTextWidth(SMALL_FONT_ID, line->c_str()));
  }

  constexpr int inset = 6;  // clear the cover's rounded corner + selection ring
  constexpr int padX = 6;
  constexpr int padY = 3;
  constexpr int lineGap = 1;
  const int textH = renderer.getLineHeight(SMALL_FONT_ID);
  const int badgeW = textW + 2 * padX;
  const int badgeH = textH * lineCount + lineGap * (lineCount - 1) + 2 * padY;
  const int badgeX = coverRect.x + coverRect.width - badgeW - inset;
  const int badgeY = coverRect.y + inset;

  // White fill + black frame + black text: self-contained contrast on any cover
  // corner (the white background guarantees the black text stays legible, the
  // frame separates the pill from light artwork).
  renderer.fillRoundedRect(badgeX, badgeY, badgeW, badgeH, 4, Color::White);
  renderer.drawRoundedRect(badgeX, badgeY, badgeW, badgeH, 1, 4, true);
  for (int i = 0; i < lineCount; ++i) {
    const int w = renderer.getTextWidth(SMALL_FONT_ID, lines[i]->c_str());
    renderer.drawText(SMALL_FONT_ID, badgeX + (badgeW - w) / 2, badgeY + padY + i * (textH + lineGap),
                      lines[i]->c_str(), true);
  }
}

void formatReadingDuration(const uint32_t totalSeconds, char* out, const size_t outSize) {
  const uint32_t h = totalSeconds / 3600;
  const uint32_t m = (totalSeconds % 3600) / 60;
  const uint32_t s = totalSeconds % 60;
  if (h > 0) {
    snprintf(out, outSize, "%uh %02um", h, m);
  } else if (m > 0) {
    snprintf(out, outSize, "%um %02us", m, s);
  } else {
    snprintf(out, outSize, "%us", s);
  }
}

std::string formatReadingDuration(const uint32_t totalSeconds) {
  char buf[24];
  formatReadingDuration(totalSeconds, buf, sizeof(buf));
  return buf;
}

std::string formatPagesPerMinute(const uint32_t pages, const uint32_t seconds) {
  if (seconds < 60 || pages == 0) {
    return tr(STR_READING_STATS_UNKNOWN);
  }
  const uint32_t tenths = ReadingStatsStore::pagesPerMinuteTenths(pages, seconds);
  char buf[16];
  snprintf(buf, sizeof(buf), "%u.%u", static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
  return buf;
}

std::string formatTimeAgo(const char* span) {
  char buf[64];
  snprintf(buf, sizeof(buf), tr(STR_TIME_AGO), span);
  return buf;
}

std::string formatLastRead(time_t epoch) {
  if (epoch == 0 || !HalClock::isSynced()) {
    return {};
  }
  const time_t now = HalClock::now();
  const uint32_t delta = now > epoch ? static_cast<uint32_t>(now - epoch) : 0;
  if (delta < 60) {
    return tr(STR_TIME_JUST_NOW);
  }
  const uint32_t days = delta / 86400;
  if (days < 30) {
    char span[12];
    if (days > 0) {
      snprintf(span, sizeof(span), "%ud", static_cast<unsigned>(days));
    } else if (delta >= 3600) {
      snprintf(span, sizeof(span), "%uh", static_cast<unsigned>(delta / 3600));
    } else {
      snprintf(span, sizeof(span), "%um", static_cast<unsigned>(delta / 60));
    }
    return formatTimeAgo(span);
  }
  char buf[24];
  struct tm t{};
  localtime_r(&epoch, &t);
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  return buf;
}

std::string historyLine(const RecentBook& book) {
  const auto* stats = historyOf(book);
  if (stats == nullptr || stats->totalSeconds == 0) {
    return {};
  }

  char buf[64];  // a Cyrillic or Greek letter is two bytes
  snprintf(buf, sizeof(buf), tr(STR_STATS_READ_FORMAT), formatReadingDuration(stats->totalSeconds).c_str());
  std::string line = buf;

  // Days the book was opened on, not sittings. Sessions counts every open, so a glance inflates
  // it and "69 sittings" says nothing; days says how long you have been living with the book,
  // which is the thing you can feel.
  //
  // dayIndex 0 is the bucket for sessions recorded while the clock was not wall-anchored. Those
  // are real reading but belong to no known day, so they are excluded -- and on a device whose
  // clock has never synced that leaves nothing to say, so the clause is dropped rather than
  // claiming zero days. (The scan already dropped the undated buckets.)
  const size_t knownDays = stats->knownDays;
  if (knownDays > 0) {
    snprintf(buf, sizeof(buf), knownDays == 1 ? tr(STR_STATS_DAY_ONE) : tr(STR_STATS_DAYS_FORMAT),
             static_cast<unsigned>(knownDays));
    line += " ";
    line += buf;
  }
  // Dropped rather than shown as unknown: a clock that has never synced would otherwise put
  // "last read: never" under a book finished yesterday.
  const std::string last = formatLastRead(stats->lastReadEpoch);
  if (!last.empty()) {
    snprintf(buf, sizeof(buf), tr(STR_STATS_LAST_FORMAT), last.c_str());
    line += " - ";
    line += buf;
  }
  return line;
}

std::string historyLineCompact(const RecentBook& book) {
  const auto* stats = historyOf(book);
  if (stats == nullptr || stats->totalSeconds == 0) {
    return {};
  }

  std::string line = formatReadingDuration(stats->totalSeconds);
  const size_t knownDays = stats->knownDays;
  if (knownDays > 0) {
    char buf[16];
    snprintf(buf, sizeof(buf), " · %ud", static_cast<unsigned>(knownDays));
    line += buf;
  }
  return line;
}

}  // namespace BookProgressPresentation
