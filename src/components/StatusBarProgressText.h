#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdio>

// The status bar's page counter, book percentage and time left as one text, free of Arduino so the host can test it
// (test/status_bar_progress_text). BaseTheme::drawStatusBar() draws it.
namespace StatusBarProgressText {

// Room for every part at its longest.
inline constexpr size_t kMaxSize = 48;

struct Parts {
  bool counter = false;      // the page counter is switched on
  bool percentage = false;   // the book percentage is
  int page = 0;              // 1-based
  int pageCount = 0;         // 0: a chapter without pages, which has no counter
  bool approximate = false;  // pageCount is an estimate from the chapter's bytes: "~" says that it will firm up
  int percent = 0;
  const char* timeLeft = "";  // "~12m"; empty: switched off, or not known yet
};

// Writes the text to `out`, an empty one where there is nothing to show.
inline void format(char* out, const size_t size, const Parts& parts) {
  if (size == 0) return;
  out[0] = '\0';
  size_t used = 0;
  // Takes what snprintf() would have written. A text too long for `out` ends where it is full.
  const auto wrote = [&](const int length) { used = length < 0 ? used : std::min(used + length, size - 1); };
  const auto gap = [&] { return used > 0 ? "  " : ""; };
  if (parts.counter && parts.pageCount > 0) {
    wrote(snprintf(out, size, "%d/%s%d", parts.page, parts.approximate ? "~" : "", parts.pageCount));
  }
  if (parts.percentage) wrote(snprintf(out + used, size - used, "%s%d%%", gap(), parts.percent));
  if (parts.timeLeft[0] != '\0') wrote(snprintf(out + used, size - used, "%s%s", gap(), parts.timeLeft));
}

}  // namespace StatusBarProgressText
