#pragma once

#include <EpdFontFamily.h>
#include <SaxParser/SaxParser.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Page.h"
#include "blocks/TextBlock.h"

class GfxRenderer;

// How the width of a table drawn as a grid is divided among its columns: by what stands in them, close to the automatic
// table layout of CSS 2.1 (17.5.2.2), but always over the whole width, and evenly where the text fits as it is.
//
// The layout sees a table row by row and places each row before it reads the next, so what the columns need has to be
// known at the <table> tag. TableColumnReader reads the table there once ahead of the layout, from the chapter's XHTML
// on the card, and keeps two numbers a column.
struct TableColumnNeeds {
  // In pixels, without the cell's padding.
  struct Column {
    uint16_t word = 0;  // the widest word: narrower, and it is cut
    uint16_t line = 0;  // the widest cell on one line: wider, and nothing is gained
  };
  std::array<Column, MAX_TABLE_COLS> of{};
  uint8_t columns = 0;   // how many were measured; 0 for none
  uint8_t pictures = 0;  // bit c: a cell of column c holds a picture, which is scaled to the width it gets
};

// `total` pixels for `columns` columns, padding included; the widths add up to it. `total` holds every column at its
// least, MIN_COL_INNER_WIDTH and the padding (the caller sends the row out as paragraphs otherwise).
//   - Even where every cell fits on one line so, or the needs are not those of `columns` columns.
//   - Else, where every cell can have its line: its line, and the rest in equal parts.
//   - Else, where every word fits: a column gets its line if that is no more than its share and leaves the others their
//     words; those get their widest word, and the rest by how much more the line wants.
//   - Else the columns with narrow words keep them whole, and the others share what is left evenly.
TableColumnWidths divideTableWidth(const TableColumnNeeds& needs, uint8_t columns, uint16_t total);

// The document a parse is fed from, read ahead of the parse. What it is fed next stays the same: resume().
class SourceAhead {
 public:
  virtual ~SourceAhead() = default;
  // The document's bytes from the `at`-th one fed on; how many, 0 at its end, negative on an error.
  virtual int read(uint32_t at, uint8_t* out, size_t size) = 0;
  // After the last read(). False when the source cannot go on.
  virtual bool resume() = 0;
};

// Reads a table's XHTML from its start tag and measures its cells, in the body font: the size and the face the layout
// sets a cell's words in, but for sizes the book gives them. In the memory the caller has for it, stateBytes().
//
// Only a row with a cell for every column counts: one with fewer has a cell that spans several, and which is not known
// (the parser runs without attributes, for their table is as large as the rest of its state).
class TableColumnReader {
 public:
  // A longer table is measured by its first rows.
  static constexpr uint32_t kMaxBytes = 16 * 1024;

  // `marks`: the columns of a vertical page. `codePad`: what a frame around inline code adds at either end. `total`:
  // the table's width; a cell's line is not measured past it.
  TableColumnReader(const GfxRenderer& renderer, int fontId, std::optional<ColumnMarks> marks, uint8_t codePad,
                    uint16_t total)
      : renderer_(renderer), fontId_(fontId), marks_(marks), codePad_(codePad), total_(total) {}

  static size_t stateBytes() { return SaxParser::stateBytes(SaxParser::Profile::Lean); }
  // `state`: the memory, aligned as any object, and the reader's until it is gone. False when it does not start.
  bool begin(void* state);
  // The next bytes of the source, the first at the '<' of the <table>. False when no more are wanted: the table's end,
  // a table inside it (which ends the grid), kMaxBytes, or XHTML that does not parse.
  bool feed(const uint8_t* data, size_t size);
  const TableColumnNeeds& needs() const { return needs_; }

 private:
  static void onStart(void* self, const char* name, const char** atts);
  static void onEnd(void* self, const char* name);
  static void onText(void* self, const char* text, int size);
  static void onEntity(void* self, const char* text, int size);

  void character(uint32_t codepoint, const char* bytes, size_t size);
  // Measures what word_ holds into wordWidth_ and empties it.
  void measurePiece();
  void endWord();
  void endCell();
  void endRow();

  const GfxRenderer& renderer_;
  const int fontId_;
  const std::optional<ColumnMarks> marks_;
  const uint8_t codePad_;
  const uint16_t total_;

  SaxParser parser_;
  uint32_t fed_ = 0;
  bool done_ = false;

  TableColumnNeeds needs_;
  TableColumnNeeds row_;  // the open row's; its `columns` counts the cells so far
  bool inCell_ = false;
  int bold_ = 0;  // open <b>, <strong> and headings

  // The open cell.
  uint32_t line_ = 0;
  bool spaceBefore_ = false;  // white space since the last word
  uint8_t longestBytes_ = 0;  // of the column's words measured so far

  // The open word. A longer one than word_ is measured in pieces.
  char word_[48] = {};
  uint8_t wordBytes_ = 0;
  uint32_t wordWidth_ = 0;
  uint32_t last_ = 0;  // its last character; 0 before the first
  bool dashEnds_ = false;
  // A character the parser's text buffer cut in two.
  char partial_[4] = {};
  uint8_t partialBytes_ = 0;
  // The width of a CJK character, in regular and in bold: they are all one em, and a cell may hold hundreds.
  std::array<uint16_t, 2> cjkWidth_{};
};
