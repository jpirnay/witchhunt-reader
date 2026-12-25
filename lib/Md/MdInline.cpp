#include "MdInline.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>

namespace {

using MdInline::kBreak;
using MdInline::Out;

constexpr size_t kNone = std::string_view::npos;

constexpr bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == kBreak; }
bool isWord(const char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool isPunctuation(const char c) { return std::ispunct(static_cast<unsigned char>(c)) != 0; }

class Inline {
 public:
  Inline(const std::string_view text, Out& out) : text_(text), out_(out), lastLink_(text.rfind("](")) {}

  void write() {
    while (at_ < text_.size()) {
      if (at_ == linkEnd_) {  // "](address)"
        drop(linkNext_ - at_);
        linkEnd_ = kNone;
        continue;
      }
      switch (text_[at_]) {
        case '\\':
          escape();
          break;
        case '`':
          code();
          break;
        case '*':
        case '_':
          emphasis();
          break;
        case '~':
          strike();
          break;
        case '!':
          picture();
          break;
        case '[':
          link();
          break;
        case '<':
          address();
          break;
        case kBreak:
          lineBreak(1);
          break;
        default:
          at_++;
      }
    }
    flush();
    bold_ = italic_ = 0;
    strike_ = false;
    syncTags();
  }

 private:
  enum class Tag : uint8_t { Bold, Italic, Strike };

  // --- the text goes out in runs: what lies between start_ and at_ is as it is

  void flush() {
    emit(text_.substr(start_, at_ - start_));
    start_ = at_;
  }
  void drop(const size_t bytes) {
    flush();
    at_ += bytes;
    start_ = at_;
  }
  void emit(const std::string_view text) {
    if (text.empty()) return;
    syncTags();
    out_.text(text);
  }

  [[nodiscard]] bool wants(const Tag tag) const {
    switch (tag) {
      case Tag::Bold:
        return bold_ != 0;
      case Tag::Italic:
        return italic_ != 0;
      case Tag::Strike:
        return strike_;
    }
    return false;
  }

  // Before text goes out, so that marks around nothing leave no tags. One that ends under others takes them with it,
  // and they are opened again.
  void syncTags() {
    static constexpr std::array<const char*, 3> kOpen{"<b>", "<i>", "<del>"};
    static constexpr std::array<const char*, 3> kClose{"</b>", "</i>", "</del>"};
    const auto end = open_.begin() + openCount_;
    const auto keep = std::find_if(open_.begin(), end, [this](const Tag tag) { return !wants(tag); });
    while (openCount_ > static_cast<size_t>(keep - open_.begin())) {
      out_.tag(kClose[static_cast<size_t>(open_[--openCount_])]);
    }
    for (const Tag tag : {Tag::Bold, Tag::Italic, Tag::Strike}) {
      if (!wants(tag) || std::find(open_.begin(), open_.begin() + openCount_, tag) != open_.begin() + openCount_) {
        continue;
      }
      out_.tag(kOpen[static_cast<size_t>(tag)]);
      open_[openCount_++] = tag;
    }
  }

  // --- marks, each at at_

  void escape() {
    const char next = at_ + 1 < text_.size() ? text_[at_ + 1] : ' ';
    if (next == '\n') {
      lineBreak(2);
    } else if (isPunctuation(next)) {
      drop(1);
      at_++;
    } else {
      at_++;
    }
  }

  void lineBreak(const size_t bytes) {
    drop(bytes);
    syncTags();
    out_.tag("<br/>\n");
  }

  [[nodiscard]] size_t runAt(const size_t at) const {
    return std::min(text_.find_first_not_of(text_[at], at), text_.size()) - at;
  }

  // Where the code span that starts at `at` ends: at a run of as many backticks. kNone where there is none.
  [[nodiscard]] size_t codeEnd(const size_t at) const {
    const size_t length = runAt(at);
    for (size_t end = at + length; (end = text_.find('`', end)) != kNone;) {
      const size_t run = runAt(end);
      if (run == length) return end;
      end += run;
    }
    return kNone;
  }

  void code() {
    const size_t length = runAt(at_);
    const size_t end = codeEnd(at_);
    if (end == kNone) {
      at_ += length;
      return;
    }
    drop(length);
    std::string_view inside = text_.substr(at_, end - at_);
    // One space at each end only sets it off from a backtick.
    if (inside.size() > 2 && isSpace(inside.front()) && isSpace(inside.back()) &&
        inside.find_first_not_of(' ') != kNone) {
      inside = inside.substr(1, inside.size() - 2);
    }
    syncTags();
    out_.tag("<code>");
    for (size_t at; (at = inside.find(kBreak)) != kNone; inside.remove_prefix(at + 1)) {
      if (at != 0) out_.text(inside.substr(0, at));
      out_.text("\n");
    }
    if (!inside.empty()) out_.text(inside);
    out_.tag("</code>");
    at_ = start_ = end + length;
  }

  struct Sides {
    bool opens, closes;
  };
  // A mark opens with text after it and closes with text before it. Between a word and punctuation it can only be the
  // word's. An underscore between letters is one of a name.
  [[nodiscard]] Sides sidesOf(const size_t at, const size_t length) const {
    const char before = at == 0 ? ' ' : text_[at - 1];
    const char next = at + length == text_.size() ? ' ' : text_[at + length];
    if (text_[at] == '_' && isWord(before) && isWord(next)) return {false, false};
    return {!isSpace(next) && !(isPunctuation(next) && isWord(before)),
            !isSpace(before) && !(isPunctuation(before) && isWord(next))};
  }

  // Whether what a mark of `length` at `from` would open is closed further on.
  bool isClosedLater(const char mark, const size_t length, size_t from) {
    bool& never = neverClosed_[mark == '_' ? 1 : 0][length - 1];
    if (never) return false;
    while (from < text_.size()) {
      if (text_[from] == '\\') {
        from += 2;
      } else if (text_[from] == '`') {
        const size_t end = codeEnd(from);
        from = (end == kNone ? from : end) + runAt(from);
      } else if (text_[from] == mark) {
        const size_t run = runAt(from);
        // One of two is a pair's, not the end of a single one.
        if ((length == 2 ? run >= 2 : run != 2) && sidesOf(from, run).closes) return true;
        from += run;
      } else {
        from++;
      }
    }
    never = true;
    return false;
  }

  void emphasis() {
    const char mark = text_[at_];
    const size_t length = runAt(at_);
    const Sides sides = sidesOf(at_, length);
    size_t left = length;
    char bold = bold_;
    char italic = italic_;
    if (sides.closes) {
      if (left >= 2 && bold == mark) {
        bold = 0;
        left -= 2;
      }
      if (left % 2 == 1 && italic == mark) {
        italic = 0;
        left--;
      }
    }
    const char boldAfterText = bold;
    const char italicAfterText = italic;
    if (sides.opens) {
      if (left >= 2 && bold == 0 && isClosedLater(mark, 2, at_ + length)) {
        bold = mark;
        left -= 2;
      }
      if (left >= 1 && italic == 0 && isClosedLater(mark, 1, at_ + length)) {
        italic = mark;
        left--;
      }
    }
    if (left == length) {
      at_ += length;
      return;
    }
    drop(length);
    bold_ = boldAfterText;
    italic_ = italicAfterText;
    emit(text_.substr(at_ - left, left));  // those that mark nothing
    bold_ = bold;
    italic_ = italic;
  }

  void strike() {
    const size_t length = runAt(at_);
    const Sides sides = sidesOf(at_, length);
    if (length == 2 && strike_ && sides.closes) {
      drop(length);
      strike_ = false;
    } else if (length == 2 && !strike_ && sides.opens && text_.find("~~", at_ + length) != kNone) {
      drop(length);
      strike_ = true;
    } else {
      at_ += length;
    }
  }

  // The end of what opens at `at`, others of its kind inside it counted and code passed over; kNone for none.
  [[nodiscard]] size_t closing(const size_t at, const char close) const {
    const char open = text_[at];
    int depth = 0;
    for (size_t i = at; i < text_.size(); ++i) {
      if (text_[i] == '\\') {
        i++;
      } else if (text_[i] == '`') {
        const size_t end = codeEnd(i);
        i = (end == kNone ? i : end) + runAt(i) - 1;
      } else if (text_[i] == open) {
        depth++;
      } else if (text_[i] == close && --depth == 0) {
        return i;
      }
    }
    return kNone;
  }

  // "[text](address)" at `at`: where the text ends, and what follows the address.
  bool linkAt(const size_t at, size_t* textEnd, size_t* next) const {
    if (lastLink_ == kNone || at > lastLink_) return false;
    const size_t end = closing(at, ']');
    if (end == kNone || end + 1 >= text_.size() || text_[end + 1] != '(') return false;
    const size_t address = closing(end + 1, ')');
    if (address == kNone) return false;
    *textEnd = end;
    *next = address + 1;
    return true;
  }

  // Its text is read on as any other; write() leaves out the address when it gets there.
  void link() {
    if (linkEnd_ != kNone && linkEnd_ < at_) linkEnd_ = kNone;  // an address took in its end
    if (linkEnd_ != kNone || !linkAt(at_, &linkEnd_, &linkNext_)) {
      at_++;
      return;
    }
    drop(1);
  }

  void picture() {
    size_t end = 0;
    size_t next = 0;
    if (at_ + 1 >= text_.size() || text_[at_ + 1] != '[' || !linkAt(at_ + 1, &end, &next)) {
      at_++;
      return;
    }
    drop(1);
    at_ = end + 1;  // "[name]"
    flush();
    at_ = start_ = next;
  }

  // <https://...> and <name@host>. Any other tag stays as it is.
  void address() {
    const size_t end = text_.find_first_of("> \t\n\v<", at_ + 1);
    const std::string_view inside = end == kNone ? std::string_view() : text_.substr(at_ + 1, end - at_ - 1);
    if (end == kNone || text_[end] != '>' ||
        (inside.find("://") == kNone && inside.find('@') == kNone && !inside.starts_with("mailto:"))) {
      at_++;
      return;
    }
    drop(1);
    at_ = end;
    flush();
    at_ = start_ = end + 1;
  }

  const std::string_view text_;
  Out& out_;
  size_t at_ = 0;
  size_t start_ = 0;
  const size_t lastLink_;   // the last "](", kNone for none: brackets after it need no look at the rest of the text
  size_t linkEnd_ = kNone;  // the "]" of the link being read
  size_t linkNext_ = 0;
  char bold_ = 0;  // the mark that opened it, 0 when it is not open
  char italic_ = 0;
  bool strike_ = false;
  std::array<Tag, 3> open_{};
  size_t openCount_ = 0;
  // Of * and _, one and two of them: none that closes is left. Without it a text of nothing but marks that open would
  // be read to its end for each.
  bool neverClosed_[2][2] = {};
};

}  // namespace

void MdInline::write(const std::string_view text, Out& out) { Inline(text, out).write(); }

size_t MdInline::plain(const std::string_view text, char* out, const size_t size) {
  class Buffer final : public Out {
   public:
    Buffer(char* out, const size_t size) : out_(out), size_(size) {}
    void text(const std::string_view bytes) override {
      size_t taken = std::min(bytes.size(), full_ ? 0 : size_ - used_);
      if (taken < bytes.size()) {
        full_ = true;
        while (taken > 0 && (static_cast<uint8_t>(bytes[taken]) & 0xC0) == 0x80) taken--;
      }
      memcpy(out_ + used_, bytes.data(), taken);
      used_ += taken;
    }
    void tag(const std::string_view tag) override {
      if (tag.starts_with("<br")) text(" ");
    }
    [[nodiscard]] size_t used() const { return used_; }

   private:
    char* const out_;
    const size_t size_;
    size_t used_ = 0;
    bool full_ = false;
  } buffer(out, size);
  write(text, buffer);
  return buffer.used();
}
