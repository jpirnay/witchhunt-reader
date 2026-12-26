#include "MdHtmlWriter.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

static_assert(sizeof(MdHtmlWriter) <= 8448);

namespace {

// Set in this much further than its marker, a line belongs to a list's item.
constexpr uint16_t kNestedBy = 2;
constexpr uint16_t kTabStop = 4;
constexpr std::string_view kIdeographicSpace = "\xE3\x80\x80";

constexpr bool isSpace(const char c) { return c == ' ' || c == '\t'; }

// The box of a task, "[ ] " or "[x] ", or nothing.
std::string_view taskBox(const std::string_view content) {
  if (content.size() < 3 || content[0] != '[' || content[2] != ']' || (content.size() > 3 && !isSpace(content[3]))) {
    return {};
  }
  switch (content[1]) {
    case ' ':
      return "\xE2\x98\x90 ";  // ☐
    case 'x':
    case 'X':
      return "\xE2\x98\x91 ";  // ☑
    default:
      return {};
  }
}

}  // namespace

MdHtmlWriter::MdHtmlWriter(const TextSpine& range, Print& out)
    : html_(out), lines_(range.begin), fence_(MdFence::fromState(range.state)) {
  if (fence_.isOpen()) leaf_ = Leaf::Code;
}

bool MdHtmlWriter::feed(const uint8_t* data, const size_t size) {
  const auto onPiece = [this](const MdLines::Piece& next) { piece(next); };
  const auto onCodepoint = [&](const uint32_t cp, const uint8_t bytes) {
    lines_.push(cp, bytes, fence_.isOpen(), onPiece);
  };
  for (size_t i = 0; i < size && !html_.failed(); ++i) utf8_.push(data[i], onCodepoint);
  return !html_.failed();
}

bool MdHtmlWriter::finish() {
  const auto onPiece = [this](const MdLines::Piece& next) { piece(next); };
  utf8_.finish([&](const uint32_t cp, const uint8_t bytes) { lines_.push(cp, bytes, fence_.isOpen(), onPiece); });
  lines_.finish(onPiece);
  closeContainers(0);
  return html_.finish();
}

void MdHtmlWriter::text(const std::string_view bytes) {
  html_.countVisible(bytes);
  html_.escape(bytes);
}

void MdHtmlWriter::piece(const MdLines::Piece& piece) {
  if (piece.first) {
    restIsMarks_ = false;
    startLine(piece);
  } else if (restIsMarks_) {
    goOnBehindMarks(piece);
  } else {
    goOn(piece);
  }
}

// More marks, or text after all: that is a paragraph then, and in a table a row.
void MdHtmlWriter::goOnBehindMarks(MdLines::Piece piece) {
  if (leaf_ == Leaf::Code) return;  // a language's name
  const size_t text = piece.text.find_first_not_of("-*_`~|: \t");
  if (text == std::string_view::npos) return;
  // From its first word, with the marks of that: "*so*".
  const size_t space = piece.text.find_last_of(" \t", text);
  if (space != std::string_view::npos) piece.text.remove_prefix(space + 1);
  restIsMarks_ = false;
  if (leaf_ == Leaf::Table) {
    textLength_ = piece.text.copy(text_.data(), text_.size());
    writeRow(true, piece.last, false);
  } else {
    goOn(piece);
  }
}

// The rest of a line longer than the buffer goes where its start went.
void MdHtmlWriter::goOn(const MdLines::Piece& piece) {
  switch (leaf_) {
    case Leaf::None: {
      if (mdTrimmed(piece.text).empty()) return;
      MdLine line;
      line.text = piece.text;
      startParagraph(line, piece.last);
      return;
    }
    case Leaf::Paragraph:
      addToParagraph(piece.text, false, piece.last);
      return;
    case Leaf::Heading:
      MdInline::write(piece.last ? mdTrimmed(piece.text) : piece.text, *this);
      if (piece.last) closeLeaf();
      return;
    case Leaf::Code:
      codeLine(piece.text, false);
      return;
    case Leaf::FirstRow:
    case Leaf::Table:
      textLength_ = piece.text.copy(text_.data(), text_.size());
      writeRow(false, piece.last, false);
      return;
  }
}

