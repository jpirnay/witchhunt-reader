#include "MdLine.h"

#include <algorithm>

namespace {

constexpr uint16_t kTabStop = 4;
constexpr uint16_t kMaxLevel = 6;
constexpr size_t kMinFence = 3;
constexpr size_t kMaxFence = 255;
constexpr size_t kMinRule = 3;
constexpr size_t kMaxDigits = 3;  // "1984. " at the start of a line is rather a year
constexpr uint16_t kMaxMarkerSpace = 4;

constexpr std::string_view kSeparator = "|-: \t";  // what the marks under a table's header are made of

constexpr uint16_t kTildeState = 0x100;  // MdFence::state(): the length in the low byte, this for ~~~

constexpr bool isSpace(const char c) { return c == ' ' || c == '\t'; }
constexpr bool isDigit(const char c) { return c >= '0' && c <= '9'; }

constexpr uint16_t after(const uint16_t column, const char space) {
  return static_cast<uint16_t>(space == '\t' ? (column / kTabStop + 1) * kTabStop : column + 1);
}

size_t runOf(const std::string_view text, const char c) { return std::min(text.find_first_not_of(c), text.size()); }

// Nothing but space, U+3000 too: a Chinese file's empty line can hold its paragraph's indent.
bool isBlank(std::string_view text) {
  constexpr std::string_view kIdeographic = "\xE3\x80\x80";
  while (!text.empty()) {
    if (isSpace(text[0])) {
      text.remove_prefix(1);
    } else if (text.starts_with(kIdeographic)) {
      text.remove_prefix(kIdeographic.size());
    } else {
      return false;
    }
  }
  return true;
}

bool isRule(const std::string_view text) {
  const char mark = text[0];
  if (mark != '-' && mark != '*' && mark != '_') return false;
  size_t count = 0;
  for (const char c : text) {
    if (c == mark) {
      count++;
    } else if (!isSpace(c)) {
      return false;
    }
  }
  return count >= kMinRule;
}

void readHeading(MdLine& line) {
  const size_t level = runOf(line.text, '#');
  if (level > kMaxLevel || (level < line.text.size() && !isSpace(line.text[level]))) return;
  line.block = MdBlock::Heading;
  line.number = static_cast<uint16_t>(level);
  std::string_view title = mdTrimmed(line.text.substr(level));
  // The marks that close it, unless they are part of its last word: "# C#".
  const size_t end = title.find_last_not_of('#');
  if (end == std::string_view::npos) {
    title = title.substr(0, 0);
  } else if (end + 1 < title.size() && isSpace(title[end])) {
    title = mdTrimmed(title.substr(0, end));
  }
  line.content = title;
}

void readFence(MdLine& line) {
  const char mark = line.text[0];
  const size_t length = runOf(line.text, mark);
  if (length < kMinFence) return;
  if (mark == '`' && line.text.find('`', length) != std::string_view::npos) return;  // ```code``` in a line
  line.block = MdBlock::Fence;
  line.mark = mark;
  line.number = static_cast<uint16_t>(std::min(length, kMaxFence));
}

// `marker` is the length of "-" or "12.".
void readItem(MdLine& line, const MdBlock block, const size_t marker) {
  if (marker < line.text.size() && !isSpace(line.text[marker])) return;
  line.block = block;
  const auto markerEnd = static_cast<uint16_t>(line.column + marker);
  uint16_t column = markerEnd;
  size_t at = marker;
  while (at < line.text.size() && isSpace(line.text[at]) && column - markerEnd < kMaxMarkerSpace) {
    column = after(column, line.text[at++]);
  }
  line.content = line.text.substr(at);
  line.contentColumn = std::max<uint16_t>(column, markerEnd + 1);
}

void readNumbered(MdLine& line) {
  size_t digits = 0;
  uint16_t number = 0;
  while (digits < line.text.size() && isDigit(line.text[digits])) {
    if (digits == kMaxDigits) return;
    number = static_cast<uint16_t>(10 * number + (line.text[digits++] - '0'));
  }
  if (digits == line.text.size() || (line.text[digits] != '.' && line.text[digits] != ')')) return;
  line.number = number;
  readItem(line, MdBlock::Numbered, digits + 1);
}

}  // namespace

