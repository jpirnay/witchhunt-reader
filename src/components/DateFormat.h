#pragma once

#include <cstddef>

// A date in the order the interface language writes it. The language's own string (STR_DATE_FORMAT,
// STR_DATE_FORMAT_YEAR) names the parts, so a translation can put them in any order, which printf's
// arguments would not allow; a name it misspells shows as text and reads no argument.
//
// Pure, run on the host over every translation (test/date_format).
namespace DateFormat {

struct Parts {
  const char* weekday = "";
  int day = 0;
  int month = 0;  // from 1
  const char* monthName = "";
  int year = 0;
};

// Writes `format` to `out` with its parts filled in: {weekday}, {year}, {month} (its name), and the
// day and the month as numbers, {d} and {m}, or {dd} and {mm} for two digits always. What does not
// fit is left off after a whole character; `out` is always terminated (size > 0).
void fill(char* out, size_t size, const char* format, const Parts& parts);

}  // namespace DateFormat
