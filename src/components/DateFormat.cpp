#include "components/DateFormat.h"

#include <cstdio>
#include <string_view>

namespace DateFormat {

void fill(char* out, const size_t size, const char* format, const Parts& parts) {
  if (size == 0) return;
  char day[12];
  char day2[12];
  char month[12];
  char month2[12];
  char year[12];
  snprintf(day, sizeof(day), "%d", parts.day);
  snprintf(day2, sizeof(day2), "%02d", parts.day);
  snprintf(month, sizeof(month), "%d", parts.month);
  snprintf(month2, sizeof(month2), "%02d", parts.month);
  snprintf(year, sizeof(year), "%d", parts.year);
  const struct {
    std::string_view name;
    std::string_view value;
  } fields[] = {{"{weekday}", parts.weekday}, {"{d}", day},    {"{dd}", day2}, {"{m}", month}, {"{mm}", month2},
                {"{month}", parts.monthName}, {"{year}", year}};

  size_t used = 0;
  // Copies `text`; false when it had to be cut.
  const auto append = [&](std::string_view text) {
    const size_t room = size - 1 - used;
    const bool fits = text.size() <= room;
    if (!fits) {
      size_t end = room;
      while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
      text = text.substr(0, end);
    }
    used += text.copy(out + used, text.size());
    return fits;
  };

  std::string_view rest = format;
  bool fits = true;
  while (fits && !rest.empty()) {
    size_t taken = 0;
    if (rest.front() == '{') {
      for (const auto& field : fields) {
        if (rest.substr(0, field.name.size()) != field.name) continue;
        fits = append(field.value);
        taken = field.name.size();
        break;
      }
    }
    if (taken == 0) {
      // Text up to the next brace, a brace that names no part included.
      const size_t next = rest.find('{', 1);
      taken = next == std::string_view::npos ? rest.size() : next;
      fits = append(rest.substr(0, taken));
    }
    rest.remove_prefix(taken);
  }
  out[used] = '\0';
}

}  // namespace DateFormat