std::string_view mdTrimmed(std::string_view text) {
  while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
  while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
  return text;
}

MdLine MdLine::classify(const std::string_view line, uint16_t column) {
  size_t at = 0;
  while (at < line.size() && isSpace(line[at])) column = after(column, line[at++]);
  MdLine out;
  out.column = column;
  out.text = line.substr(at);
  if (isBlank(out.text)) return out;
  out.block = MdBlock::Text;
  if (isRule(out.text)) {
    out.block = MdBlock::Rule;
    return out;
  }
  switch (const char first = out.text[0]) {
    case '#':
      readHeading(out);
      break;
    case '`':
    case '~':
      readFence(out);
      break;
    case '>':
      out.block = MdBlock::Quote;
      out.content = out.text.substr(out.text.size() > 1 && isSpace(out.text[1]) ? 2 : 1);
      break;
    case '|':
      out.block = MdBlock::TableRow;
      break;
    case '-':
    case '*':
    case '+':
      readItem(out, MdBlock::Bullet, 1);
      break;
    default:
      if (isDigit(first)) readNumbered(out);
  }
  return out;
}

MdLine MdLine::innermost(int* quotes) const {
  *quotes = 0;
  MdLine line = *this;
  for (int marks = 0; marks < kMaxMarks && line.holdsBlocks(); ++marks) {
    if (line.block == MdBlock::Quote) ++*quotes;
    line = classify(line.content, line.contentColumn);
  }
  return line;
}

bool MdLine::isTableSeparator() const {
  return (block == MdBlock::TableRow || block == MdBlock::Text) && text.find('-') != std::string_view::npos &&
         text.find('|') != std::string_view::npos && text.find_first_not_of(kSeparator) == std::string_view::npos;
}

bool MdLine::opensFence(const bool whole) const {
  return block == MdBlock::Fence && (whole || mark != '`' || text.find_first_not_of(mark) == std::string_view::npos);
}

size_t mdWithoutPadding(char* const line, const size_t length, size_t& at) {
  const std::string_view text(line, length);
  const bool isMarks = text.find_first_not_of(kSeparator) == std::string_view::npos;
  size_t kept = std::min(text.find_first_not_of(" \t"), length);
  size_t movedAt = at;
  size_t run = 0;
  char before = '\0';
  for (size_t i = kept; i < length; ++i) {
    const char c = line[i];
    run = c == before ? run + 1 : 1;
    before = c;
    const bool isPadding = (c == ' ' && run > kMaxMarkerSpace) || (isMarks && c == '-' && run > kMinRule);
    if (!isPadding) line[kept++] = c;
    if (i + 1 == at) movedAt = kept;
  }
  at = movedAt;
  return kept;
}

MdFence MdFence::fromState(const uint16_t state) {
  MdFence fence;
  fence.mark_ = (state & kTildeState) != 0 ? '~' : '`';
  fence.length_ = static_cast<uint8_t>(state & 0xFF);
  return fence;
}

uint16_t MdFence::state() const {
  if (!isOpen() || quotes_ != 0) return 0;
  return static_cast<uint16_t>(length_ | (mark_ == '~' ? kTildeState : 0));
}

MdFence::Says MdFence::read(std::string_view& line) const {
  for (int i = 0; i < quotes_; ++i) {
    const MdLine quote = MdLine::classify(line);
    if (quote.block != MdBlock::Quote) return Says::Outside;
    line = quote.content;
  }
  const std::string_view text = mdTrimmed(line);
  return text.size() >= length_ && runOf(text, mark_) == text.size() ? Says::End : Says::Code;
}
