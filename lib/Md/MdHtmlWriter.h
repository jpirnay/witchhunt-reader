#pragma once

#include <HtmlOut.h>
#include <Print.h>
#include <TextSource.h>
#include <TxtUtf8.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "MdInline.h"
#include "MdLine.h"
#include "MdLines.h"

// Writes a range of a Markdown file (a TextSpine of MdScan) as one HTML document. What is read as what, and what is
// left as text, is the table in docs/future_work/md-pipeline.md. The look is the layout's own for each tag; the one
// style in here takes the bullet from a list of tasks. What comes out is valid UTF-8 and well-formed whatever goes in.
//
// About 8.3 KB: allocate it, do not put it on a stack.
class MdHtmlWriter final : public TextHtmlWriter, private MdInline::Out {
 public:
  MdHtmlWriter(const TextSpine& range, Print& out);

  bool feed(const uint8_t* data, size_t size) override;
  bool finish() override;
  // A paragraph is counted when it ends, as marks may yet close in it: finish() first where the bytes end inside one.
  [[nodiscard]] uint32_t visibleBytes() const override { return html_.visibleBytes(); }

 private:
  // What a line can go on with. The first row of a table waits in text_: the line after it says whether it is a header.
  enum class Leaf : uint8_t { None, Paragraph, Heading, Code, FirstRow, Table };
  enum class Holder : uint8_t { Quote, Bullets, Tasks, Numbers };
  struct Container {
    Holder holder = Holder::Quote;
    uint16_t column = 0;         // of a list's markers
    uint16_t contentColumn = 0;  // of what its open item holds
  };

  void piece(const MdLines::Piece& piece);
  void startLine(const MdLines::Piece& piece);
  void goOn(const MdLines::Piece& piece);
  void goOnBehindMarks(MdLines::Piece piece);

  // How many of the open containers `line` is in. Takes the marks of the quotes among them off it.
  size_t matchContainers(MdLine& line) const;
  [[nodiscard]] bool isInList(size_t depth) const { return depth > 0 && stack_[depth - 1].holder != Holder::Quote; }
  [[nodiscard]] bool isSetInAsCode(const MdLine& line, size_t depth) const;
  // Whether a line in an open paragraph is one more of it, `depth` as matchContainers() gave it. It opens no fence.
  [[nodiscard]] bool isMoreText(const MdLine& line, size_t depth) const;
  void openContainer(MdLine& line);
  void openItem(MdLine& line);
  void closeContainers(size_t depth);
  void closeLeaf();

  void startParagraph(const MdLine& line, bool last);
  void addToParagraph(std::string_view text, bool startsLine, bool last);
  void flushParagraph();
  // The paragraph's last line is a table's header, as the line after it says. False when it holds no pipe.
  bool makeHeaderOfLastLine(std::string_view marks);
  void startHeading(const MdLine& line, uint32_t begin, bool last);
  void codeLine(std::string_view text, bool startsLine);
  void tableLine(const MdLine& line, bool last);
  // `marks`: the line under the header, | --- | :-: |. Empty for a table without one.
  void openTable(bool withHeader, std::string_view marks);
  // Of the row in text_, or of a piece of one.
  void writeRow(bool startsRow, bool last, bool header);

  void text(std::string_view bytes) override;
  void tag(std::string_view tag) override { html_.put(tag); }

  HtmlOut html_;
  TxtUtf8 utf8_;
  MdLines lines_;
  MdFence fence_;
  // The line's first piece said all there is to say: a rule, a fence, the marks under a table's header. More of such
  // marks are no text, and in a table they would be a cell outside a row, where the layout's parser stops.
  bool restIsMarks_ = false;

  static constexpr size_t kNoLine = SIZE_MAX;
  static constexpr size_t kMaxDepth = 8;
  std::array<Container, kMaxDepth> stack_{};
  uint8_t depth_ = 0;
  bool itemIsEmpty_ = false;  // the innermost list's open item holds nothing yet: its text needs no <p>

  Leaf leaf_ = Leaf::None;
  std::array<char, MdLines::kBytes + 1> text_{};  // of a paragraph, or a table's row; the 1 is the line end before it
  size_t textLength_ = 0;
  size_t lineStart_ = 0;      // of the paragraph's last line in text_, kNoLine when that is no longer all there
  bool wantsP_ = false;       // the paragraph gets its own tag,
  bool pIsOpen_ = false;      // and has it
  bool keepsLines_ = false;   // each of its lines stays one
  bool breaksAfter_ = false;  // the last line ended in two spaces
  uint8_t headingLevel_ = 0;
  bool codeIsOpen_ = false;  // <pre> is written
  uint16_t codeColumn_ = 0;  // in the line of code being written
  bool cellIsOpen_ = false;
  // How the marks align the columns, two bits each, the first column's lowest: a colon before it, a colon behind it.
  // The layout makes no grid of more columns than these, and aligns nothing outside one.
  static constexpr uint8_t kAlignedColumns = 8;
  uint16_t columnAligns_ = 0;
  uint8_t cellColumn_ = 0;  // of the row being written; stops at kAlignedColumns
};
