#pragma once

#include <cstdint>

// The reader's Paragraph Indent, in the order the setting stores it (CrossPointSettings::PARAGRAPH_INDENT asserts it
// matches). FromBook, Book's Style, is the default: the book's text-indent, and two ems where the book sets none and
// Extra Paragraph Spacing is off (not on <pre>). The others count character cells from the paragraph's font.
enum class ParagraphIndent : uint8_t { None = 0, OneChar, TwoChars, ThreeChars, FourChars, FromBook };

// The fixed steps, None to TwoEm: every option but Book's Style.
constexpr uint8_t kParagraphIndentFixedSteps = static_cast<uint8_t>(ParagraphIndent::FromBook);

// What decides a paragraph's first-line indent, read off its block when it is laid out.
struct IndentInputs {
  // The book's CSS sets a text-indent, 0 included, and its size in pixels.
  bool bookDefined = false;
  int16_t bookPx = 0;
  // The indent is a span's margin-left, the shape of a poem's line, not the paragraph's own (BlockStyle).
  bool spanIndent = false;
  // The block goes on with its paragraph after a <br>.
  bool brContinuation = false;
  // Justified, or aligned to the start of the line: the left, the right in a right-to-left paragraph.
  bool startAligned = false;
  // A body paragraph: not a heading, a list item, a table cell or <pre>, nor a block inside one.
  bool bodyParagraph = false;
  // <pre> or a block inside one: laid out line by line as the book wrote it, so no indent but the book's own.
  bool preformatted = false;
  // A list item or a block inside one.
  bool listItem = false;
  // A float or a drop cap sits beside the first lines.
  bool besideFloat = false;
  bool extraParagraphSpacing = false;
};

struct ResolvedIndent {
  int16_t px = 0;
  bool defined = false;  // false: no indent at all (BlockStyle::textIndentDefined)
};

// The first-line indent a block is laid out with, for the reader's `setting` and the block's font em of `emPx`.
//
// Book's Style is the book's indent, else two ems on a justified or start-aligned block that does not go on after a
// <br>, as long as Extra Paragraph Spacing is off and no float sits beside it: the rule from before the setting, list
// items included, but not on <pre>, where it shifted a code block's or a verse's first line against the rest. A fixed
// step replaces the book's indent, positive or zero, on a body paragraph that is justified or start-aligned, whether
// Extra Paragraph Spacing is on or not: the reader chose it. A list item under a fixed step keeps only the book's own
// indent: the two ems Book's Style adds go, so its marker starts at the list's edge. Everything else keeps Book's
// Style: a hanging (negative) indent, a poem line's span indent, a <br> continuation, a heading, table cell or <pre>,
// a block beside a float or a drop cap, and a centred or end-aligned one.
constexpr ResolvedIndent resolveParagraphIndent(const uint8_t setting, const IndentInputs& in, const int emPx) {
  ResolvedIndent bookStyle;
  if (in.bookDefined) {
    bookStyle = {in.bookPx, true};
  } else if (!in.brContinuation && !in.extraParagraphSpacing && !in.besideFloat && in.startAligned &&
             !in.preformatted) {
    // Chinese and Japanese books conventionally indent a paragraph by two full-width characters.
    bookStyle = {static_cast<int16_t>(2 * emPx), true};
  }
  if (setting >= kParagraphIndentFixedSteps) return bookStyle;
  if (in.listItem && !in.bookDefined) return {};
  const bool readersToSet = in.bodyParagraph && in.startAligned && !in.brContinuation && !in.besideFloat &&
                            !in.spanIndent && !(in.bookDefined && in.bookPx < 0);
  if (!readersToSet) return bookStyle;
  return {static_cast<int16_t>(setting * emPx), true};
}
