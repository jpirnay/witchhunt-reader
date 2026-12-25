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
// on the card, and keeps a few numbers a column.
struct TableColumnNeeds {
  // The widths of a column's words, to tell how many a narrower column cuts. At most kMost: past that two neighbours
  // count as one at the wider one's width, those where that moves the fewest words by the least.
  struct Words {
    static constexpr uint8_t kMost = 8;
    struct Width {
      uint16_t px;
      uint16_t weight;  // of the words that wide
    };
    std::array<Width, kMost> of{};  // the narrowest first
    uint8_t size = 0;

    void add(uint16_t px, uint16_t weight);
    // How often a column `inner` pixels wide cuts them, by weight.
    uint32_t cutsAt(uint16_t inner) const;
  };
  // In pixels, without the cell's padding.
  struct Column {
    uint16_t word = 0;  // the widest word: narrower, and it is cut
    uint16_t line = 0;  // the widest cell on one line: wider, and nothing is gained
    Words words;        // those a column at its least would cut
  };
  std::array<Column, MAX_TABLE_COLS> of{};
  uint8_t columns = 0;   // how many were measured; 0 for none
  uint8_t pictures = 0;  // bit c: a cell of column c holds a picture, which is scaled to the width it gets
};

// `total` pixels in `columns` even columns, padding included; they add up to it.
TableColumnWidths evenTableWidths(uint8_t columns, uint16_t total);

// `total` pixels for the columns measured, padding included; the widths add up to it.
//   - Even where every cell fits on one line so, or where `total` does not hold each column's least width,
//     MIN_COL_INNER_WIDTH and the padding (the caller sends the rows out as paragraphs then).
//   - Else, where every cell can have its line: its line, and the rest in equal parts.
//   - Else, where every word fits: a column gets its line if that is no more than its share and leaves the others their
//     words; those get their widest word, and the rest by how much more the line wants.
//   - Else the same with some columns narrower than their widest word: those where a pixel cuts the fewest words.
TableColumnWidths divideTableWidth(const TableColumnNeeds& needs, uint16_t total);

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

  static size_t stateBytes() { return parserBytes() + sizeof(Kept); }
  // `state`: the memory, aligned as any object, and the reader's until it is gone. False when it does not start.
  bool begin(void* state);
  // The next bytes of the source, the first at the '<' of the <table>. False when no more are wanted: the table's end,
  // a table inside it (which ends the grid), kMaxBytes, or XHTML that does not parse.
  bool feed(const uint8_t* data, size_t size);
  // After begin(), in its memory.
  const TableColumnNeeds& needs() const { return kept_->needs; }

 private:
  struct Kept {
    TableColumnNeeds needs;
    TableColumnNeeds row;  // the open row's; its `columns` counts the cells so far
  };
  static size_t parserBytes() {
    return (SaxParser::stateBytes(SaxParser::Profile::Lean) + alignof(Kept) - 1) / alignof(Kept) * alignof(Kept);
  }

  static void onStart(void* self, const char* name, const char** atts);
  static void onEnd(void* self, const char* name);
  static void onText(void* self, const char* text, int size);
  static void onEntity(void* self, const char* text, int size);

  void character(uint32_t codepoint, const char* bytes, size_t size);
  // Measures what word_ holds into wordWidth_ and empties it.
  void measurePiece();
  void setBold(int open);
  void endWord();
  void endCell();
  // Ends the open row, with the cell still open in it, and leaves an empty one.
  void endRow();
  void countRow();

  const GfxRenderer& renderer_;
  const int fontId_;
  const std::optional<ColumnMarks> marks_;
  const uint8_t codePad_;
  const uint16_t total_;

  SaxParser parser_;
  uint32_t fed_ = 0;
  bool done_ = false;

  Kept* kept_ = nullptr;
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
  bool digit_ = false;  // it has one
  // A character the parser's text buffer cut in two.
  char partial_[4] = {};
  uint8_t partialBytes_ = 0;
  // The width of a CJK character, in regular and in bold: they are all one em, and a cell may hold hundreds.
  std::array<uint16_t, 2> cjkWidth_{};
};
