#pragma once

#include <cstddef>
#include <cstdio>

// The status bar's page counter and book percentage as one text, free of Arduino so the host can test it
// (test/status_bar_progress_text). BaseTheme::drawStatusBar() draws it.
namespace StatusBarProgressText {

struct Parts {
  bool counter = false;      // the page counter is switched on
  bool percentage = false;   // the book percentage is
  int page = 0;              // 1-based
  int pageCount = 0;         // 0: a chapter without pages, which has no counter
  bool approximate = false;  // pageCount is an estimate from the chapter's bytes: "~" says that it will firm up
  int percent = 0;
};

// Writes the text to `out`, an empty one where there is nothing to show.
inline void format(char* out, const size_t size, const Parts& parts) {
  if (size == 0) return;
  out[0] = '\0';
  const char* const prefix = parts.approximate ? "~" : "";
  const bool counter = parts.counter && parts.pageCount > 0;
  if (counter && parts.percentage) {
    snprintf(out, size, "%d/%s%d  %d%%", parts.page, prefix, parts.pageCount, parts.percent);
  } else if (parts.percentage) {
    snprintf(out, size, "%d%%", parts.percent);
  } else if (counter) {
    snprintf(out, size, "%d/%s%d", parts.page, prefix, parts.pageCount);
  }
}

}  // namespace StatusBarProgressText
