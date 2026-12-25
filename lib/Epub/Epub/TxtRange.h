#pragma once

#include <TextSource.h>

#include <string>
#include <string_view>

namespace txt_source {

// The spine item of a text book. Its href says all of it, so book.bin keeps its format.
using Range = TextSpine;

// "<folder>/<begin>-<end>.html", `folder` the format's (TextFormat::hrefFolder). Before the dot is its state where it
// has one: h for 1, which is a TXT's title line (kTxtTitled), else s and the number.
std::string hrefOf(const char* folder, const Range& range);
// False when `href` is not one of hrefOf()'s.
bool parseHref(std::string_view href, Range& out);

}  // namespace txt_source
