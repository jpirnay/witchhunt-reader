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

std::string txt_source::hrefOf(const char* folder, const Range& range) {
  char state[8] = "";
  if (range.state == 1) {
    snprintf(state, sizeof(state), "h");
  } else if (range.state != 0) {
    snprintf(state, sizeof(state), "s%u", range.state);
  }
  char href[48];
  snprintf(href, sizeof(href), "%s/%lu-%lu%s.html", folder, static_cast<unsigned long>(range.begin),
           static_cast<unsigned long>(range.end), state);
  return href;
}

bool txt_source::parseHref(std::string_view href, Range& out) {
  if (href.starts_with("txt/")) {
    href.remove_prefix(4);
  } else if (href.starts_with("md/")) {
    href.remove_prefix(3);
  } else {
    return false;
  }
  Range range;
  if (!takeNumber(href, range.begin) || !href.starts_with('-')) return false;
  href.remove_prefix(1);
  if (!takeNumber(href, range.end) || range.end < range.begin) return false;
  if (href.starts_with('h')) {
    range.state = 1;
    href.remove_prefix(1);
  } else if (href.starts_with('s')) {
    uint32_t state = 0;
    href.remove_prefix(1);
    if (!takeNumber(href, state) || state > UINT16_MAX) return false;
    range.state = static_cast<uint16_t>(state);
  }
  if (href != ".html") return false;
  out = range;
  return true;
}
