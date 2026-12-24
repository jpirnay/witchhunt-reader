#include "TableColumns.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>

#include "CjkLineBreak.h"
#include "TokenBoundary.h"
#include "VerticalDraw.h"
#include "htmlEntities.h"

namespace {

constexpr uint16_t kCellPadding = 2 * TABLE_CELL_PADDING;
constexpr uint16_t kLeastColumn = MIN_COL_INNER_WIDTH + kCellPadding;

TableColumnWidths evenWidths(const uint8_t columns, const uint16_t total) {
  // Each edge by its own division, so rounding does not drift across the columns. Idea from uxjulia/CrossInk.
  TableColumnWidths widths{};
  uint16_t left = 0;
  for (uint8_t c = 0; c < columns; ++c) {
    const auto right = static_cast<uint16_t>(static_cast<uint32_t>(total) * (c + 1) / columns);
    widths[c] = static_cast<uint16_t>(right - left);
    left = right;
  }
  return widths;
}

// The pixels the widths leave of `total`, one a column from the first.
void giveRest(TableColumnWidths& widths, const uint8_t columns, const uint16_t total) {
  uint32_t used = 0;
  for (uint8_t c = 0; c < columns; ++c) used += widths[c];
  for (uint8_t c = 0; used < total; c = static_cast<uint8_t>((c + 1) % columns), ++used) ++widths[c];
}

bool isOneOf(const char* name, const std::initializer_list<const char*> names) {
  return std::any_of(names.begin(), names.end(), [name](const char* n) { return strcmp(name, n) == 0; });
}

bool isHeading(const char* name) { return name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && name[2] == '\0'; }
bool isBold(const char* name) { return isOneOf(name, {"b", "strong"}) || isHeading(name); }
// The tags that end a word without white space.
bool endsWord(const char* name) {
  return isHeading(name) || isOneOf(name, {"p", "br", "div", "li", "dt", "dd", "pre", "blockquote", "hr"});
}

}  // namespace

TableColumnWidths divideTableWidth(const TableColumnNeeds& needs, const uint8_t columns, const uint16_t total) {
  if (columns == 0) return {};
  if (needs.columns != columns) return evenWidths(columns, total);

  const auto share = static_cast<uint16_t>(total / columns);
  TableColumnWidths least{};  // for the widest word
  TableColumnWidths most{};   // for the cell on one line
  uint32_t leastSum = 0;
  uint32_t mostSum = 0;
  bool fitsEvenly = true;
  const auto outer = [total](const uint16_t inner) {
    return static_cast<uint16_t>(std::clamp<uint32_t>(uint32_t{inner} + kCellPadding, kLeastColumn, total));
  };
  for (uint8_t c = 0; c < columns; ++c) {
    least[c] = outer(needs.of[c].word);
    // Before a picture is read its size is not known: it keeps the even share.
    if ((needs.pictures & (1u << c)) != 0) least[c] = std::max(least[c], share);
    most[c] = std::max(least[c], outer(needs.of[c].line));
    leastSum += least[c];
    mostSum += most[c];
    fitsEvenly = fitsEvenly && most[c] <= share;
  }
  if (fitsEvenly) return evenWidths(columns, total);

  TableColumnWidths widths{};  // 0: open yet
  uint32_t left = total;
  uint8_t open = columns;
  // A column that wants no more than its part of what is left gets what it wants, which leaves the others more; until
  // each of them wants more than its part. With `keepWords`, only where the others can still have their least.
  const auto settle = [&](const TableColumnWidths& wanted, const bool keepWords) {
    for (bool settled = true; settled && open > 0;) {
      settled = false;
      const uint32_t part = left / open;
      for (uint8_t c = 0; c < columns; ++c) {
        if (widths[c] != 0 || wanted[c] > part) continue;
        if (keepWords && left - wanted[c] < leastSum - least[c]) continue;
        widths[c] = wanted[c];
        left -= wanted[c];
        leastSum -= least[c];
        --open;
        settled = true;
      }
    }
  };
  if (mostSum <= total) {
    const uint32_t extra = (total - mostSum) / columns;
    for (uint8_t c = 0; c < columns; ++c) widths[c] = static_cast<uint16_t>(most[c] + extra);
  } else if (leastSum <= total) {
    settle(most, true);
    uint32_t wanted = 0;
    for (uint8_t c = 0; c < columns; ++c) wanted += widths[c] == 0 ? most[c] - least[c] : 0;
    const uint32_t extra = left - leastSum;
    for (uint8_t c = 0; c < columns; ++c) {
      if (widths[c] != 0) continue;
      widths[c] = static_cast<uint16_t>(least[c] + (wanted == 0 ? 0 : extra * (most[c] - least[c]) / wanted));
    }
  } else {
    settle(least, false);
    for (uint8_t c = 0; c < columns; ++c) {
      if (widths[c] == 0) widths[c] = static_cast<uint16_t>(left / open);
    }
  }
  giveRest(widths, columns, total);
  return widths;
}

