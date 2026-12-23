#pragma once

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <system_error>

namespace txt_source {

// A TXT's spine item: its bytes in the file. Its href says all of it, so book.bin keeps its format.
struct Range {
  uint32_t begin = 0;
  uint32_t end = 0;
  bool titled = false;  // its first line with text is the chapter's heading
};

inline std::string hrefOf(const Range& range) {
  char href[40];
  snprintf(href, sizeof(href), "txt/%lu-%lu%s.html", static_cast<unsigned long>(range.begin),
           static_cast<unsigned long>(range.end), range.titled ? "h" : "");
  return href;
}

// False when `href` is not one of hrefOf()'s.
inline bool parseHref(std::string_view href, Range& out) {
  constexpr std::string_view kHrefStart = "txt/";
  constexpr std::string_view kHrefEnd = ".html";
  if (!href.starts_with(kHrefStart) || !href.ends_with(kHrefEnd)) return false;
  href.remove_prefix(kHrefStart.size());
  if (href.size() < kHrefEnd.size()) return false;
  href.remove_suffix(kHrefEnd.size());
  Range range;
  const char* const end = href.data() + href.size();
  const auto begin = std::from_chars(href.data(), end, range.begin);
  if (begin.ec != std::errc{} || begin.ptr == end || *begin.ptr != '-') return false;
  const auto last = std::from_chars(begin.ptr + 1, end, range.end);
  if (last.ec != std::errc{} || range.end < range.begin) return false;
  const std::string_view rest(last.ptr, static_cast<size_t>(end - last.ptr));
  if (!rest.empty() && rest != "h") return false;
  range.titled = !rest.empty();
  out = range;
  return true;
}

}  // namespace txt_source
