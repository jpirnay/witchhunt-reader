#include "DescriptionText.h"

#include <HeapFit.h>
#include <SaxParser/HtmlEntities.h>
#include <Utf8.h>

#include <cctype>
#include <string_view>
#include <utility>

namespace {
constexpr char kEllipsis[] = "\xE2\x80\xA6";
constexpr size_t kEllipsisBytes = sizeof(kEllipsis) - 1;
// Further back than this there is no space because the script writes none.
constexpr size_t kLongestWordBytes = 80;

bool isSpace(const uint32_t codepoint) {
  return codepoint == ' ' || codepoint == '\n' || codepoint == '\r' || codepoint == '\t';
}

// The UTF-8 bytes of `codepoint` in `out`; how many.
size_t encodeUtf8(const uint32_t codepoint, char (&out)[4]) {
  if (codepoint < 0x80) {
    out[0] = static_cast<char>(codepoint);
    return 1;
  }
  const size_t bytes = codepoint < 0x800 ? 2 : codepoint < 0x10000 ? 3 : 4;
  uint32_t rest = codepoint;
  for (size_t i = bytes - 1; i > 0; --i, rest >>= 6) out[i] = static_cast<char>(0x80 | (rest & 0x3F));
  out[0] = static_cast<char>((bytes == 2 ? 0xC0 : bytes == 3 ? 0xE0 : 0xF0) | rest);
  return bytes;
}

uint32_t decodeUtf8(const char* s, const size_t bytes) {
  const auto byteAt = [s](const size_t i) { return static_cast<uint8_t>(s[i]); };
  if (bytes == 1) return byteAt(0);
  uint32_t codepoint = byteAt(0) & (0xFF >> (bytes + 1));
  for (size_t i = 1; i < bytes; ++i) codepoint = codepoint << 6 | (byteAt(i) & 0x3F);
  return codepoint;
}

// The character of a reference "&#N;" or "&#xN;"; 0 for one that names none. Mostly decoded by the XML parser already,
// but Calibre writes them escaped twice (&amp;#8212;).
uint32_t numericReference(const char* s, const size_t len) {
  size_t at = 2;
  const bool hex = len > at && (s[at] == 'x' || s[at] == 'X');
  if (hex) ++at;
  uint32_t codepoint = 0;
  for (; at + 1 < len; ++at) {
    const auto c = static_cast<unsigned char>(s[at]);
    if (hex ? !isxdigit(c) : !isdigit(c)) return 0;
    codepoint = codepoint * (hex ? 16 : 10) + (isdigit(c) ? c - '0' : tolower(c) - 'a' + 10);
    if (codepoint > 0x10FFFF) return 0;
  }
  return codepoint >= 0xD800 && codepoint < 0xE000 ? 0 : characterOfNumber(codepoint);
}

// Marks set over or under the letter before them: no letter of their own, and never the first after a cut. The scripts
// without spaces between words are what counts here, for elsewhere the cut is at a space.
bool belongsToTheLetterBefore(const uint32_t cp) {
  return utf8IsCombiningMark(cp) || utf8IsDefaultIgnorable(cp) || cp == 0x0E31 || (cp >= 0x0E33 && cp <= 0x0E3A) ||
         (cp >= 0x0E47 && cp <= 0x0E4E) || cp == 0x0EB1 || (cp >= 0x0EB3 && cp <= 0x0EBC) ||
         (cp >= 0x0EC8 && cp <= 0x0ECE) || (cp >= 0x102B && cp <= 0x103E) || (cp >= 0x17B6 && cp <= 0x17D3) ||
         (cp >= 0x3099 && cp <= 0x309A);
}
}  // namespace

void DescriptionText::add(const char* s, const size_t len) {
  for (size_t i = 0; i < len && !cut_; ++i) take(s[i]);
}

