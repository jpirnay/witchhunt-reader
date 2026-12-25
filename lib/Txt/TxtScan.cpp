#include "TxtScan.h"

#include <algorithm>
#include <cstring>

static_assert(sizeof(TxtScan) <= 2304);

namespace {

constexpr uint32_t kShapeMinLines = 20;
constexpr uint8_t kShapeMinColumns = 60;  // verse is as even as wrapped prose, and narrower
constexpr uint8_t kShapeMaxColumns = 100;

constexpr uint8_t rankOf(const TxtLevel level) {
  return static_cast<uint8_t>(static_cast<uint8_t>(TxtLevel::Book) - static_cast<uint8_t>(level));
}
static_assert(rankOf(TxtLevel::Section) < kTextRanks);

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
  result_.formatByte = static_cast<uint8_t>(result_.shape);
  result_.language = scripts_.language();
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
  onText(txtShown(cp), start);
}

void TxtScan::onText(const uint32_t cp, const uint32_t start) {
  if (lineOverflow_ && start - spine_.begin >= kSpineHardBytes) {
    closeHeadings();  // this line is their text
    if (spine_.begin <= lineBegin_) spineHasText_ = true;
    if (start - spine_.begin >= kSpineHardBytes) cutAt(start);
  }

  if (start < ScriptCount::kBytes) scripts_.add(cp);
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
    if (heading.level != TxtLevel::None) {
      addHeading(heading);
    } else {
      closeHeadings();
      // Unless the line was cut, and all its text went out before the cut.
      if (spine_.begin <= lineBegin_) spineHasText_ = true;
    }
  }
  lineBegin_ = next;
  lineLength_ = 0;
  scripts_.endLine();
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
  kept.length = static_cast<uint16_t>(txtTitle(heading.title, kept.text.data()));
  headingCount_++;
}

void TxtScan::closeHeadings() {
  if (headingCount_ == 0) return;
  const size_t held = std::min<size_t>(headingCount_, kHeadingsKept);
  // Of a contents list only the end can be real: a part, its volume and its chapter, each below the one before.
  size_t first = 0;
  if (headingCount_ >= kContentsList) {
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
  const bool titled = spine_.level != TxtLevel::None;
  stopped_ = (titled && !sink_.onHeading({spine_.begin, rankOf(spine_.level), {spine_.text.data(), spine_.length}})) ||
             !sink_.onSpine({spine_.begin, end, titled ? kTxtTitled : kTxtUntitled});
}

void TxtScan::cutAt(const uint32_t offset) {
  if (!spineHasText_) return;
  emitUpTo(offset);
  spine_.begin = offset;
  spine_.length = 0;
  spine_.level = TxtLevel::None;
  spineHasText_ = false;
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
