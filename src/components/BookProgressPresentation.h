#pragma once

#include <string>

#include "GfxRenderer.h"
#include "RecentBooksStore.h"
#include "components/themes/BaseTheme.h"  // Rect

// Reading-progress presentation for a book: where the percentage comes from, how the
// pace-based estimate is worded, and what the two cover overlays look like.
//
// Split out of UITheme, which selects and owns the look-and-feel and should not also know
// about document IDs, the on-SD progress cache or the reading-stats layer. The themes call
// in here directly, so nothing in the theme stack has to reach back up into UITheme for a
// number that has nothing to do with theming.
//
// Free functions, no state: there is nothing to keep between calls, and a class here would
// cost an object for the sake of a namespace.
namespace BookProgressPresentation {

// Overall progress percent (0..100) for a recent book, read from its cached progress.bin.
// Cheap: derives the cache path from the book path, no book parsing. Returns -1 when the
// book was never opened or the percent byte isn't written yet.
int readPercent(const RecentBook& book);
// The same for any book by path, recent or not -- the book browser's Details view asks it for
// each row it draws.
int readPercent(const std::string& bookPath);

// Draws a reading-progress overlay directly on a cover thumbnail: a thin bar along the
// bottom edge while in progress (1..99%), a black band across the foot with a tick and
// "Finished" when finished (100%; FinishedCoverMark), and nothing for unread books (0% / <0).
// Drawn with a white halo so it stays legible over any cover art on the 1-bit display.
// `coverRect` is the cover frame including its 1px border.
void drawIndicator(const GfxRenderer& renderer, Rect coverRect, int progressPercent);

// Compact progress/ETA status string for a recent book, e.g. "62% · ~45m" — the percentage
// plus a pace-based time-to-finish estimate from the reading-stats layer. The ETA suffix is
// dropped when the book is finished or when there's too little history to project a
// meaningful pace. The "~<time>" form is intentionally language-neutral (no translation
// string needed). Returns "" when the book has no progress data (progressPercent < 0).
std::string formatStatus(const RecentBook& book, int progressPercent);

// Draws formatStatus()'s content as a filled pill badge inset into the top-right corner of a
// cover. Used where the cover is large enough to carry an overlaid label (e.g. the carousel
// centre cover). `history` is an optional extra line underneath -- historyLineCompact() for a
// layout that has no room for the history under the cover. Draws nothing when there is neither
// progress data nor history.
void drawBadge(const GfxRenderer& renderer, Rect coverRect, const RecentBook& book, int progressPercent,
               const std::string& history = {});

// "3h 07m" / "45m 30s" / "12s". The single spelling of a reading duration, shared by the home
// themes and the two reading-stats screens -- two spellings of the same number read as two
// different numbers. Moved here from the copies in ReadingStatsActivity and
// ReadingStatsBookDetailActivity, which were byte-identical; behaviour is unchanged.
std::string formatReadingDuration(uint32_t totalSeconds);
// The same into `out`, for a list row provider that formats on the render task without allocating.
void formatReadingDuration(uint32_t totalSeconds, char* out, size_t outSize);

// An estimate of a time to come: "~45m", "~1h 05m". Never "~0m": less than a minute is a minute. Shared by the covers'
// time to finish and the status bar's time left.
std::string formatTimeLeft(uint32_t seconds);

// Pages per minute to a tenth ("1.4"), or the "unknown" word below a minute of reading or with no page turned, so a
// handful of seconds does not read as "120.0". Shared by the two reading-stats screens.
std::string formatPagesPerMinute(uint32_t pages, uint32_t seconds);

// "5m ago" in the interface language, from a span in the unit letters of formatReadingDuration() ("5m", "2d 3h").
std::string formatTimeAgo(const char* span);

// "just now" / "5m ago" / "3d ago", falling back to an absolute date past a month. Empty when
// the epoch is unknown or the clock has never been wall-anchored, so the caller draws nothing
// rather than claiming a book was last read at the epoch.
std::string formatLastRead(time_t epoch);

// A book's reading history in one line, e.g. "Read 3h 18m over 5 days - last 6m ago".
//
// What you have put INTO a book, where formatStatus() covers what is left of it. Counts days
// the book was actually opened on rather than times it was opened, because a ten second glance
// is not a reading session. Empty for a book with no history, so the caller draws nothing
// rather than a row of zeroes.
std::string historyLine(const RecentBook& book);

// The same history for a column too narrow to hold a sentence: "3h 18m · 5d", or just the
// duration when no dated sessions are on record. Digits and unit letters only, so it needs no
// translation string and no room for one -- the same reasoning as the "~45m" in formatStatus().
std::string historyLineCompact(const RecentBook& book);

}  // namespace BookProgressPresentation
