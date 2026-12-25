#pragma once

#include <cstddef>
#include <string_view>

// The marks inside a paragraph, a heading or a table cell: emphasis, code, links, pictures, escapes. The rules are
// those of the MdParser this replaces, and CommonMark's where one look ahead settles it: a mark needs its second one,
// with no space on its inner side, or it is text. Allocates nothing.
namespace MdInline {

class Out {
 public:
  virtual void text(std::string_view bytes) = 0;
  // <b> <i> <del> <code> and <br/>. They nest, however the marks cross.
  virtual void tag(std::string_view tag) = 0;

 protected:
  ~Out() = default;
};

// A line of the text that the next one breaks after ends in this, where the file has two spaces.
inline constexpr char kBreak = '\v';

// `text` may hold several lines. A code span, a link and emphasis reach over their ends, but not over that of `text`.
void write(std::string_view text, Out& out);

// The text without its marks, up to `size` bytes of it, cut between characters. Returns the length.
size_t plain(std::string_view text, char* out, size_t size);

}  // namespace MdInline
