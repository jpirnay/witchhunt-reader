#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "TxtHeading.h"
#include "TxtUtf8.h"

// The one pass over a plain text file that makes a book of it (docs/future_work/txt-pipeline.md): where its spines
// begin and what they are called, how its paragraphs are written, and its language. Bytes go in as they are read, in
// chunks of any size; spines come out in order. It knows no file and no cache, and allocates nothing.

// How a file writes its paragraphs.
enum class TxtShape : uint8_t {
  Lines,    // each line is one, the usual Chinese form
  Wrapped,  // cut into lines of nearly equal width, as Project Gutenberg does
};

// The bytes [begin, end) of the file. Each spine begins where the one before ends; the last ends with the text.
struct TxtSpine {
  uint32_t begin = 0;
  uint32_t end = 0;
  std::string_view title;  // its heading, which is its first line with text; empty when it has none
  TxtLevel level = TxtLevel::None;
};

class TxtScanSink {
 public:
  virtual ~TxtScanSink() = default;
  // `spine.title` is good for the call only. False stops the scan.
  virtual bool onSpine(const TxtSpine& spine) = 0;
};

struct TxtScanResult {
  TxtShape shape = TxtShape::Lines;
  const char* language = "";  // ko, ja, zh-Hant, zh-Hans, zh, he, und-Arab, hi and the like, or none
  uint32_t spines = 0;
  uint32_t badSequences = 0;  // what was not UTF-8: many in a file of another encoding
  uint32_t nulBytes = 0;
  bool utf16Bom = false;
  uint8_t lineColumns = 0;  // what the shape was chosen by: the width nine lines in ten keep to, up to 127
};

// About 2.2 KB: allocate it, do not put it on a stack.
class TxtScan {
 public:
  // A spine this long ends with the line it is in. A section is built whole, so this bounds how long a reader waits for
  // one. To be tuned on a device.
  static constexpr uint32_t kSpineBytes = 64 * 1024;
  // Without a line end in all this, it ends inside the line.
  static constexpr uint32_t kSpineHardBytes = 2 * kSpineBytes;

  explicit TxtScan(TxtScanSink& sink) : sink_(sink) {}

  // False once the sink has stopped the scan.
  bool feed(const uint8_t* data, size_t size);
  // The file ends here. False when the sink stopped the scan.
  bool finish();
  // After finish() returned true.
  [[nodiscard]] const TxtScanResult& result() const { return result_; }

 private:
  static constexpr size_t kLineBytes = 256;   // a heading's 80 columns, in all but the rarest scripts
  static constexpr size_t kHeadingsKept = 4;  // a book or a part, a volume, a chapter and a section
  static constexpr size_t kContentsList = 3;  // this many with no text between them are one
  static constexpr uint8_t kMaxColumns = 127;

  struct Title {
    uint32_t begin = 0;
    TxtLevel level = TxtLevel::None;
    uint16_t length = 0;
    std::array<char, kLineBytes> text{};
  };

  void onCodepoint(uint32_t cp, uint8_t bytes);
  void onText(uint32_t cp, uint32_t start);
  void endLine(uint32_t next);
  void cutLongSpine(uint32_t next);
  void addHeading(const TxtHeading& heading);
  void closeHeadings();
  void emitUpTo(uint32_t end);
  void cutAt(uint32_t offset);
  void countScript(uint32_t cp);
  void settleShape();
  void settleLanguage();

  TxtScanSink& sink_;
  TxtUtf8 utf8_;
  TxtScanResult result_;
  bool stopped_ = false;
  bool afterCr_ = false;
  uint32_t offset_ = 0;   // of the codepoint after the last one read
  uint32_t textEnd_ = 0;  // after the last one that is not blank
  std::array<uint8_t, 2> firstBytes_{};
  uint8_t firstCount_ = 0;

  // The line being read, from its first character that is not blank.
  uint32_t lineBegin_ = 0;
  std::array<char, kLineBytes> line_{};
  uint16_t lineLength_ = 0;
  bool lineOverflow_ = false;
  bool lineHasText_ = false;
  uint8_t columns_ = 0;        // all of the line, its leading space too
  uint8_t columnsToText_ = 0;  // up to its last character that is not blank

  // The spine being read. It goes out when what follows it is known.
  Title spine_;
  bool spineHasText_ = false;

  // Headings with no text between them: one or two are a volume and its chapter, more a contents list.
  std::array<Title, kHeadingsKept> headings_{};  // the last of them, oldest first
  uint32_t headingCount_ = 0;

  std::array<uint32_t, kMaxColumns + 1> lineWidths_{};
  uint32_t textLines_ = 0;

  // What the first 64 KB are written in. A Chinese story of a few pages can carry a longer licence in English: a word
  // weighs as much as a character there, not each of its letters.
  uint32_t han_ = 0, kana_ = 0, hangul_ = 0, otherWords_ = 0, traditional_ = 0, simplified_ = 0;
  std::array<uint32_t, 13> scriptWords_{};  // of otherWords_, those in each script that tells a language
  bool inOtherWord_ = false;
};
