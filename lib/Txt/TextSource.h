#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// What a text format makes of a file, for the book class that reads it (TextBook). A format has a scan, one pass that
// says where the book's spines begin, what its headings are and what language it is in, and a writer, which makes HTML
// of a range of the file.

// The bytes [begin, end) of the file. Each spine begins where the one before ends; the last ends with the text.
struct TextSpine {
  uint32_t begin = 0;
  uint32_t end = 0;
  uint16_t state = 0;  // what the writer has to know of the range's start, in the format's own terms
};

struct TextHeading {
  uint32_t offset = 0;     // in the file
  uint8_t rank = 0;        // 0 is the widest a format has
  std::string_view title;  // good for the call only
};

// How many ranks a format may have.
inline constexpr uint8_t kTextRanks = 6;

// Whether a file starts as UTF-16 does.
class Utf16Bom {
 public:
  void push(const uint8_t byte) {
    if (count_ < 2) first_[count_++] = byte;
  }
  [[nodiscard]] bool isFound() const {
    return (first_[0] == 0xFF && first_[1] == 0xFE) || (first_[0] == 0xFE && first_[1] == 0xFF);
  }

 private:
  uint8_t first_[2] = {};
  uint8_t count_ = 0;
};

// Takes both in the order of the text, a heading before the spine it is in. False stops the scan.
class TextScanSink {
 public:
  virtual ~TextScanSink() = default;
  virtual bool onHeading(const TextHeading& heading) = 0;
  virtual bool onSpine(const TextSpine& spine) = 0;
};

struct TextScanResult {
  const char* language = "";  // ScriptCount::language()
  uint32_t spines = 0;
  uint32_t badSequences = 0;  // what was not UTF-8: many in a file of another encoding
  uint32_t textBytes = 0;     // up to the end of the last text, or of the last NUL where there is no text
  uint32_t nulBytes = 0;      // in those
  bool utf16Bom = false;
  uint8_t formatByte = 0;  // what the writer has to know of the whole file, in the format's own terms; kept on the card
};

// Keeps textBytes and nulBytes, good at any time. What follows the last text is held back: a download that broke off
// can be padded with megabytes of NUL, which say nothing of the text before them.
class TextExtent {
 public:
  // `end`: the offset after the character.
  void onNul(TextScanResult& result, const uint32_t end) {
    if (hasText_) {
      held_++;
      return;
    }
    result.nulBytes++;
    result.textBytes = end;
  }
  void onText(TextScanResult& result, const uint32_t end) {
    hasText_ = true;
    result.nulBytes += held_;
    result.textBytes = end;
    held_ = 0;
  }

 private:
  uint32_t held_ = 0;
  bool hasText_ = false;
};

// The bytes go in as they are read, in chunks of any size; what is found goes to the format's TextScanSink.
class TextScan {
 public:
  virtual ~TextScan() = default;
  // False once the sink has stopped the scan.
  virtual bool feed(const uint8_t* data, size_t size) = 0;
  // The file ends here. False when the sink stopped the scan.
  virtual bool finish() = 0;
  // After finish() returned true. What it counts of bad bytes is good at any time.
  [[nodiscard]] virtual const TextScanResult& result() const = 0;
};

// Writes one range of the file as an HTML document that ends as HtmlOut ends it. The bytes go in as they are read, in
// chunks of any size, so a caller can stop between them.
class TextHtmlWriter {
 public:
  virtual ~TextHtmlWriter() = default;
  // False once writing has failed.
  virtual bool feed(const uint8_t* data, size_t size) = 0;
  // The range ends here. False when writing failed: the document is then cut short.
  virtual bool finish() = 0;
  // Where the text after the bytes fed so far starts in the document, counted as VisibleText.h counts: feed the range
  // up to an offset in the file and finish() to learn the offset in the chapter's text. Before finish(), what a format
  // still holds back is not in it. Never goes back.
  [[nodiscard]] virtual uint32_t visibleBytes() const = 0;
};
