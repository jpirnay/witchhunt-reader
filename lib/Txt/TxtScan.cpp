#include "TxtScan.h"

#include <Utf8.h>

#include <algorithm>
#include <cstring>
#include <iterator>

static_assert(sizeof(TxtScan) <= 2048);

namespace {

constexpr uint32_t kLanguageBytes = 64 * 1024;
constexpr uint32_t kShapeMinLines = 20;
constexpr uint8_t kShapeMinColumns = 60;  // verse is as even as wrapped prose, and narrower
constexpr uint8_t kShapeMaxColumns = 100;

// Common characters only one of the two scripts writes, in codepoint order.
constexpr char16_t kTraditional[] = u"來個們問國對後從時書會東為無當發經聞與見話語說讀車這進過還長門開間關馬";
constexpr char16_t kSimplified[] = u"与东个为书从们会关发后国对开当无时来经见话语说读车过还这进长门问间闻马";
static_assert(std::size(kTraditional) == std::size(kSimplified));
static_assert(std::is_sorted(std::begin(kTraditional), std::end(kTraditional) - 1));
static_assert(std::is_sorted(std::begin(kSimplified), std::end(kSimplified) - 1));

template <size_t N>
bool isIn(const char16_t (&sorted)[N], const uint32_t cp) {
  return cp <= 0xFFFF && std::binary_search(std::begin(sorted), std::end(sorted) - 1, static_cast<char16_t>(cp));
}

bool isHan(const uint32_t cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0x20000 && cp <= 0x3FFFD);
}

// Letters of the scripts that are not Han, kana or Hangul, near enough to weigh them against those.
bool isOtherLetter(const uint32_t cp) {
  if (cp < 0x80) return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
  return cp >= 0xC0 && !(cp >= 0x2000 && cp <= 0x303F) && !(cp >= 0xFE00 && cp <= 0xFFFF);
}

}  // namespace

bool TxtScan::feed(const uint8_t* data, const size_t size) {
  for (size_t i = 0; i < size && !stopped_; ++i) {
    if (firstCount_ < firstBytes_.size()) firstBytes_[firstCount_++] = data[i];
    utf8_.push(data[i], [this](const uint32_t cp, const uint8_t bytes) { onCodepoint(cp, bytes); });
  }
  return !stopped_;
}

bool TxtScan::finish() {
  utf8_.finish([this](const uint32_t cp, const uint8_t bytes) { onCodepoint(cp, bytes); });
  if (stopped_) return false;
  if (afterCr_ || offset_ > lineBegin_) endLine(offset_);
  closeHeadings();
  // What follows the last text is nobody's: a download that broke off can be padded with megabytes of NUL.
  if (spineHasText_) emitUpTo(textEnd_);
  if (stopped_) return false;
  result_.utf16Bom = firstCount_ == 2 && ((firstBytes_[0] == 0xFF && firstBytes_[1] == 0xFE) ||
                                          (firstBytes_[0] == 0xFE && firstBytes_[1] == 0xFF));
  settleShape();
  settleLanguage();
  return true;
}

void TxtScan::onCodepoint(const uint32_t cp, const uint8_t bytes) {
  const uint32_t start = offset_;
  offset_ += bytes;
  // A line ends at LF, CR or CR LF. After a CR the next character says which.
  if (afterCr_) {
    afterCr_ = false;
    const uint32_t next = cp == '\n' ? offset_ : start;
    endLine(next);
    cutLongSpine(next);
    if (cp == '\n') return;
  }
  if (cp == '\r') {
    afterCr_ = true;
    return;
  }
  if (cp == '\n') {
    endLine(offset_);
    cutLongSpine(offset_);
    return;
  }
  if (cp == 0) {  // left out of the HTML too
    result_.nulBytes++;
    return;
  }
  if (cp == TxtUtf8::kBad) result_.badSequences++;
  onText(cp == TxtUtf8::kBad ? REPLACEMENT_GLYPH : cp < 0x20 && cp != '\t' ? ' ' : cp, start);
}

void TxtScan::onText(const uint32_t cp, const uint32_t start) {
  if (lineOverflow_ && start - spine_.begin >= kSpineHardBytes) {
    closeHeadings();  // this line is their text
    if (spine_.begin <= lineBegin_) spineHasText_ = true;
    if (start - spine_.begin >= kSpineHardBytes) cutAt(start);
  }

  if (start < kLanguageBytes) countScript(cp);
  if (columns_ < kMaxColumns) columns_ = static_cast<uint8_t>(std::min(kMaxColumns + 0, columns_ + txtColumns(cp)));

  const bool blank = txtIsBlank(cp);
  if (blank && !lineHasText_) return;
  if (!blank) {
    lineHasText_ = true;
    columnsToText_ = columns_;
    textEnd_ = offset_;
    if (spine_.begin > lineBegin_) spineHasText_ = true;  // the line was cut, and this is of its rest
  }
  char encoded[4];
  const size_t length = txtEncode(cp, encoded);
  if (lineLength_ + length <= line_.size()) {
    memcpy(line_.data() + lineLength_, encoded, length);
    lineLength_ = static_cast<uint16_t>(lineLength_ + length);
  } else if (!blank) {
    lineOverflow_ = true;
  }
}