void DescriptionText::take(const char c) {
  if (inTag_) {
    if (c == '>') inTag_ = false;
    return;
  }
  const auto u = static_cast<unsigned char>(c);
  if (heldBytes_ > 0 && held_[0] == '<') {
    if (isalpha(u) || c == '/' || c == '!' || c == '?') {
      heldBytes_ = 0;
      inTag_ = true;
      spaceDue_ = true;  // or the words on both sides of a tag would be one
      return;
    }
    giveBackHeld();
  } else if (heldBytes_ > 0) {
    const bool more = isalnum(u) || c == '#';
    if ((more || c == ';') && heldBytes_ < sizeof(held_)) {
      held_[heldBytes_++] = c;
      if (c == ';') takeReference();
      return;
    }
    giveBackHeld();
  }
  if (c == '<' || c == '&') {
    held_[0] = c;
    heldBytes_ = 1;
    return;
  }
  takeByte(c);
}

void DescriptionText::takeByte(const char c) {
  const auto u = static_cast<unsigned char>(c);
  if (u < 0x80) {
    letterLength_ = 0;
    takeLetter(&c, 1, u);
    return;
  }
  if ((u & 0xC0) != 0x80) {
    letterBytes_ = 0;
    letterLength_ = u >= 0xF0 ? 4 : u >= 0xE0 ? 3 : 2;
  }
  if (letterLength_ == 0) return;  // the rest of a letter that never began
  letter_[letterBytes_++] = c;
  if (letterBytes_ < letterLength_) return;
  letterLength_ = 0;
  takeLetter(letter_, letterBytes_, decodeUtf8(letter_, letterBytes_));
}

void DescriptionText::takeLetter(const char* s, const size_t bytes, const uint32_t codepoint) {
  if (cut_) return;
  if (isSpace(codepoint)) {
    spaceDue_ = true;
    return;
  }
  const bool space = spaceDue_ && !text_.empty();
  const bool counts = space || !belongsToTheLetterBefore(codepoint);
  // Without a block for more, what there is stands, and says that it is not all.
  if ((counts && letters_ + space >= kMaxLetters) || text_.size() + space + bytes > kMaxBytes ||
      !heapReserveFor(text_, space + bytes + kEllipsisBytes)) {
    cut();
    return;
  }
  if (space) text_ += ' ';
  text_.append(s, bytes);
  letters_ += space + (counts ? 1 : 0);
  spaceDue_ = false;
}

void DescriptionText::takeReference() {
  if (held_[1] == '#') {
    if (const uint32_t codepoint = numericReference(held_, heldBytes_)) {
      heldBytes_ = 0;
      char s[4];
      const size_t bytes = encodeUtf8(codepoint, s);
      takeLetter(s, bytes, codepoint);
      return;
    }
  } else {
    // The spaces of other widths are one like any other here; a chapter keeps them.
    const std::string_view name(held_, heldBytes_);
    if (name == "&nbsp;" || name == "&ensp;" || name == "&emsp;" || name == "&thinsp;") {
      heldBytes_ = 0;
      spaceDue_ = true;
      return;
    }
    if (const char* value = lookupHtmlEntity(held_, heldBytes_)) {
      heldBytes_ = 0;
      for (; *value != '\0'; ++value) takeByte(*value);
      return;
    }
  }
  giveBackHeld();
}

void DescriptionText::giveBackHeld() {
  const uint8_t bytes = heldBytes_;
  heldBytes_ = 0;
  for (uint8_t i = 0; i < bytes; ++i) takeByte(held_[i]);
}

void DescriptionText::cut() {
  cut_ = true;
  if (text_.empty()) return;
  if (!spaceDue_) {  // in the middle of a word
    const size_t space = text_.rfind(' ');
    if (space != std::string::npos && text_.size() - space <= kLongestWordBytes) text_.resize(space);
  }
  text_ += kEllipsis;
}

std::string DescriptionText::finish() {
  giveBackHeld();
  return std::move(text_);
}