void MdHtmlWriter::startLine(const MdLines::Piece& piece) {
  std::string_view code = piece.text;
  if (fence_.isOpen()) {
    switch (fence_.read(code)) {
      case MdFence::Says::Code:
        codeLine(code, true);
        return;
      case MdFence::Says::End:
        closeLeaf();
        restIsMarks_ = true;
        return;
      case MdFence::Says::Outside:
        closeLeaf();
        break;
    }
  }

  MdLine line = MdLine::classify(piece.text);
  const bool inToc = line.inToc();
  int quotes = 0;
  const MdLine innermost = line.innermost(&quotes);
  const size_t depth = matchContainers(line);
  if (line.block == MdBlock::Blank) {  // it ends all but a list
    closeContainers(depth);
    return;
  }
  const bool isInAll = depth == depth_;
  if (leaf_ == Leaf::Paragraph && isInAll && line.isTableSeparator() && makeHeaderOfLastLine(line.text)) return;
  const bool opensFence = innermost.opensFence(piece.last);
  if (leaf_ == Leaf::Paragraph && !opensFence && isMoreText(line, depth)) {
    addToParagraph(line.text, true, piece.last);
    return;
  }
  const bool isRow =
      line.block == MdBlock::TableRow || (line.block == MdBlock::Text && line.text.find('|') != std::string_view::npos);
  if ((leaf_ == Leaf::FirstRow || leaf_ == Leaf::Table) && isRow && isInAll) {
    tableLine(line, piece.last);
    return;
  }

  // An item beside the last one leaves its list open, so what closes here stops above that.
  const Holder list = line.block == MdBlock::Numbered  ? Holder::Numbers
                      : !taskBox(line.content).empty() ? Holder::Tasks
                                                       : Holder::Bullets;
  const bool nextItem = (line.block == MdBlock::Bullet || line.block == MdBlock::Numbered) && depth < depth_ &&
                        stack_[depth].holder == list && line.column + 1 >= stack_[depth].column;
  closeContainers(nextItem ? depth + 1 : depth);
  if (nextItem) {
    html_.put("</li>\n");
    openItem(line);
  }
  // As many marks of the line as innermost() reads, so that both come to the same.
  auto marks = static_cast<int>(std::count_if(stack_.begin(), stack_.begin() + depth, [](const Container& container) {
    return container.holder == Holder::Quote;
  }));
  if (nextItem) marks++;
  for (; marks < MdLine::kMaxMarks && line.holdsBlocks(); ++marks) openContainer(line);

  if (opensFence) {
    fence_ = MdFence(innermost, quotes);
    leaf_ = Leaf::Code;
    itemIsEmpty_ = false;
    restIsMarks_ = true;  // or the code's language
    return;
  }
  switch (line.block) {
    case MdBlock::Blank:  // an empty item or quote
      return;
    case MdBlock::Heading:
      if (isSetInAsCode(line, depth_)) break;
      startHeading(line, inToc ? piece.begin : UINT32_MAX, piece.last);
      return;
    case MdBlock::Rule:
      if (isSetInAsCode(line, depth_)) break;
      html_.put("<hr/>\n");
      itemIsEmpty_ = false;
      restIsMarks_ = true;
      return;
    case MdBlock::TableRow:
      tableLine(line, piece.last);
      return;
    case MdBlock::Text:
    case MdBlock::Fence:
    case MdBlock::Quote:
    case MdBlock::Bullet:
    case MdBlock::Numbered:
      break;
  }
  startParagraph(line, piece.last);
}

// --- containers -----------------------------------------------------------------------------------------------------

size_t MdHtmlWriter::matchContainers(MdLine& line) const {
  size_t depth = 0;
  for (; depth < depth_; ++depth) {
    if (stack_[depth].holder == Holder::Quote) {
      if (line.block != MdBlock::Quote) break;
      line = MdLine::classify(line.content);
    } else if (line.block != MdBlock::Blank && line.column < stack_[depth].column + kNestedBy) {
      break;
    }
  }
  return depth;
}

