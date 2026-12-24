#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace txt_source {

// A TXT's spine item: its bytes in the file. Its href says all of it, so book.bin keeps its format.
struct Range {
  uint32_t begin = 0;
  uint32_t end = 0;
  bool titled = false;  // its first line with text is the chapter's heading
};

// "txt/<begin>-<end>.html", with an h before the dot where it is titled.
std::string hrefOf(const Range& range);
// False when `href` is not one of hrefOf()'s.
bool parseHref(std::string_view href, Range& out);

}  // namespace txt_source
