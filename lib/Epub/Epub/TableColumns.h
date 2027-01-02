#pragma once

#include <EpdFontFamily.h>
#include <SaxParser/SaxParser.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Page.h"
#include "TextSpacing.h"
#include "blocks/TextBlock.h"
#include "css/CssStyle.h"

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
    uint16_t line = 0;  // the widest of its cells' lines, unwrapped: wider, and nothing is gained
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

// What the book's CSS says of the elements in a table.
class CellStyles {
 public:
  struct Style {
    std::optional<CssFontWeight> weight = std::nullopt;  // nothing where the CSS gives the element none
    bool hidden = false;                                 // the layout leaves it out, with all that is in it
    bool wordsHidden = false;                            // only its words
  };
  virtual ~CellStyles() = default;
  // Every element below the <table> comes here as it opens, but for those in a hidden one; `level`: how far below, 1
  // for one right in it.
  virtual Style styleOf(const char* name, const char** atts, int level) = 0;
};

// Reads a table's XHTML from its start tag and measures its cells, in the body font: the size and the face the layout
// sets a cell's words in, but for sizes the book gives them. In the memory the caller has for it, stateBytes().
//
// Only a row with a cell for every column counts: one with fewer has a cell that spans several, and which is not read.
class TableColumnReader {
 public:
  // A longer table is measured by its first rows.
  static constexpr uint32_t kMaxBytes = 16 * 1024;

  // `marks`: the columns of a vertical page. `codePad`: what a frame around inline code adds at either end. `total`:
  // the table's width; a cell's line is not measured past it. `bold`: the text around the table is. `styles`: null
  // where only the tags are to tell what is bold; the parser then runs without attributes, whose table is as large as
  // the rest of its state. `bionic`: a word that is not bold is set in Bionic Reading's pieces. `cjkLatinGap`: the
  // language sets a gap between a CJK character and a letter or digit (TypographyProfile). `spacing`: the reader's Word
  // Spacing and Character Spacing.
  TableColumnReader(const GfxRenderer& renderer, int fontId, std::optional<ColumnMarks> marks, uint8_t codePad,
                    uint16_t total, bool bold = false, CellStyles* styles = nullptr, bool bionic = false,
                    bool cjkLatinGap = false, TextSpacing spacing = {})
      : renderer_(renderer),
        fontId_(fontId),
        marks_(marks),
        codePad_(codePad),
        total_(total),
        styles_(styles),
        bionic_(bionic),
        cjkLatinGap_(cjkLatinGap),
        // Down a column the characters keep their cells, as in the layout.
        spacing_{spacing.wordPercent, marks ? int8_t{0} : spacing.letterHundredths},
        bold_(bold ? 1 : 0) {}

  // Whether an element holds bold text by a weight the CSS gives it, which the reader does not see without `styles`.
  static bool isBoldByCssOnly(const char* name, CssFontWeight weight);

  // `styled`: with `styles`.
  static size_t stateBytes(const bool styled = false) { return parserBytes(styled) + sizeof(Kept); }
  // `state`: the memory, aligned as any object, and the reader's until it is gone. `broken`: the layout has read past
  // errors in the chapter's markup (SaxParser::expectErrors()). False when it does not start.
  bool begin(void* state, bool broken = false);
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
  static SaxParser::Profile profile(const bool styled) {
    return styled ? SaxParser::Profile::Full : SaxParser::Profile::Lean;
  }
  static size_t parserBytes(const bool styled) {
    return (SaxParser::stateBytes(profile(styled)) + alignof(Kept) - 1) / alignof(Kept) * alignof(Kept);
  }

  static void onStart(void* self, const char* name, const char** atts);
  static void onEnd(void* self, const char* name);
  static void onText(void* self, const char* text, int size);
  static void onEntity(void* self, const char* text, int size);

  void character(uint32_t codepoint, const char* bytes, size_t size);
  // Measures what word_ holds into wordWidth_ and empties it.
  void measurePiece();
  int advanceOf(const char* text, bool bold) const;
  // The Character Spacing between a piece that ends in `left` (0: none) and the one that starts with `text`.
  int seamAfter(uint32_t left, const char* text) const;
  // The gap between two words that end and start with these characters.
  int gapBetween(uint32_t left, uint32_t right) const;
  // An element opens or closes, and its text's weight with it.
  void open(const char* name, std::optional<CssFontWeight> weight);
  void close();
  void nest(bool bold);
  bool isBoldNow() const { return (bold_ & 1) != 0; }
  void endWord();
  // Ends the open word too. The next one starts a line of the cell, as in the layout (ParsedText::breakLine).
  void endLine();
  void endCell();
  // Ends the open row, with the cell still open in it, and leaves an empty one.
  void endRow();
  void countRow();

  const GfxRenderer& renderer_;
  const int fontId_;
  const std::optional<ColumnMarks> marks_;
  const uint8_t codePad_;
  const uint16_t total_;
  CellStyles* const styles_;
  const bool bionic_;
  const bool cjkLatinGap_;
  const TextSpacing spacing_;

  SaxParser parser_;
  uint32_t fed_ = 0;
  bool done_ = false;

  Kept* kept_ = nullptr;
  bool inCell_ = false;
  int level_ = 0;  // open elements, the <table> among them
  // Which of them hold bold text, the innermost in the lowest bit, above them the text around the table. The parser
  // reports no more than 64.
  uint64_t bold_;
  // level_ in the outermost open element that is left out, and in the one whose words are; 0: none is open.
  int skippedAt_ = 0;
  int wordsSkippedAt_ = 0;
  int preAt_ = 0;      // the same of the outermost open <pre>, whose line feeds end lines
  int shiftedAt_ = 0;  // and of the outermost open <sup> or <sub>

  // The open cell.
  uint32_t line_ = 0;         // its open line
  uint32_t widestLine_ = 0;   // of those before it
  bool spaceBefore_ = false;  // white space since the last word
  uint8_t longestBytes_ = 0;  // of the column's words measured so far
  uint8_t gaps_ = 0;          // between a CJK character and a letter or digit

  // The open word. A longer one than word_ is measured in pieces.
  char word_[48] = {};
  uint8_t wordBytes_ = 0;
  uint32_t wordWidth_ = 0;
  uint32_t first_ = 0;         // its first character
  uint32_t last_ = 0;          // its last one; 0 before the first
  uint32_t beforePiece_ = 0;   // the character before what word_ holds, of the same word; 0: none
  uint32_t lineLast_ = 0;      // the last character of the line's word before it
  uint32_t markStandsOn_ = 0;  // the character before the last <sup> or <sub> glued to one, of the same text; 0: none
  bool lastShifted_ = false;   // last_ is in one
  bool dashEnds_ = false;
  bool digit_ = false;  // it has one
  // A character the parser's text buffer cut in two.
  char partial_[4] = {};
  uint8_t partialBytes_ = 0;
  // The width of a CJK character, in regular and in bold: they are all one em, and a cell may hold hundreds.
  std::array<uint16_t, 2> cjkWidth_{};
};