bool MdHtmlWriter::isSetInAsCode(const MdLine& line, const size_t depth) const {
  const uint16_t from = isInList(depth) ? stack_[depth - 1].contentColumn : 0;
  return line.column >= from + MdLine::kCodeIndent;
}

bool MdHtmlWriter::isMoreText(const MdLine& line, const size_t depth) const {
  switch (line.block) {
    case MdBlock::Text:
      return !line.text.starts_with(kIdeographicSpace);  // a paragraph's indent
    // It opens none: code in one line.
    case MdBlock::Fence:
      return true;
    case MdBlock::Heading:
    case MdBlock::Rule:
      return isSetInAsCode(line, depth);
    // Neither an item without text nor "...on May / 25. We went" starts a list inside a paragraph. Beside an open item
    // it is the next one.
    case MdBlock::Bullet:
      return depth == depth_ && line.content.empty();
    case MdBlock::Numbered:
      return depth == depth_ && (line.content.empty() || line.number != 1);
    case MdBlock::Blank:
    case MdBlock::Quote:
    case MdBlock::TableRow:
      return false;
  }
  return false;
}

// Goes on to what is behind the mark. Past the depth an item is one more of the innermost list, and other marks go.
void MdHtmlWriter::openContainer(MdLine& line) {
  if (depth_ == kMaxDepth) {
    if (line.block != MdBlock::Quote && isInList(depth_)) {
      html_.put("</li>\n");
      openItem(line);
    } else {
      line = MdLine::classify(line.content, line.contentColumn);
    }
    return;
  }
  Container& container = stack_[depth_++];
  container = {.column = line.column};
  if (line.block == MdBlock::Quote) {
    html_.put("<blockquote>\n");
    itemIsEmpty_ = false;
    line = MdLine::classify(line.content);
    return;
  }
  if (line.block == MdBlock::Numbered) {
    container.holder = Holder::Numbers;
    char tag[24];
    const int length = line.number == 1 ? snprintf(tag, sizeof(tag), "<ol>\n")
                                        : snprintf(tag, sizeof(tag), "<ol start=\"%u\">\n", line.number);
    html_.put({tag, static_cast<size_t>(length)});
  } else if (!taskBox(line.content).empty()) {
    container.holder = Holder::Tasks;
    html_.put("<ul style=\"list-style:none\">\n");
  } else {
    container.holder = Holder::Bullets;
    html_.put("<ul>\n");
  }
  openItem(line);
}

// In the innermost list. Its marker says where the next one beside it may stand.
void MdHtmlWriter::openItem(MdLine& line) {
  stack_[depth_ - 1].column = line.column;
  stack_[depth_ - 1].contentColumn = line.contentColumn;
  html_.put("<li>");
  itemIsEmpty_ = true;
  std::string_view content = line.content;
  if (const std::string_view box = taskBox(content); !box.empty()) {
    text(box);
    content.remove_prefix(3);
  }
  line = MdLine::classify(content, line.contentColumn);
}

void MdHtmlWriter::closeContainers(const size_t depth) {
  closeLeaf();
  while (depth_ > depth) {
    switch (stack_[--depth_].holder) {
      case Holder::Quote:
        html_.put("</blockquote>\n");
        break;
      case Holder::Bullets:
      case Holder::Tasks:
        html_.put("</li>\n</ul>\n");
        break;
      case Holder::Numbers:
        html_.put("</li>\n</ol>\n");
        break;
    }
    itemIsEmpty_ = false;
  }
}

void MdHtmlWriter::closeLeaf() {
  switch (leaf_) {
    case Leaf::None:
      break;
    case Leaf::Paragraph:
      flushParagraph();
      if (pIsOpen_) html_.put("</p>\n");
      pIsOpen_ = false;
      break;
    case Leaf::Heading: {
      const char tag[] = {'<', '/', 'h', static_cast<char>('0' + headingLevel_), '>', '\n'};
      html_.put({tag, sizeof(tag)});
      break;
    }
    case Leaf::Code:
      if (codeIsOpen_) html_.put("</pre>\n");
      codeIsOpen_ = false;
      fence_ = {};
      break;
    case Leaf::FirstRow:
      openTable(false, {});
      [[fallthrough]];
    case Leaf::Table:
      html_.put("</table>\n");
      break;
  }
  leaf_ = Leaf::None;
}

