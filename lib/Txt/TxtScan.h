#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "ScriptCount.h"
#include "TextSource.h"
#include "TxtHeading.h"
#include "TxtUtf8.h"

// The one pass over a plain text file that makes a book of it (docs/future_work/txt-pipeline.md): where its spines
// begin and what they are called, how its paragraphs are written, and its language. Bytes go in as they are read, in
// chunks of any size; spines come out in order. It knows no file and no cache, and allocates nothing.

// How a file writes its paragraphs. The values are on the card (TextScanResult::formatByte).
enum class TxtShape : uint8_t {
  Lines = 0,    // each line is one, the usual Chinese form
  Wrapped = 1,  // cut into lines of nearly equal width, as Project Gutenberg does
};

// TextSpine::state of a TXT.
inline constexpr uint16_t kTxtUntitled = 0;
inline constexpr uint16_t kTxtTitled = 1;  // the first line with text is its heading

struct TxtScanResult : TextScanResult {
  TxtShape shape = TxtShape::Lines;  // formatByte says it too
  uint8_t lineColumns = 0;           // what the shape was chosen by: the width nine lines in ten keep to, up to 127
};

// A heading starts a spine, whose begin is the heading's offset. About 2.2 KB: allocate it, do not put it on a stack.
class TxtScan final : public TextScan {
 public:
  // A spine this long ends with the line it is in. A section is built whole, so this bounds how long a reader waits for
  // one. To be tuned on a device.
  static constexpr uint32_t kSpineBytes = 64 * 1024;
  // Without a line end in all this, it ends inside the line, before the next word: in a text without spaces, or in the
  // middle of a word that goes on for so much longer, before any character.
  static constexpr uint32_t kSpineHardBytes = 2 * kSpineBytes;
  static constexpr uint32_t kWordBytes = 256;

  explicit TxtScan(TextScanSink& sink) : sink_(sink) {}

  bool feed(const uint8_t* data, size_t size) override;
  bool finish() override;
  [[nodiscard]] const TxtScanResult& result() const override { return result_; }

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
  void settleShape();

  TextScanSink& sink_;
  TxtUtf8 utf8_;
  TxtScanResult result_;
  bool stopped_ = false;
  bool afterCr_ = false;
  uint32_t offset_ = 0;   // of the codepoint after the last one read
  uint32_t textEnd_ = 0;  // after the last one that is not blank
  TextExtent extent_;
  Utf16Bom bom_;

  // The line being read, from its first character that is not blank.
  uint32_t lineBegin_ = 0;
  std::array<char, kLineBytes> line_{};
  uint16_t lineLength_ = 0;
  bool lineOverflow_ = false;
  bool lineHasText_ = false;
  bool afterBlank_ = false;    // the character before was a blank one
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

  ScriptCount scripts_;
};
