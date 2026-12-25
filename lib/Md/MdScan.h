#pragma once

#include <ScriptCount.h>
#include <TextSource.h>
#include <TxtUtf8.h>

#include <cstddef>
#include <cstdint>

#include "MdLine.h"
#include "MdLines.h"

// The one pass over a Markdown file that makes a book of it (docs/future_work/md-pipeline.md): its headings, where its
// spines begin, and its language. Bytes go in as they are read, in chunks of any size. It knows no file and no cache,
// and allocates nothing.
//
// Every heading of a line of its own goes to the sink, whether or not a spine starts with it. The writer names each
// after its offset: <h2 id="h1234">.
//
// About 2.4 KB: allocate it, do not put it on a stack.
class MdScan final : public TextScan {
 public:
  // A spine this long ends at the next blank line that nothing goes on after. A section is built whole, so this bounds
  // how long a reader waits for one. To be tuned on a device.
  static constexpr uint32_t kSpineBytes = 64 * 1024;
  // Without one in all this it ends at a line's end, and without that inside the line.
  static constexpr uint32_t kSpineHardBytes = 2 * kSpineBytes;
  // Each has a name, and a chapter's names have a cap in the parser (MAX_ANCHORS_PER_CHAPTER).
  static constexpr uint32_t kSpineHeadings = 128;

  explicit MdScan(TextScanSink& sink) : sink_(sink) {}

  bool feed(const uint8_t* data, size_t size) override;
  bool finish() override;
  [[nodiscard]] const TextScanResult& result() const override { return result_; }

 private:
  static constexpr size_t kTitleBytes = 256;

  void onCodepoint(uint32_t cp, uint8_t bytes);
  void onPiece(const MdLines::Piece& piece);
  void startLine(const MdLines::Piece& piece);
  void onHeading(const MdLine& line, uint32_t offset);
  void cutAt(uint32_t offset);

  TextScanSink& sink_;
  TxtUtf8 utf8_;
  MdLines lines_{0};
  TextScanResult result_;
  ScriptCount scripts_;
  Utf16Bom bom_;
  bool stopped_ = false;
  uint32_t offset_ = 0;    // of the codepoint after the last one read
  uint32_t textEnd_ = 0;   // after the last one that is not blank
  uint32_t nulsHeld_ = 0;  // since then

  // Both as the writer has them when it starts at spine_.
  MdFence fence_;
  bool afterBlank_ = false;

  TextSpine spine_;
  bool spineHasText_ = false;
  uint32_t spineHeadings_ = 0;
};