// --- text -----------------------------------------------------------------------------------------------------------

void MdHtmlWriter::startParagraph(const MdLine& line, const bool last) {
  leaf_ = Leaf::Paragraph;
  wantsP_ = !itemIsEmpty_;
  keepsLines_ = isSetInAsCode(line, depth_);
  itemIsEmpty_ = false;
  textLength_ = 0;
  lineStart_ = 0;
  addToParagraph(line.text, false, last);
}

// text_ holds as much of the paragraph as it can, for a mark that closes in a later line.
void MdHtmlWriter::addToParagraph(std::string_view text, const bool startsLine, const bool last) {
  if (textLength_ + text.size() + 1 > text_.size()) {
    flushParagraph();
    lineStart_ = kNoLine;
  }
  if (startsLine) {
    text_[textLength_++] = breaksAfter_ || keepsLines_ ? MdInline::kBreak : '\n';
    lineStart_ = textLength_;
  }
  if (last) {
    breaksAfter_ = text.ends_with("  ");
    while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
  }
  textLength_ += text.copy(text_.data() + textLength_, text.size());
}

void MdHtmlWriter::flushParagraph() {
  if (wantsP_ && !pIsOpen_) html_.put("<p>");
  pIsOpen_ = wantsP_;
  MdInline::write({text_.data(), textLength_}, *this);
  textLength_ = 0;
}

// `begin` is UINT32_MAX for one without a TOC entry.
void MdHtmlWriter::startHeading(const MdLine& line, const uint32_t begin, const bool last) {
  char tag[24];
  const int length = begin == UINT32_MAX ? snprintf(tag, sizeof(tag), "<h%u>", line.number)
                                         : snprintf(tag, sizeof(tag), "<h%u id=\"h%lu\">", line.number,
                                                    static_cast<unsigned long>(begin));
  html_.put({tag, static_cast<size_t>(length)});
  leaf_ = Leaf::Heading;
  headingLevel_ = static_cast<uint8_t>(line.number);
  itemIsEmpty_ = false;
  // Nothing closes a heading that goes on.
  const auto rest = static_cast<size_t>(line.text.data() + line.text.size() - line.content.data());
  MdInline::write(last ? line.content : std::string_view(line.content.data(), rest), *this);
  if (last) closeLeaf();
}

// --- code -----------------------------------------------------------------------------------------------------------

void MdHtmlWriter::codeLine(std::string_view text, const bool startsLine) {
  if (startsLine) {
    html_.put(codeIsOpen_ ? "\n" : "<pre>");
    codeIsOpen_ = true;
    codeColumn_ = 0;
    uint16_t column = 0;
    while (!text.empty() && isSpace(text[0]) && column < fence_.column()) {
      column = static_cast<uint16_t>(text[0] == '\t' ? (column / kTabStop + 1) * kTabStop : column + 1);
      text.remove_prefix(1);
    }
  }
  // A font draws a tab as a missing glyph.
  while (!text.empty()) {
    const size_t run = std::min(text.find('\t'), text.size());
    const std::string_view upTo = text.substr(0, run);
    this->text(upTo);
    codeColumn_ = static_cast<uint16_t>(
        codeColumn_ + std::count_if(upTo.begin(), upTo.end(), [](const char c) { return (c & 0xC0) != 0x80; }));
    text.remove_prefix(run);
    if (text.empty()) break;
    const size_t spaces = kTabStop - codeColumn_ % kTabStop;
    html_.put(std::string_view("    ", spaces));
    codeColumn_ = static_cast<uint16_t>(codeColumn_ + spaces);
    text.remove_prefix(1);
  }
}

// --- tables ---------------------------------------------------------------------------------------------------------

bool MdHtmlWriter::makeHeaderOfLastLine(const std::string_view marks) {
  if (lineStart_ == kNoLine) return false;
  const std::string_view header(text_.data() + lineStart_, textLength_ - lineStart_);
  if (header.find('|') == std::string_view::npos) return false;
  if (lineStart_ != 0) {
    // The lines before it are a paragraph, without the end of the last.
    textLength_ = lineStart_ - 1;
    closeLeaf();
  }
  memmove(text_.data(), header.data(), header.size());
  textLength_ = header.size();
  leaf_ = Leaf::FirstRow;
  openTable(true, marks);
  leaf_ = Leaf::Table;
  restIsMarks_ = true;
  return true;
}

