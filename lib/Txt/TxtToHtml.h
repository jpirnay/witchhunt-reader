#pragma once

#include <Print.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "TxtScan.h"
#include "TxtUtf8.h"

// Fills `buffer` with up to `size` bytes of the text. 0 at its end, negative on an error.
using TxtRead = int (*)(void* ctx, uint8_t* buffer, size_t size);

struct TxtHtmlOptions {
  TxtShape shape = TxtShape::Lines;
  bool titled = false;  // the first line with text is a heading (TxtSpine::title is not empty)
};

// How every document ends. A file that does not was cut short.
inline constexpr std::string_view kTxtHtmlEnd = "</body></html>\n";

// Writes a range of a plain text file (a TxtSpine) as one HTML document: a <p> for each paragraph, an <h2> for the
// heading, which reads as TxtSpine::title does. What comes out is valid UTF-8 whatever goes in (txtShown); a NUL is
// dropped, as the section build stops at one. The space at the ends of a line goes, as the indent is the profile's
// (TypographyProfile), but for the U+3000 typed before a paragraph that is one line: without it a Chinese book has no
// indent while Extra Paragraph Spacing is on, and with it the profile adds none (docs/future_work/txt-pipeline.md).
//
// In a wrapped file the lines of a paragraph stay lines, and the segment-break rule (#497) makes each break a space or
// nothing. A paragraph begins after a blank line, at a line that starts with space, and at a heading.
//
// The bytes go in as they are read, in chunks of any size, so a caller can stop between them. About 4.5 KB: allocate
// it, do not put it on a stack.
//
// The idea, TXT as HTML for the EPUB parser, is crosspoint-reader's PR #3704 (Phạm Bình An, Uri Tauber).
class TxtHtmlWriter {
 public:
  TxtHtmlWriter(const TxtHtmlOptions& options, Print& out);

  // False once writing has failed.
  bool feed(const uint8_t* data, size_t size);
  // The range ends here. False when writing failed: the document is then cut short.
  bool finish();

  // Where the text after the bytes fed so far starts in the document, counted as VisibleText.h counts: feed the range
  // up to an offset in the file to learn the offset in the chapter's text. Space is counted once text follows it in
  // its line, so this never goes back.
  [[nodiscard]] uint32_t visibleBytes() const { return visible_; }

 private:
  static constexpr size_t kBufferBytes = 4096;

  void codepoint(uint32_t cp);
  void text(uint32_t cp);
  void add(std::string_view bytes);
  void openLine(bool whole);
  void endLine();
  void closeBlock();
  void escape(std::string_view text);
  void put(std::string_view bytes);
  void flush();

  const TxtHtmlOptions options_;
  Print& out_;
  TxtUtf8 utf8_;
  std::array<uint8_t, kBufferBytes> buffer_{};
  size_t used_ = 0;
  uint32_t visible_ = 0;
  bool failed_ = false;

  bool titlePending_;
  bool blockOpen_ = false;
  bool headingOpen_ = false;  // the open block is one line, a heading
  bool asTitle_ = false;      // and an <h2>
  bool afterCr_ = false;

  std::array<char, 256> line_{};
  size_t lineLength_ = 0;
  std::array<char, 32> space_{};
  size_t spaceLength_ = 0;
  bool lineOpen_ = false;  // line_ is written, the rest of the line goes straight out
  bool lineHasText_ = false;
  bool lineIndented_ = false;
};

// The whole range in one call. False when memory, reading or writing failed: what was written is then cut short.
bool writeTxtHtml(TxtRead read, void* ctx, const TxtHtmlOptions& options, Print& out);