bool TableColumnReader::begin(void* state) {
  parser_.setExternalState(state, stateBytes());
  renderer_.ensureFontReady(fontId_, " ");  // endWord() asks for its width
  // As the layout reads the chapter: HTML's bare void tags repaired.
  if (parser_.init(this, onStart, onEnd, onText, onEntity, /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean)) {
    return true;
  }
  LOG_ERR("TBL", "%s", parser_.errorString());
  return false;
}

bool TableColumnReader::feed(const uint8_t* data, const size_t size) {
  if (done_) return false;
  const size_t take = std::min<size_t>(size, kMaxBytes - fed_);
  fed_ += static_cast<uint32_t>(take);
  // XHTML that does not parse stops the layout there too; the rows before it stand.
  if (!parser_.feed(data, take)) done_ = true;
  return !done_ && fed_ < kMaxBytes;
}

void TableColumnReader::onStart(void* self, const char* name, const char** /*atts*/) {
  auto& r = *static_cast<TableColumnReader*>(self);
  if (r.done_) return;
  if (strcmp(name, "table") == 0) {
    if (r.parser_.elementStart() != 0) {  // one inside it: from here the layout sets paragraphs
      r.done_ = true;
      r.parser_.stop();
    }
  } else if (strcmp(name, "tr") == 0) {
    r.row_ = {};
  } else if (isOneOf(name, {"td", "th"})) {
    r.endCell();
    r.inCell_ = true;
    r.line_ = 0;
    r.spaceBefore_ = false;
    r.longestBytes_ = 0;
    r.wordWidth_ = 0;
    // Counted past the table's most, so that such a row is told from a whole one.
    if (r.row_.columns <= MAX_TABLE_COLS) ++r.row_.columns;
  } else if (r.inCell_ && isOneOf(name, {"img", "image", "svg"})) {
    r.endWord();
    if (r.row_.columns <= MAX_TABLE_COLS) r.row_.pictures |= static_cast<uint8_t>(1u << (r.row_.columns - 1));
  } else if (endsWord(name)) {
    r.endWord();
    r.spaceBefore_ = true;
  } else if (strcmp(name, "code") == 0) {
    r.wordWidth_ += r.codePad_;  // of the word it opens before
  }
  if (isBold(name)) ++r.bold_;
}

void TableColumnReader::onEnd(void* self, const char* name) {
  auto& r = *static_cast<TableColumnReader*>(self);
  if (r.done_) return;
  if (isOneOf(name, {"td", "th"})) {
    r.endCell();
  } else if (strcmp(name, "tr") == 0) {
    r.endCell();
    r.endRow();
  } else if (strcmp(name, "table") == 0) {
    r.done_ = true;
    r.parser_.stop();
  } else if (endsWord(name)) {
    r.endWord();
    r.spaceBefore_ = true;
  } else if (strcmp(name, "code") == 0) {
    r.wordWidth_ += r.codePad_;
  }
  if (isBold(name) && r.bold_ > 0) --r.bold_;
}

void TableColumnReader::onEntity(void* self, const char* text, const int size) {
  if (size < 3 || text[0] != '&' || text[size - 1] != ';') return;
  const char* const value = lookupHtmlEntity(text, static_cast<size_t>(size));
  if (value != nullptr) {
    onText(self, value, static_cast<int>(strlen(value)));
  } else {
    onText(self, text, size);
  }
}

void TableColumnReader::onText(void* self, const char* text, const int size) {
  auto& r = *static_cast<TableColumnReader*>(self);
  if (r.done_ || !r.inCell_ || r.row_.columns > MAX_TABLE_COLS) return;
  for (int i = 0; i < size; ++i) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80) {
      r.partialBytes_ = 0;
      if (byte == ' ' || byte == '\n' || byte == '\t' || byte == '\r') {
        r.endWord();
        r.spaceBefore_ = true;
      } else {
        r.character(byte, text + i, 1);
      }
      continue;
    }
    if ((byte & 0xC0) != 0x80) r.partialBytes_ = 0;
    if (r.partialBytes_ == sizeof(r.partial_)) continue;  // no character is longer
    r.partial_[r.partialBytes_++] = static_cast<char>(byte);
    const auto lead = static_cast<unsigned char>(r.partial_[0]);
    const uint8_t whole = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (r.partialBytes_ < whole) continue;
    char character[sizeof(r.partial_) + 1] = {};
    memcpy(character, r.partial_, whole);
    const auto* at = reinterpret_cast<const unsigned char*>(character);
    const uint32_t codepoint = utf8NextCodepoint(&at);
    r.partialBytes_ = 0;
    r.character(codepoint, character, whole);
  }
}

