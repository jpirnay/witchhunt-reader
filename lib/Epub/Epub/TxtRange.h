#pragma once

#include <TextSource.h>

#include <string>
#include <string_view>

namespace txt_source {

// The spine item of a text book. Its href says all of it, so book.bin keeps its format.
using Range = TextSpine;

// "txt/<begin>-<end>.html", with an h before the dot where it is titled (kTxtTitled).
std::string hrefOf(const Range& range);
// False when `href` is not one of hrefOf()'s.
bool parseHref(std::string_view href, Range& out);

}  // namespace txt_source
