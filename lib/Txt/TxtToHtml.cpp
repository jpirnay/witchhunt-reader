#include "TxtToHtml.h"

#include <Logging.h>
#include <Memory.h>

#include <cstring>
#include <string_view>

#include "TxtHeading.h"

TxtHtmlWriter::TxtHtmlWriter(const TxtHtmlOptions& options, Print& out)
    : options_(options), html_(out), titlePending_(options.titled) {}

bool TxtHtmlWriter::feed(const uint8_t* data, const size_t size) {
  for (size_t i = 0; i < size && !html_.failed(); ++i) {
    utf8_.push(data[i], [this](const uint32_t cp, uint8_t) { codepoint(cp); });
  }
  return !html_.failed();
}

bool TxtHtmlWriter::finish() {
  utf8_.finish([this](const uint32_t cp, uint8_t) { codepoint(cp); });
  endLine();
  closeBlock();
  return html_.finish();
}

void TxtHtmlWriter::codepoint(const uint32_t cp) {
  const bool lineFeedOfCr = afterCr_ && cp == '\n';
  afterCr_ = cp == '\r';
  if (lineFeedOfCr || cp == 0) return;
  if (cp == '\n' || cp == '\r') {
    endLine();
  } else {
    text(txtShown(cp));
  }
}

void TxtHtmlWriter::text(const uint32_t cp) {
  char encoded[4];
  const size_t length = txtEncode(cp, encoded);
  if (txtIsBlank(cp)) {
    if (!lineHasText_) {
      lineIndented_ = true;
      if (cp != 0x3000 || options_.shape != TxtShape::Lines || titlePending_) return;
    }
    if (titlePending_) {  // one space, as in txtTitle()
      space_[0] = ' ';
      spaceLength_ = 1;
    } else if (spaceLength_ + length <= space_.size()) {
      // Held until more text follows. A run longer than this shows no wider.
      memcpy(space_.data() + spaceLength_, encoded, length);
      spaceLength_ += length;
    }
    return;
  }
  lineHasText_ = true;
  const std::string_view space(space_.data(), spaceLength_);
  const std::string_view character(encoded, length);
  html_.countVisible(space);
  html_.countVisible(character);
  add(space);
  add(character);
  spaceLength_ = 0;
}

// The start of a line waits in line_ until it is known whether it is a heading.
void TxtHtmlWriter::add(const std::string_view bytes) {
  if (!lineOpen_) {
    if (lineLength_ + bytes.size() <= line_.size()) {
      memcpy(line_.data() + lineLength_, bytes.data(), bytes.size());
      lineLength_ += bytes.size();
      return;
    }
    openLine(false);
  }
  html_.escape(bytes);
}

void TxtHtmlWriter::openLine(const bool whole) {
  const std::string_view start(line_.data(), lineLength_);
  // The scan and this read a heading by the same rule, so a contents list keeps its lines.
  const bool heading =
      titlePending_ || (options_.shape == TxtShape::Wrapped && whole && txtHeading(start).level != TxtLevel::None);
  if (options_.shape == TxtShape::Lines || lineIndented_ || heading || headingOpen_) closeBlock();
  if (blockOpen_) {
    html_.put("\n");
  } else {
    headingOpen_ = heading;
    asTitle_ = titlePending_;
    html_.put(asTitle_ ? "<h2>" : "<p>");
    blockOpen_ = true;
  }
  titlePending_ = false;
  lineOpen_ = true;
  html_.escape(start);
}

void TxtHtmlWriter::endLine() {
  if (lineHasText_) {
    if (!lineOpen_) openLine(true);
  } else {
    closeBlock();
  }
  lineLength_ = 0;
  spaceLength_ = 0;
  lineOpen_ = false;
  lineHasText_ = false;
  lineIndented_ = false;
}

void TxtHtmlWriter::closeBlock() {
  if (blockOpen_) html_.put(asTitle_ ? "</h2>\n" : "</p>\n");
  blockOpen_ = false;
  headingOpen_ = false;
  asTitle_ = false;
}

bool writeTxtHtml(const TxtRead read, void* ctx, const TxtHtmlOptions& options, Print& out) {
  constexpr size_t kReadBytes = 4096;
  const auto input = makeUniqueNoThrow<uint8_t[]>(kReadBytes);
  const auto writer = makeUniqueNoThrow<TxtHtmlWriter>(options, out);
  if (!input || !writer) {
    LOG_ERR("TXT", "No memory for the HTML writer");
    return false;
  }
  for (;;) {
    const int got = read(ctx, input.get(), kReadBytes);
    if (got < 0) {
      LOG_ERR("TXT", "Reading the text failed");
      return false;
    }
    if (got == 0) return writer->finish();
    if (!writer->feed(input.get(), static_cast<size_t>(got))) return false;
  }
}