void TableColumnReader::character(const uint32_t codepoint, const char* bytes, size_t size) {
  constexpr uint32_t kNoBreakSpace = 0x00A0;
  constexpr uint32_t kSoftHyphen = 0x00AD;
  if (codepoint == kSoftHyphen || utf8IsDefaultIgnorable(codepoint)) return;
  if (last_ != 0 && (CjkLineBreak::isGapBetween(last_, codepoint) ||
                     (dashEnds_ && TokenBoundary::mayBreakAfterDash(last_, codepoint)))) {
    endWord();
  }
  // A dash that opens a word stays on it.
  dashEnds_ = last_ != 0;
  if (codepoint == kNoBreakSpace) {
    bytes = " ";
    size = 1;
  }
  if (wordBytes_ + size >= sizeof(word_)) measurePiece();
  memcpy(word_ + wordBytes_, bytes, size);
  wordBytes_ = static_cast<uint8_t>(wordBytes_ + size);
  last_ = codepoint;
}

void TableColumnReader::measurePiece() {
  if (wordBytes_ == 0) return;
  word_[wordBytes_] = '\0';
  const auto style = bold_ > 0 ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const bool oneCjk = utf8IsUnspacedCjk(last_) && wordBytes_ <= sizeof(partial_) && wordWidth_ == 0;
  uint16_t& cjk = cjkWidth_[bold_ > 0 ? 1 : 0];
  int width = oneCjk ? cjk : 0;
  if (width == 0) {
    // As the layout before it measures: a card font reads a letter it was not told of from the card, one at a time.
    renderer_.ensureFontReady(fontId_, word_);
    width = marks_ ? verticalTextAdvance(renderer_, fontId_, word_, style, TextScale(), *marks_)
                   : renderer_.getTextAdvanceX(fontId_, word_, style);
    if (oneCjk) cjk = static_cast<uint16_t>(std::max(width, 0));
  }
  wordWidth_ += static_cast<uint32_t>(std::max(width, 0));
  wordBytes_ = 0;
}

void TableColumnReader::endWord() {
  if (last_ == 0) return;
  // Once the line is as wide as the table only a wider word tells anything new, and one of half the bytes is not. A
  // cell with a paragraph in it then costs little more than its reading.
  const bool counts = line_ < total_ || wordWidth_ != 0 || 2 * wordBytes_ > longestBytes_;
  if (counts) {
    longestBytes_ = std::max(longestBytes_, wordBytes_);
    measurePiece();
    TableColumnNeeds::Column& column = row_.of[row_.columns - 1];
    column.word = static_cast<uint16_t>(std::max<uint32_t>(column.word, std::min<uint32_t>(wordWidth_, UINT16_MAX)));
    if (line_ < total_) {
      if (spaceBefore_ && line_ != 0) line_ += static_cast<uint32_t>(renderer_.getSpaceWidth(fontId_));
      line_ += wordWidth_;
    }
  }
  spaceBefore_ = false;
  wordBytes_ = 0;
  wordWidth_ = 0;
  last_ = 0;
  dashEnds_ = false;
}

void TableColumnReader::endCell() {
  if (!inCell_) return;
  if (row_.columns <= MAX_TABLE_COLS) {
    endWord();
    row_.of[row_.columns - 1].line = static_cast<uint16_t>(std::min<uint32_t>(line_, UINT16_MAX));
  }
  inCell_ = false;
}

void TableColumnReader::endRow() {
  if (row_.columns == 0 || row_.columns > MAX_TABLE_COLS) return;
  // The rows before a wider one each had a cell over several columns, or were short of one.
  if (row_.columns > needs_.columns) {
    needs_ = {};
    needs_.columns = row_.columns;
  }
  if (row_.columns < needs_.columns) return;
  for (uint8_t c = 0; c < needs_.columns; ++c) {
    needs_.of[c].word = std::max(needs_.of[c].word, row_.of[c].word);
    needs_.of[c].line = std::max(needs_.of[c].line, row_.of[c].line);
  }
  needs_.pictures |= row_.pictures;
}
