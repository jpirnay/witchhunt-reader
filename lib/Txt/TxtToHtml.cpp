#include "TxtToHtml.h"

#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>
#include <string_view>

#include "TxtHeading.h"

TxtHtmlWriter::TxtHtmlWriter(const TxtHtmlOptions& options, Print& out)
    : options_(options), out_(out), titlePending_(options.titled) {
  put("<html><head><title></title></head><body>\n");
}

bool TxtHtmlWriter::feed(const uint8_t* data, const size_t size) {
  for (size_t i = 0; i < size && !failed_; ++i) {
    utf8_.push(data[i], [this](const uint32_t cp, uint8_t) { codepoint(cp); });
  }
  return !failed_;
}

bool TxtHtmlWriter::finish() {
  utf8_.finish([this](const uint32_t cp, uint8_t) { codepoint(cp); });
  endLine();
  closeBlock();
  put(kTxtHtmlEnd);
  flush();
  return !failed_;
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
  // Of the space before it only the ASCII one is not counted: U+3000 is three bytes of text (VisibleText.h).
  visible_ += static_cast<uint32_t>(length) +
              static_cast<uint32_t>(std::count_if(space_.begin(), space_.begin() + spaceLength_,
                                                  [](const char c) { return c != ' ' && c != '\t'; }));
  add(std::string_view(space_.data(), spaceLength_));
  spaceLength_ = 0;
  add(std::string_view(encoded, length));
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
  escape(bytes);
}

void TxtHtmlWriter::openLine(const bool whole) {
  const std::string_view start(line_.data(), lineLength_);
  // The scan and this read a heading by the same rule, so a contents list keeps its lines.
  const bool heading =
      titlePending_ || (options_.shape == TxtShape::Wrapped && whole && txtHeading(start).level != TxtLevel::None);
  if (options_.shape == TxtShape::Lines || lineIndented_ || heading || headingOpen_) closeBlock();
  if (blockOpen_) {
    put("\n");
  } else {
    headingOpen_ = heading;
    asTitle_ = titlePending_;
    put(asTitle_ ? "<h2>" : "<p>");
    blockOpen_ = true;
  }
  titlePending_ = false;
  lineOpen_ = true;
  escape(start);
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
  if (blockOpen_) put(asTitle_ ? "</h2>\n" : "</p>\n");
  blockOpen_ = false;
  headingOpen_ = false;
  asTitle_ = false;
}

void TxtHtmlWriter::escape(const std::string_view text) {
  for (const char c : text) {
    switch (c) {
      case '&':
        put("&amp;");
        break;
      case '<':
        put("&lt;");
        break;
      case '>':
        put("&gt;");
        break;
      default:
        put(std::string_view(&c, 1));
    }
  }
}

void TxtHtmlWriter::put(const std::string_view bytes) {
  for (const char c : bytes) {
    if (used_ == kBufferBytes) flush();
    buffer_[used_++] = static_cast<uint8_t>(c);
  }
}

void TxtHtmlWriter::flush() {
  if (used_ != 0 && !failed_ && out_.write(buffer_.data(), used_) != used_) {
    LOG_ERR("TXT", "Writing the HTML failed");
    failed_ = true;
  }
  used_ = 0;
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
