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
    state_ = State::Waiting;
    putOff_ = 0;
  }
  // After Save::GoBack: the record could be read, and led to no place. The next save asks again, and this one counts
  // as put off.
  void again() {
    state_ = State::Waiting;
    ++putOff_;
  }
  // The reader goes to a place it was asked for, a bookmark, a chapter or a synced position, and saves that one: moved
  // from there to the old one, whoever asked would not know why. A link followed in the text is no such place: it is
  // part of reading on.
  void settle() {
    if (state_ == State::Waiting) state_ = State::Settled;
  }
  [[nodiscard]] bool waiting() const { return state_ == State::Waiting; }

  enum class Save : uint8_t {
    Write,   // nothing to wait for, or the place shown was asked for (settle()): it is the reader's, as any other
    Lost,    // no more: there is no record after all, or it is given up. The place shown is saved as in a new book
    PutOff,  // the record still cannot be read, or not be moved out of the way
    GoBack,  // `record` holds it now
  };
  // Before the place shown is saved in `path`.
  Save beforeSave(const char* moduleName, const std::string& path, uint8_t* record, size_t capacity, size_t& size);

 private:
  enum class State : uint8_t {
    Known,    // the record was read, or there was none, or it has been given up
    Waiting,  // it could not be read
    Settled,  // the same, and another place is to be saved
  };
  State state_ = State::Known;
  int putOff_ = 0;
};
