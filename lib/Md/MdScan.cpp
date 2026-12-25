#include "MdScan.h"

#include <TxtHeading.h>

#include <array>

#include "MdInline.h"

static_assert(sizeof(MdScan) <= 2432);

bool MdScan::feed(const uint8_t* data, const size_t size) {
  const auto onCodepoint = [this](const uint32_t cp, const uint8_t bytes) { this->onCodepoint(cp, bytes); };
  for (size_t i = 0; i < size && !stopped_; ++i) {
    bom_.push(data[i]);
    utf8_.push(data[i], onCodepoint);
  }
  return !stopped_;
}

bool MdScan::finish() {
  utf8_.finish([this](const uint32_t cp, const uint8_t bytes) { onCodepoint(cp, bytes); });
  lines_.finish([this](const MdLines::Piece& piece) { onPiece(piece); });
  // What follows the last text is nobody's: a download that broke off can be padded with megabytes of NUL.
  cutAt(textEnd_);
  if (stopped_) return false;
  if (textEnd_ == 0) result_.nulBytes = nulsHeld_;
  result_.utf16Bom = bom_.isFound();
  result_.language = scripts_.language();
  return true;
}

void MdScan::onCodepoint(const uint32_t cp, const uint8_t bytes) {
  const uint32_t start = offset_;
  offset_ += bytes;
  if (cp == 0) nulsHeld_++;
  if (cp == TxtUtf8::kBad) result_.badSequences++;
  if (start < ScriptCount::kBytes && !fence_.isOpen()) {  // code is in no language
    if (cp == '\n' || cp == '\r') {
      scripts_.endLine();
    } else if (cp != 0) {
      scripts_.add(txtShown(cp));
    }
  }
  lines_.push(cp, bytes, [this](const MdLines::Piece& piece) { onPiece(piece); });
  if (cp != 0 && !txtIsBlank(txtShown(cp))) {
    textEnd_ = offset_;
    result_.nulBytes += nulsHeld_;
    nulsHeld_ = 0;
  }
}

void MdScan::onPiece(const MdLines::Piece& piece) {
  if (stopped_) return;
  if (piece.begin - spine_.begin >= kSpineHardBytes && spineHasText_) {
    cutAt(piece.begin);
  } else if (!piece.first) {
    return;
  }
  // Where the line was cut in two, the writer takes the rest for a line.
  startLine(piece);
}

void MdScan::startLine(const MdLines::Piece& piece) {
  std::string_view code = piece.text;
  if (fence_.isOpen()) {
    switch (fence_.read(code)) {
      case MdFence::Says::Code:
        spineHasText_ = spineHasText_ || !mdTrimmed(code).empty();
        return;
      case MdFence::Says::End:
        fence_ = {};
        return;
      case MdFence::Says::Outside:
        fence_ = {};
        break;
    }
  }

  const MdLine line = MdLine::classify(piece.text);
  if (line.block == MdBlock::Blank) {
    afterBlank_ = true;
    return;
  }
  const bool cuts = (line.inToc() && (line.number == 1 || spineHeadings_ >= kSpineHeadings)) ||
                    (afterBlank_ && line.column == 0 && piece.begin - spine_.begin >= kSpineBytes);
  if (cuts && spineHasText_) cutAt(piece.begin);
  if (line.inToc()) onHeading(line, piece.begin);
  int quotes = 0;
  const MdLine innermost = line.innermost(&quotes);
  if (innermost.block == MdBlock::Fence) fence_ = MdFence(innermost, quotes);
  afterBlank_ = false;
  spineHasText_ = true;
}

void MdScan::onHeading(const MdLine& line, const uint32_t offset) {
  spineHeadings_++;
  std::array<char, kTitleBytes> title;
  size_t length = MdInline::plain(line.content, title.data(), title.size());
  length = txtTitle({title.data(), length}, title.data());
  if (length == 0 || stopped_) return;
  stopped_ = !sink_.onHeading({offset, static_cast<uint8_t>(line.number - 1), {title.data(), length}});
}

void MdScan::cutAt(const uint32_t offset) {
  if (stopped_ || offset <= spine_.begin) return;
  spine_.end = offset;
  result_.spines++;
  stopped_ = !sink_.onSpine(spine_);
  fence_ = MdFence::fromState(fence_.state());
  spine_ = {.begin = offset, .end = offset, .state = fence_.state()};
  spineHasText_ = false;
  spineHeadings_ = 0;
  afterBlank_ = false;
}