void TxtScan::endLine(const uint32_t next) {
  if (lineHasText_) {
    textLines_++;
    lineWidths_[columnsToText_]++;
    const TxtHeading heading = lineOverflow_ ? TxtHeading{} : txtHeading(std::string_view(line_.data(), lineLength_));
    if (heading.level != 0) {
      addHeading(heading);
    } else {
      closeHeadings();
      // Unless the line was cut, and all its text went out before the cut.
      if (spine_.begin <= lineBegin_) spineHasText_ = true;
    }
  }
  lineBegin_ = next;
  lineLength_ = 0;
  inOtherWord_ = false;
  lineOverflow_ = false;
  lineHasText_ = false;
  columns_ = 0;
  columnsToText_ = 0;
}

void TxtScan::cutLongSpine(const uint32_t next) {
  // What is known to be this spine's: all of it, or up to the oldest heading that may yet begin the next.
  const uint32_t settled = headingCount_ == 0              ? next
                           : headingCount_ > kHeadingsKept ? headings_[0].begin
                                                           : spine_.begin;
  // Blank lines do not fill a spine.
  if (std::min(settled, textEnd_) - spine_.begin >= kSpineBytes && textEnd_ > spine_.begin) {
    if (headingCount_ != 0) spineHasText_ = true;  // the headings before that one
    cutAt(settled);
  }
}

void TxtScan::addHeading(const TxtHeading& heading) {
  if (headingCount_ >= kHeadingsKept) {
    std::copy(headings_.begin() + 1, headings_.end(), headings_.begin());
  }
  Title& kept = headings_[std::min<size_t>(headingCount_, kHeadingsKept - 1)];
  kept.begin = lineBegin_;
  kept.level = heading.level;
  kept.length = static_cast<uint16_t>(heading.title.size());
  memcpy(kept.text.data(), heading.title.data(), heading.title.size());
  headingCount_++;
}

void TxtScan::closeHeadings() {
  if (headingCount_ == 0) return;
  const size_t held = std::min<size_t>(headingCount_, kHeadingsKept);
  // Of a contents list only the end can be real: a part, its volume and its chapter, each below the one before.
  size_t first = 0;
  if (headingCount_ >= kHeadingsKept) {
    first = held - 1;
    while (first > 0 && headings_[first - 1].level > headings_[first].level) first--;
  }
  if (headingCount_ > held || first > 0) spineHasText_ = true;  // the list stays in the spine before
  headingCount_ = 0;
  for (size_t i = first; i < held && !stopped_; ++i) {
    // Blank lines before the first heading go with it.
    const uint32_t begin = spineHasText_ ? headings_[i].begin : spine_.begin;
    emitUpTo(begin);
    spine_ = headings_[i];
    spine_.begin = begin;
    spineHasText_ = true;
  }
}

void TxtScan::emitUpTo(const uint32_t end) {
  if (stopped_ || end <= spine_.begin) return;
  result_.spines++;
  if (!sink_.onSpine({spine_.begin, end, std::string_view(spine_.text.data(), spine_.length), spine_.level}))
    stopped_ = true;
}

void TxtScan::cutAt(const uint32_t offset) {
  if (!spineHasText_) return;
  emitUpTo(offset);
  spine_.begin = offset;
  spine_.length = 0;
  spine_.level = 0;
  spineHasText_ = false;
}

void TxtScan::countScript(const uint32_t cp) {
  if (isHan(cp)) {
    han_++;
    if (isIn(kTraditional, cp)) traditional_++;
    if (isIn(kSimplified, cp)) simplified_++;
  } else if (utf8IsKana(cp)) {
    kana_++;
  } else if (utf8IsHangul(cp)) {
    hangul_++;
  }
  const bool inWord = isOtherLetter(cp) && !utf8IsHangul(cp) && !utf8IsKana(cp) && !isHan(cp);
  if (inWord && !inOtherWord_) otherWords_++;
  inOtherWord_ = inWord;
}

void TxtScan::settleShape() {
  if (textLines_ < kShapeMinLines) return;
  // The width of line number nine tenths, counted from the narrowest.
  const uint32_t rank = static_cast<uint32_t>(uint64_t{textLines_} * 9 / 10);
  uint32_t seen = 0;
  uint8_t wide = 0;
  for (size_t i = 0; i < lineWidths_.size(); ++i) {
    seen += lineWidths_[i];
    if (seen > rank) {
      wide = static_cast<uint8_t>(i);
      break;
    }
  }
  result_.lineColumns = wide;
  uint32_t near = 0;
  for (uint32_t i = 0; i < lineWidths_.size(); ++i) {
    if (100 * i >= 85U * wide && 100 * i <= 110U * wide) near += lineWidths_[i];
  }
  // Rather lines when in doubt: a poem run together is worse than a paragraph kept in its lines.
  if (wide >= kShapeMinColumns && wide <= kShapeMaxColumns && uint64_t{near} * 2 >= textLines_)
    result_.shape = TxtShape::Wrapped;
}

void TxtScan::settleLanguage() {
  const uint32_t cjk = han_ + kana_ + hangul_;
  if (cjk == 0 || uint64_t{cjk} * 10 < uint64_t{cjk + otherWords_} * 3) return;
  if (hangul_ * 2 >= cjk) {
    result_.language = "ko";
  } else if (kana_ * 20 >= han_ + kana_) {
    result_.language = "ja";
  } else {
    result_.language = traditional_ > simplified_ ? "zh-Hant" : simplified_ > traditional_ ? "zh-Hans" : "zh";
  }
}
