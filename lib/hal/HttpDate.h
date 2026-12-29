#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

/// The time from a web server's answer, for a network that lets no NTP through (HalClock::syncNtp()). Pure, so the
/// reading of the header is host-tested (test/http_date).
namespace http_date {

/// Days from 1970-01-01 to a date of the Gregorian calendar.
constexpr int64_t daysSinceEpoch(const int year, const int month, const int day) {
  // Years count from March, so the leap day is a year's last.
  const int y = month <= 2 ? year - 1 : year;
  const int dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
  return int64_t{365} * y + y / 4 - y / 100 + y / 400 + dayOfYear - 719468;
}

/// "Sun, 06 Nov 1994 08:49:37 GMT", the one form a server may send (RFC 9110, 5.6.7), as seconds since 1970; 0 for
/// anything else.
constexpr int64_t parse(const std::string_view s) {
  constexpr std::string_view kShape = "Aaa, 00 Aaa 0000 00:00:00 GMT";
  if (s.size() != kShape.size()) return 0;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (kShape[i] == '0') {
      if (c < '0' || c > '9') return 0;
    } else if (i < 3 || (i >= 8 && i < 11)) {
      if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return 0;
    } else if (c != kShape[i]) {
      return 0;
    }
  }
  const auto two = [&s](const size_t at) { return (s[at] - '0') * 10 + (s[at + 1] - '0'); };

  constexpr std::string_view kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int month = 0;
  for (int m = 0; m < 12; ++m) {
    if (kMonths.substr(static_cast<size_t>(m) * 3, 3) == s.substr(8, 3)) month = m + 1;
  }
  const int day = two(5);
  const int year = two(12) * 100 + two(14);
  const int hour = two(17);
  const int minute = two(20);
  const int second = two(23);
  // 60 is a leap second.
  if (month == 0 || day < 1 || day > 31 || year < 1970 || hour > 23 || minute > 59 || second > 60) return 0;
  return daysSinceEpoch(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

/// Reads an answer's head as it arrives, a line at a time, and holds one line of it.
class HeadReader {
 public:
  /// Takes the next character. Returns false once the head is over or cannot give a time: read no further.
  bool feed(const char c) {
    if (over_) return false;
    if (c != '\n') {
      // A longer line is cut: none of the three read here is longer.
      if (length_ < sizeof(line_)) line_[length_++] = c;
      return true;
    }
    takeLine(std::string_view{line_, length_});
    length_ = 0;
    return !over_;
  }

  /// The server's time, when the whole head was read and it may be believed; else 0.
  /// - The status has to be 204, which the address asked answers with: a hotel's sign-in page in its place comes with
  ///   200 or a redirect, and with the clock of the hotel's router.
  /// - An answer out of a cache (Age) carries the time it was put there.
  int64_t epoch() const { return over_ && status204_ && !cached_ ? date_ : 0; }

 private:
  void takeLine(std::string_view line) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (firstLine_) {
      firstLine_ = false;
      // "HTTP/1.1 204 No Content"
      status204_ = line.starts_with("HTTP/1.") && line.size() >= 12 && line.substr(8, 4) == " 204";
      if (!status204_) over_ = true;
      return;
    }
    if (line.empty()) {
      over_ = true;
    } else if (const std::string_view date = valueOf(line, "date:"); !date.empty()) {
      date_ = parse(date);
    } else if (const std::string_view age = valueOf(line, "age:"); !age.empty()) {
      cached_ = age != "0";
    }
  }

  /// The value of `line` when its name is `name` (lower case, with the colon), without the blanks around it.
  static std::string_view valueOf(std::string_view line, const std::string_view name) {
    if (line.size() < name.size()) return {};
    for (size_t i = 0; i < name.size(); ++i) {
      const char c = line[i];
      if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != name[i]) return {};
    }
    line.remove_prefix(name.size());
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    return line;
  }

  char line_[48] = {};
  size_t length_ = 0;
  int64_t date_ = 0;
  bool firstLine_ = true;
  bool status204_ = false;
  bool cached_ = false;
  bool over_ = false;
};

}  // namespace http_date
