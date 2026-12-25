#pragma once

#include <Print.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

// How every document ends. A file that does not was cut short.
inline constexpr std::string_view kTextHtmlEnd = "</body></html>\n";

// A range of a text file on its way out as one HTML document, 4 KB at a time: what the writer of a text format puts its
// tags and its text through. Holds the buffer, so allocate what holds it, do not put it on a stack.
class HtmlOut {
 public:
  // Up to and with <body>.
  explicit HtmlOut(Print& out) : out_(out) { put("<html><head><title></title></head><body>\n"); }

  // As it is: tags, and the space between them.
  void put(std::string_view bytes);
  // As text: & < > as entities.
  void escape(std::string_view text);
  // The end of the document. False when writing failed, then or before: the document is cut short.
  bool finish();
  [[nodiscard]] bool failed() const { return failed_; }

  // Counts text as VisibleText.h does: all of its bytes but ASCII space, so U+3000 is three. The writer says when, as
  // it can hold text back that it may yet leave out.
  void countVisible(const std::string_view text) {
    for (const char c : text) visible_ += c == ' ' || (c >= '\t' && c <= '\r') ? 0 : 1;
  }
  [[nodiscard]] uint32_t visibleBytes() const { return visible_; }

 private:
  static constexpr size_t kBufferBytes = 4096;

  void flush();

  Print& out_;
  std::array<uint8_t, kBufferBytes> buffer_{};
  size_t used_ = 0;
  uint32_t visible_ = 0;
  bool failed_ = false;
};
