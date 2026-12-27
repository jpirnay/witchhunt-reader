#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// A book's description (dc:description) as plain text, made while the OPF is read: most of them hold HTML. Its tags are
// taken out, its entities resolved and its runs of spaces closed up as it comes in, so that what is counted is what the
// reader sees. A longer one ends at a whole word, and with an ellipsis.
class DescriptionText {
 public:
  // Letters and spaces, whatever bytes they take: Cyrillic has two for a letter, Chinese three.
  static constexpr size_t kMaxLetters = 1000;
  // What book.bin gives back (serialization::MAX_STRING_LENGTH), less the ellipsis.
  static constexpr size_t kMaxBytes = 4096 - 3;

  void add(const char* s, size_t len);
  // The text of all that was added. Nothing may be added after it.
  std::string finish();

 private:
  void take(char c);
  void takeByte(char c);
  void takeLetter(const char* s, size_t bytes, uint32_t codepoint);
  void takeReference();
  void giveBackHeld();
  void cut();

  std::string text_;
  size_t letters_ = 0;
  bool cut_ = false;
  bool inTag_ = false;
  bool spaceDue_ = false;  // written with the next letter: none at the start and the end, and one for several
  // A '<' or '&', and what follows it, until it is known whether it begins a tag or an entity.
  uint8_t heldBytes_ = 0;
  char held_[24] = {};
  // A letter whose bytes have not all come.
  uint8_t letterBytes_ = 0;
  uint8_t letterLength_ = 0;
  char letter_[4] = {};
};
