#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// A book's saved place (its progress.bin) that is on the card and could not be read as the book was opened.
//
// The book then opens at its start, as one never opened does, and the save that follows the first page shown put page 1
// over the place: one card error, and it was gone. So no place is saved, nor sent to a sync server, while this waits.
// Each save asks for the old one again instead; a card that failed for a moment gives it a second later, and the reader
// goes there.
class UnreadPlace {
 public:
  // The saves put off before the record is given up. A place that can never be read again must not keep the book from
  // being read on: ten pages from its start are few to have read without looking for the place by hand.
  static constexpr int kPatience = 10;

  void begin() {
    waiting_ = true;
    putOff_ = 0;
  }
  // The reader goes to a place it was asked for, a bookmark or a synced position, and saves that one.
  void settle() { waiting_ = false; }
  [[nodiscard]] bool waiting() const { return waiting_; }

  enum class Save : uint8_t {
    Write,   // nothing to wait for (any more)
    PutOff,  // the record still cannot be read
    GoBack,  // `record` holds it now
  };
  // Before the place shown is saved in `path`.
  Save beforeSave(const char* moduleName, const std::string& path, uint8_t* record, size_t capacity, size_t& size);

 private:
  bool waiting_ = false;
  int putOff_ = 0;
};
