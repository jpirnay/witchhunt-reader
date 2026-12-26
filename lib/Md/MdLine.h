#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// What a line of Markdown starts. The scan (MdScan) and the writer (MdHtmlWriter) both go by what is in this file and
// by nothing else: where they disagreed, a heading would have a TOC entry and no place, or a chapter show as code.
// The grammar is CommonMark's in the parts that take one look at one line (docs/future_work/md-pipeline.md). Allocates
// nothing; every view points into the line.

enum class MdBlock : uint8_t {
  Blank,
  Text,
  Heading,   // # to ######
  Rule,      // --- *** ___
  Fence,     // ``` or ~~~, three or more
  Quote,     // >
  Bullet,    // - * +
  Numbered,  // 1. or 1), of up to three digits
  TableRow,  // |
};

struct MdLine {
  MdBlock block = MdBlock::Blank;
  uint16_t column = 0;         // of its first character that is not space; a tab goes to the next stop of four
  uint16_t contentColumn = 0;  // of an item's content; 0 for a quote's, whose columns are counted anew
  uint16_t number = 0;         // a heading's level, a fence's length, an item's number
  char mark = 0;               // what a fence is made of
  std::string_view text;       // from its first character that is not space
  std::string_view content;    // of a heading, a quote or an item, without the marks

  // How many quote marks and list markers of one line count: the rest is text.
  static constexpr int kMaxMarks = 8;
  // Set in this far a line is no heading and no rule.
  static constexpr int kCodeIndent = 4;

  // `column` is where in its line the text given begins.
  static MdLine classify(std::string_view line, uint16_t column = 0);

  [[nodiscard]] bool holdsBlocks() const {
    return block == MdBlock::Quote || block == MdBlock::Bullet || block == MdBlock::Numbered;
  }
  // What the line starts behind its quote marks and list markers. `quotes` is given the number of the former.
  [[nodiscard]] MdLine innermost(int* quotes) const;
  // Of a whole line: a heading with a TOC entry, and a name in the HTML. Not one in a quote or an item.
  [[nodiscard]] bool inToc() const { return block == MdBlock::Heading && column < kCodeIndent; }
  // | --- | :-: |, with or without the pipes at its ends.
  [[nodiscard]] bool isTableSeparator() const;
  // Whether a block of code begins here. `whole`: the line is all there. Of a longer one nobody has seen whether a
  // ``` closes it again, and 1 KB is no name of a language: it is code in one line, ```{...}```.
  [[nodiscard]] bool opensFence(bool whole) const;
};

// The space at the ends of `text`: a space or a tab. A line end is none of a line.
std::string_view mdTrimmed(std::string_view text);

// Takes out of the start of a line what editors pad a table with: more than four spaces in a row, as many as a list's
// marker counts, and more than three dashes in a line that is nothing yet but the marks under a header. Space at the
// line's start stays. Returns the bytes left; `at`, a place behind a space or 0, moves along.
size_t mdWithoutPadding(char* line, size_t length, size_t& at);

// A block of code between fences, the one thing that reaches over blank lines and decides what a line is.
class MdFence {
 public:
  enum class Says : uint8_t {
    Code,
    End,
    Outside,  // the quote it is in ended before it, and the line is read as any other
  };

  MdFence() = default;
  // `line` is its first line, a Fence, `quotes` the number of quote marks before it.
  MdFence(const MdLine& line, int quotes)
      : mark_(line.mark),
        length_(static_cast<uint8_t>(line.number)),
        quotes_(static_cast<uint8_t>(quotes)),
        column_(line.column) {}

  // The open fence a range starts in (TextSpine::state), 0 for none. One in a quote is not carried, as the quote is
  // not.
  static MdFence fromState(uint16_t state);
  [[nodiscard]] uint16_t state() const;

  [[nodiscard]] bool isOpen() const { return length_ != 0; }
  // Where it is set in to: as much space goes from each line of its code.
  [[nodiscard]] uint16_t column() const { return column_; }
  // What `line` is, which comes while this is open. Takes the quote marks off it.
  Says read(std::string_view& line) const;

 private:
  char mark_ = 0;
  uint8_t length_ = 0;
  uint8_t quotes_ = 0;
  uint16_t column_ = 0;
};
