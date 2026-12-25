#include "TxtRange.h"

#include <cstdio>

namespace {

// Reads a decimal number off the front of `text`. False when there is none or it does not fit. Not std::from_chars,
// which nothing else here uses and which costs most of 1 KB of flash.
bool takeNumber(std::string_view& text, uint32_t& out) {
  uint64_t value = 0;
  size_t digits = 0;
  while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9') {
    value = value * 10 + static_cast<uint32_t>(text[digits++] - '0');
    if (value > UINT32_MAX) return false;
  }
  text.remove_prefix(digits);
  out = static_cast<uint32_t>(value);
  return digits != 0;
}

}  // namespace

std::string txt_source::hrefOf(const Range& range) {
  char href[40];
  snprintf(href, sizeof(href), "txt/%lu-%lu%s.html", static_cast<unsigned long>(range.begin),
           static_cast<unsigned long>(range.end), range.state != 0 ? "h" : "");
  return href;
}

bool txt_source::parseHref(std::string_view href, Range& out) {
  if (!href.starts_with("txt/")) return false;
  href.remove_prefix(4);
  Range range;
  if (!takeNumber(href, range.begin) || !href.starts_with('-')) return false;
  href.remove_prefix(1);
  if (!takeNumber(href, range.end) || range.end < range.begin) return false;
  range.state = href.starts_with('h') ? 1 : 0;
  href.remove_prefix(range.state);
  if (href != ".html") return false;
  out = range;
  return true;
}