void MdHtmlWriter::tableLine(const MdLine& line, const bool last) {
  const bool isFirst = leaf_ == Leaf::None;
  if (line.isTableSeparator()) {
    if (leaf_ != Leaf::Table) openTable(leaf_ == Leaf::FirstRow, line.text);
    leaf_ = Leaf::Table;
    restIsMarks_ = true;
    return;
  }
  if (leaf_ == Leaf::FirstRow || (isFirst && !last)) openTable(false, {});
  itemIsEmpty_ = false;
  textLength_ = line.text.copy(text_.data(), text_.size());
  leaf_ = isFirst && last ? Leaf::FirstRow : Leaf::Table;
  if (leaf_ == Leaf::Table) writeRow(true, last, false);
}

void MdHtmlWriter::openTable(const bool withHeader, std::string_view marks) {
  columnAligns_ = 0;
  if (marks.starts_with('|')) marks.remove_prefix(1);
  for (int column = 0; column < kAlignedColumns && !marks.empty(); ++column) {
    const size_t end = std::min(marks.find('|'), marks.size());
    const std::string_view mark = mdTrimmed(marks.substr(0, end));
    if (mark.starts_with(':')) columnAligns_ |= static_cast<uint16_t>(1u << (2 * column));
    if (mark.ends_with(':')) columnAligns_ |= static_cast<uint16_t>(2u << (2 * column));
    marks.remove_prefix(std::min(end + 1, marks.size()));
  }
  html_.put("<table>\n");
  if (leaf_ == Leaf::FirstRow) writeRow(true, true, withHeader);
}

void MdHtmlWriter::writeRow(const bool startsRow, const bool last, const bool header) {
  // Bold by hand: the layout sets a <th> as it sets a <td>.
  const std::string_view close = header ? "</b></th>" : "</td>";
  const auto openCell = [this, header] {
    // An attribute, not a style: it holds with the reader's Embedded Style off.
    static constexpr std::string_view kAlign[] = {"", " align=\"left\"", " align=\"right\"", " align=\"center\""};
    html_.put(header ? "<th" : "<td");
    if (cellColumn_ < kAlignedColumns) html_.put(kAlign[(columnAligns_ >> (2 * cellColumn_)) & 3]);
    html_.put(header ? "><b>" : ">");
    cellIsOpen_ = true;
  };
  std::string_view row(text_.data(), textLength_);
  if (startsRow) {
    html_.put("<tr>");
    cellIsOpen_ = false;
    cellColumn_ = 0;
    if (row.starts_with('|')) row.remove_prefix(1);
  }
  while (!row.empty()) {
    // Up to the next pipe. One that is escaped is text, in code too: its backslash goes here.
    size_t end = 0;
    size_t length = 0;
    char* const cell = text_.data() + (row.data() - text_.data());
    for (; end < row.size() && row[end] != '|'; ++end) {
      if (row[end] == '\\' && end + 1 < row.size()) {
        if (row[end + 1] != '|') cell[length++] = row[end];
        ++end;
      }
      cell[length++] = row[end];
    }
    const bool ends = end < row.size();
    std::string_view content(cell, length);
    if (ends || last) content = mdTrimmed(content);
    if (!cellIsOpen_) {
      while (!content.empty() && isSpace(content[0])) content.remove_prefix(1);
    }
    if (!cellIsOpen_ && (ends || !content.empty())) openCell();
    if (cellIsOpen_) MdInline::write(content, *this);
    if (cellIsOpen_ && ends) {
      html_.put(close);
      cellIsOpen_ = false;
      if (cellColumn_ < kAlignedColumns) ++cellColumn_;
    }
    row.remove_prefix(ends ? end + 1 : end);
  }
  if (!last) return;
  if (cellIsOpen_) html_.put(close);
  cellIsOpen_ = false;
  html_.put("</tr>\n");
}
