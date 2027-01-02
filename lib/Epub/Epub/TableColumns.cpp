#include "TableColumns.h"

#include <GfxRenderer.h>
#include <LetterSpacing.h>
#include <Logging.h>
#include <SaxParser/HtmlEntities.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>
#include <new>
#include <string_view>
#include <utility>

#include "BionicReading.h"
#include "CjkLineBreak.h"
#include "CjkPunctuation.h"
#include "SpacedGap.h"
#include "TokenBoundary.h"
#include "VerticalDraw.h"
#include "VisibleText.h"

namespace {

uint32_t lastCharacter(const char* text) {
  uint32_t last = 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (const uint32_t codepoint = utf8NextCodepoint(&p)) last = codepoint;
  return last;
}

constexpr uint16_t kCellPadding = 2 * TABLE_CELL_PADDING;
constexpr uint16_t kLeastColumn = MIN_COL_INNER_WIDTH + kCellPadding;
// A cut in a number counts as this many in a word: "10" over "0" reads as another number.
constexpr uint16_t kNumberWeight = 3;

// The lines a word of `px` pixels takes in `inner`.
uint32_t piecesOf(const uint32_t px, const uint32_t inner) { return std::max<uint32_t>(1, (px + inner - 1) / inner); }

uint32_t sumOf(const TableColumnWidths& widths) {
  uint32_t sum = 0;
  for (const uint16_t width : widths) sum += width;
  return sum;
}

// Narrows `widths`, each column as wide as its widest word, to `total`: again and again the column where a pixel costs
// the fewest cuts, to a width that ends a piece of one of its words. What the last step took too much goes back where a
// pixel saves the most. `floors`: what each keeps, together no more than `total`.
void narrowToFit(const TableColumnNeeds& needs, const TableColumnWidths& floors, const uint16_t total,
                 TableColumnWidths& widths) {
  constexpr uint32_t kPiecesTried = 4;  // from a word's pieces now, either way
  struct Step {
    uint8_t column = 0;
    uint16_t to = 0;
    uint32_t cuts = 0;    // more when it narrows, fewer when it widens
    uint32_t pixels = 0;  // that it brings or takes; 0: no step
  };
  const auto next = [&](const bool narrow, const uint32_t pixels) {
    Step best;
    for (uint8_t c = 0; c < needs.columns; ++c) {
      const TableColumnNeeds::Words& words = needs.of[c].words;
      const uint32_t cutsNow = words.cutsAt(widths[c] - kCellPadding);
      const auto consider = [&](const uint32_t wanted) {
        const uint32_t width = widths[c];
        const uint32_t to = std::max<uint32_t>(floors[c], wanted);
        if (narrow ? to >= width : to <= width || to - width > pixels) return;
        const uint32_t cuts = words.cutsAt(static_cast<uint16_t>(to - kCellPadding));
        // Taking more than is missing gains no more than what is missing.
        const Step step{c, static_cast<uint16_t>(to), narrow ? cuts - cutsNow : cutsNow - cuts,
                        narrow ? std::min(width - to, pixels) : to - width};
        if (!narrow && step.cuts == 0) return;
        const uint64_t mine = uint64_t{step.cuts} * best.pixels;
        const uint64_t its = uint64_t{best.cuts} * step.pixels;
        if (best.pixels == 0 || (narrow ? mine < its : mine > its)) best = step;
      };
      for (uint8_t w = 0; w < words.size; ++w) {
        const uint32_t px = words.of[w].px;
        const uint32_t now = piecesOf(px, widths[c] - kCellPadding);
        const uint32_t first = narrow ? now : now - std::min(now - 1, kPiecesTried);
        for (uint32_t pieces = first; pieces < first + kPiecesTried; ++pieces) {
          consider((px + pieces - 1) / pieces + kCellPadding);
        }
      }
      if (narrow) consider(floors[c]);
    }
    return best;
  };
  for (uint32_t sum = sumOf(widths); sum > total; sum = sumOf(widths)) {
    const Step step = next(true, sum - total);
    if (step.pixels == 0) return;
    widths[step.column] = step.to;
  }
  while (true) {
    const Step step = next(false, total - sumOf(widths));
    if (step.pixels == 0) return;
    widths[step.column] = step.to;
  }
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
bool isBold(const char* name) { return isOneOf(name, {"b", "strong", "th"}) || isHeading(name); }
// The tags that start a line of the cell, where they open and where they close: the layout's blocks, <br> and <hr>.
bool endsLine(const char* name) {
  return isHeading(name) ||
         isOneOf(name, {"p",          "br",         "div",    "li",     "dt",     "dd",     "dl",      "pre",
                        "blockquote", "hr",         "center", "figure", "header", "footer", "address", "details",
                        "summary",    "figcaption", "nav",    "hgroup", "form",   "legend", "fieldset"});
}

}  // namespace

void TableColumnNeeds::Words::add(const uint16_t px, const uint16_t weight) {
  uint8_t at = 0;
  while (at < size && of[at].px < px) ++at;
  const auto count = [](Width& width, const uint16_t more) {
    width.weight = static_cast<uint16_t>(std::min<uint32_t>(uint32_t{width.weight} + more, UINT16_MAX));
  };
  if (at < size && of[at].px == px) return count(of[at], weight);
  if (size == kMost) {
    // Of what would be one too many, the new one among them.
    uint8_t closest = 0;  // the lower one's place
    uint32_t least = UINT32_MAX;
    const auto widthAt = [&](const uint8_t i) { return i < at ? of[i] : i == at ? Width{px, weight} : of[i - 1]; };
    for (uint8_t i = 0; i < kMost; ++i) {
      const uint32_t moved = uint32_t{widthAt(i).weight} * (widthAt(i + 1).px - widthAt(i).px);
      if (moved < least) {
        least = moved;
        closest = i;
      }
    }
    if (closest == at) return count(of[at], weight);  // it goes into the one above it
    if (closest + 1 == at) {                          // the one below goes into it
      of[closest].px = px;
      return count(of[closest], weight);
    }
    const uint8_t gone = closest < at ? closest : static_cast<uint8_t>(closest - 1);
    count(of[gone + 1], of[gone].weight);
    std::copy(of.begin() + gone + 1, of.begin() + size, of.begin() + gone);
    --size;
    if (gone < at) --at;
  }
  std::copy_backward(of.begin() + at, of.begin() + size, of.begin() + size + 1);
  of[at] = {px, weight};
  ++size;
}

uint32_t TableColumnNeeds::Words::cutsAt(const uint16_t inner) const {
  uint32_t cuts = 0;
  for (uint8_t i = 0; i < size; ++i) cuts += of[i].weight * (piecesOf(of[i].px, inner) - 1);
  return cuts;
}

TableColumnWidths evenTableWidths(const uint8_t columns, const uint16_t total) {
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

TableColumnWidths divideTableWidth(const TableColumnNeeds& needs, const uint16_t total) {
  const uint8_t columns = needs.columns;
  if (total < uint32_t{columns} * kLeastColumn) return evenTableWidths(columns, total);
  if (columns == 0) return {};

  const auto share = static_cast<uint16_t>(total / columns);
  TableColumnWidths floors{};
  TableColumnWidths least{};  // for the widest word
  TableColumnWidths most{};   // for the cell on one line
  uint32_t leastSum = 0;
  uint32_t mostSum = 0;
  bool fitsEvenly = true;
  const auto outer = [total](const uint16_t inner) {
    return static_cast<uint16_t>(std::clamp<uint32_t>(uint32_t{inner} + kCellPadding, kLeastColumn, total));
  };
  for (uint8_t c = 0; c < columns; ++c) {
    // Before a picture is read its size is not known: it keeps the even share.
    floors[c] = (needs.pictures & (1u << c)) != 0 ? share : kLeastColumn;
    least[c] = std::max(floors[c], outer(needs.of[c].word));
    most[c] = std::max(least[c], outer(needs.of[c].line));
    leastSum += least[c];
    mostSum += most[c];
    fitsEvenly = fitsEvenly && most[c] <= share;
  }
  if (fitsEvenly) return evenTableWidths(columns, total);
  if (leastSum > total) {
    narrowToFit(needs, floors, total, least);
    leastSum = sumOf(least);
  }

  TableColumnWidths widths{};  // 0: open yet
  uint32_t left = total;
  uint8_t open = columns;
  if (mostSum <= total) {
    const uint32_t extra = (total - mostSum) / columns;
    for (uint8_t c = 0; c < columns; ++c) widths[c] = static_cast<uint16_t>(most[c] + extra);
  } else {
    // A column whose line is no more than its part of what is left gets it, where the others can still have their
    // least. That leaves them more, until each of them wants more than its part.
    for (bool settled = true; settled && open > 0;) {
      settled = false;
      const uint32_t part = left / open;
      for (uint8_t c = 0; c < columns; ++c) {
        if (widths[c] != 0 || most[c] > part || left - most[c] < leastSum - least[c]) continue;
        widths[c] = most[c];
        left -= most[c];
        leastSum -= least[c];
        --open;
        settled = true;
      }
    }
    uint32_t wanted = 0;
    for (uint8_t c = 0; c < columns; ++c) wanted += widths[c] == 0 ? most[c] - least[c] : 0;
    const uint32_t extra = left - leastSum;
    for (uint8_t c = 0; c < columns; ++c) {
      if (widths[c] != 0) continue;
      widths[c] = static_cast<uint16_t>(least[c] + (wanted == 0 ? 0 : extra * (most[c] - least[c]) / wanted));
    }
  }
  giveRest(widths, columns, total);
  return widths;
}

bool TableColumnReader::begin(void* state, const bool broken) {
  const bool styled = styles_ != nullptr;
  parser_.setExternalState(state, parserBytes(styled));
  kept_ = new (static_cast<uint8_t*>(state) + parserBytes(styled)) Kept{};
  renderer_.ensureFontReady(fontId_, " ");  // endWord() asks for its width
  // As the layout reads the chapter: HTML's bare void tags repaired.
  if (parser_.init(this, onStart, onEnd, onText, onEntity, /*htmlVoidTagRepair=*/true, profile(styled))) {
    if (broken) parser_.expectErrors();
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

void TableColumnReader::onStart(void* self, const char* name, const char** atts) {
  auto& r = *static_cast<TableColumnReader*>(self);
  if (r.done_) return;
  CellStyles::Style style;
  if (r.skippedAt_ == 0 && r.styles_ != nullptr && r.level_ > 0) style = r.styles_->styleOf(name, atts, r.level_);
  // As if it were not there, it does not even end a word: hidden by the book, or a tag the page leaves out.
  if (r.skippedAt_ != 0 || style.hidden || VisibleText::isSkippedTag(name)) {
    r.nest(r.isBoldNow());
    if (r.skippedAt_ == 0) r.skippedAt_ = r.level_;
    return;
  }
  if (strcmp(name, "table") == 0) {
    if (r.parser_.elementStart() != 0) {  // one inside it: from here the layout sets paragraphs
      r.done_ = true;
      r.parser_.stop();
    }
  } else if (strcmp(name, "tr") == 0) {
    r.endRow();  // one still open ends here, as in the layout
  } else if (isOneOf(name, {"td", "th"})) {
    r.endCell();
    r.inCell_ = true;
    r.line_ = 0;
    r.widestLine_ = 0;
    r.spaceBefore_ = false;
    r.longestBytes_ = 0;
    r.gaps_ = 0;
    r.wordWidth_ = 0;
    // Counted past the table's most, so that such a row is told from a whole one.
    if (r.kept_->row.columns <= MAX_TABLE_COLS) ++r.kept_->row.columns;
  } else if (r.inCell_ && isOneOf(name, {"img", "image", "svg"})) {
    r.endWord();
    TableColumnNeeds& row = r.kept_->row;
    if (row.columns <= MAX_TABLE_COLS) row.pictures |= static_cast<uint8_t>(1u << (row.columns - 1));
  } else if (endsLine(name)) {
    r.endLine();
  } else if (strcmp(name, "code") == 0) {
    r.wordWidth_ += r.codePad_;  // of the word it opens before
  }
  r.open(name, style.weight);
  if (style.wordsHidden && r.wordsSkippedAt_ == 0) r.wordsSkippedAt_ = r.level_;
  if (r.preAt_ == 0 && strcmp(name, "pre") == 0) r.preAt_ = r.level_;
  if (r.shiftedAt_ == 0 && isOneOf(name, {"sup", "sub"})) r.shiftedAt_ = r.level_;
}

void TableColumnReader::onEnd(void* self, const char* name) {
  auto& r = *static_cast<TableColumnReader*>(self);
  if (r.done_) return;
  if (r.skippedAt_ != 0) {
    r.close();
    if (r.level_ < r.skippedAt_) r.skippedAt_ = 0;
    return;
  }
  if (isOneOf(name, {"td", "th"})) {
    r.endCell();
  } else if (strcmp(name, "tr") == 0) {
    r.endRow();
  } else if (strcmp(name, "table") == 0) {
    r.done_ = true;
    r.parser_.stop();
  } else if (endsLine(name)) {
    r.endLine();
  } else if (strcmp(name, "code") == 0) {
    r.wordWidth_ += r.codePad_;
  }
  r.close();
  if (r.level_ < r.wordsSkippedAt_) r.wordsSkippedAt_ = 0;
  if (r.level_ < r.preAt_) r.preAt_ = 0;
  if (r.level_ < r.shiftedAt_) r.shiftedAt_ = 0;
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
  if (r.done_ || !r.inCell_ || r.kept_->row.columns > MAX_TABLE_COLS) return;
  if (r.skippedAt_ != 0 || r.wordsSkippedAt_ != 0) return;
  for (int i = 0; i < size; ++i) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80) {
      r.partialBytes_ = 0;
      if (byte == '\n' && r.preAt_ != 0) {
        r.endLine();
      } else if (byte == ' ' || byte == '\n' || byte == '\t' || byte == '\r') {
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
  // A superscript or subscript stays with the text it stands on, and what follows it meets that text
  // (ParsedText::leftOfSeam).
  const bool shifted = shiftedAt_ != 0;
  const bool startsMark = shifted && !lastShifted_ && last_ != 0;
  if (last_ == 0) markStandsOn_ = 0;
  if (startsMark) {
    markStandsOn_ = last_;
    measurePiece();  // for the character's em: its gaps are of that
  }
  const uint32_t left = lastShifted_ && !shifted && markStandsOn_ != 0 ? markStandsOn_ : last_;
  lastShifted_ = shifted;
  if (last_ != 0 && !startsMark &&
      (CjkLineBreak::isGapBetween(left, codepoint) ||
       (dashEnds_ && TokenBoundary::mayBreakAfterDash(left, codepoint)))) {
    if (cjkLatinGap_ && gaps_ < UINT8_MAX && CjkPunctuation::takesCjkLatinGap(left, codepoint)) ++gaps_;
    endWord();
  }
  // A dash that opens a word stays on it.
  dashEnds_ = last_ != 0;
  if (first_ == 0) first_ = codepoint;
  if (codepoint == kNoBreakSpace) {
    if (!spacing_.isDefault()) {
      // As wide as a gap between two words. What follows it is not read yet: taken for what makes it wider.
      measurePiece();
      wordWidth_ += static_cast<uint32_t>(gapBetween(last_, spacing_.letterHundredths > 0 ? 'x' : 0));
      last_ = beforePiece_ = codepoint;
      return;
    }
    bytes = " ";
    size = 1;
  }
  if (wordBytes_ + size >= sizeof(word_)) measurePiece();
  memcpy(word_ + wordBytes_, bytes, size);
  wordBytes_ = static_cast<uint8_t>(wordBytes_ + size);
  last_ = codepoint;
  digit_ = digit_ || (codepoint >= '0' && codepoint <= '9');
}

bool TableColumnReader::isBoldByCssOnly(const char* name, const CssFontWeight weight) {
  return weight == CssFontWeight::Bold && !isBold(name);
}

void TableColumnReader::open(const char* name, const std::optional<CssFontWeight> weight) {
  bool bold = isBoldNow();
  if (level_ > 0) {
    if (weight.value_or(CssFontWeight::Inherit) != CssFontWeight::Inherit) {
      bold = *weight == CssFontWeight::Bold;
    } else if (!weight && isBold(name)) {
      bold = true;
    }
  }
  // The letters before the tag are in the weight they were read in: a word is still open where its </b> stands.
  if (bold != isBoldNow()) measurePiece();
  nest(bold);
}

void TableColumnReader::nest(const bool bold) {
  bold_ = bold_ << 1 | (bold ? 1 : 0);
  ++level_;
}

void TableColumnReader::close() {
  if (level_ == 0) return;
  const uint64_t around = bold_ >> 1;
  if ((around & 1) != (bold_ & 1)) measurePiece();
  bold_ = around;
  --level_;
}

int TableColumnReader::advanceOf(const char* text, const bool bold) const {
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  return marks_ ? verticalTextAdvance(renderer_, fontId_, text, style, TextScale(), *marks_)
                : renderer_.getTextAdvanceX(fontId_, text, style,
                                            renderer_.letterSpacingFP(fontId_, spacing_.letterHundredths));
}

int TableColumnReader::seamAfter(const uint32_t left, const char* text) const {
  if (spacing_.letterHundredths == 0 || left == 0) return 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  if (!letter_spacing::between(left, utf8NextCodepoint(&p))) return 0;
  return renderer_.snapSpaceAdvance(fontId_, renderer_.letterSpacingFP(fontId_, spacing_.letterHundredths));
}

int TableColumnReader::gapBetween(const uint32_t left, const uint32_t right) const {
  if (spacing_.isDefault()) return renderer_.getSpaceWidth(fontId_);
  return spacedGap(renderer_, fontId_, TextScale(), spacing_,
                   renderer_.spaceGlyphAdvanceFP(fontId_, EpdFontFamily::REGULAR),
                   letter_spacing::takes(left) && letter_spacing::takes(right));
}

void TableColumnReader::measurePiece() {
  if (wordBytes_ == 0) return;
  word_[wordBytes_] = '\0';
  const bool oneCjk = utf8IsUnspacedCjk(last_) && wordBytes_ <= sizeof(partial_) && wordWidth_ == 0;
  uint16_t& cjk = cjkWidth_[isBoldNow() ? 1 : 0];
  int width = oneCjk ? cjk : 0;
  if (width == 0) {
    // As the layout before it measures: a card font reads a letter it was not told of from the card, one at a time.
    renderer_.ensureFontReady(fontId_, word_);
    width = seamAfter(beforePiece_, word_);
    if (bionic_ && !isBoldNow()) {
      uint32_t before = 0;
      bionic_reading::forEachPiece(std::string_view(word_, wordBytes_),
                                   [&](const size_t start, const size_t end, const bool bold) {
                                     const char after = std::exchange(word_[end], '\0');
                                     width += seamAfter(before, word_ + start) + advanceOf(word_ + start, bold);
                                     before = lastCharacter(word_ + start);
                                     word_[end] = after;
                                   });
    } else {
      width += advanceOf(word_, isBoldNow());
    }
    if (oneCjk) cjk = static_cast<uint16_t>(std::max(width, 0));
  }
  wordWidth_ += static_cast<uint32_t>(std::max(width, 0));
  wordBytes_ = 0;
  beforePiece_ = last_;
}

void TableColumnReader::endWord() {
  if (last_ == 0) return;
  // Once a line is as wide as the table only a wider word tells anything new, and one of half the bytes is not. A
  // cell with a paragraph in it then costs little more than its reading.
  const bool counts = std::max(line_, widestLine_) < total_ || wordWidth_ != 0 || 2 * wordBytes_ > longestBytes_;
  if (counts) {
    longestBytes_ = std::max(longestBytes_, wordBytes_);
    measurePiece();
    TableColumnNeeds::Column& column = kept_->row.of[kept_->row.columns - 1];
    const auto width = static_cast<uint16_t>(std::min<uint32_t>(wordWidth_, UINT16_MAX));
    column.word = std::max(column.word, width);
    if (width > MIN_COL_INNER_WIDTH) column.words.add(width, digit_ ? kNumberWeight : 1);
    if (line_ < total_) {
      if (spaceBefore_ && line_ != 0) line_ += static_cast<uint32_t>(gapBetween(lineLast_, first_));
      line_ += wordWidth_;
    }
  }
  lineLast_ = last_;
  spaceBefore_ = false;
  wordBytes_ = 0;
  wordWidth_ = 0;
  first_ = 0;
  last_ = 0;
  beforePiece_ = 0;
  dashEnds_ = false;
  digit_ = false;
}

void TableColumnReader::endLine() {
  endWord();
  // Of the character's em, which the characters beside the gaps have shown by now.
  const uint32_t em = std::max(cjkWidth_[0], cjkWidth_[1]);
  widestLine_ = std::max(widestLine_, line_ + gaps_ * ((em * CjkPunctuation::kCjkLatinGap + 4) / 8));
  line_ = 0;
  gaps_ = 0;
  spaceBefore_ = false;
}

void TableColumnReader::endCell() {
  if (!inCell_) return;
  if (kept_->row.columns <= MAX_TABLE_COLS) {
    endLine();
    kept_->row.of[kept_->row.columns - 1].line = static_cast<uint16_t>(std::min<uint32_t>(widestLine_, UINT16_MAX));
  }
  inCell_ = false;
}

void TableColumnReader::endRow() {
  endCell();
  countRow();
  kept_->row = {};
}

void TableColumnReader::countRow() {
  if (kept_->row.columns == 0 || kept_->row.columns > MAX_TABLE_COLS) return;
  // The rows before a wider one each had a cell over several columns, or were short of one.
  if (kept_->row.columns > kept_->needs.columns) {
    kept_->needs = {};
    kept_->needs.columns = kept_->row.columns;
  }
  if (kept_->row.columns < kept_->needs.columns) return;
  for (uint8_t c = 0; c < kept_->needs.columns; ++c) {
    TableColumnNeeds::Column& all = kept_->needs.of[c];
    const TableColumnNeeds::Column& row = kept_->row.of[c];
    all.word = std::max(all.word, row.word);
    all.line = std::max(all.line, row.line);
    for (uint8_t w = 0; w < row.words.size; ++w) all.words.add(row.words.of[w].px, row.words.of[w].weight);
  }
  kept_->needs.pictures |= kept_->row.pictures;
}
