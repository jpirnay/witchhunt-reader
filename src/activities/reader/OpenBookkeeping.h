#pragma once

#include <atomic>
#include <string>

// The two writes a reader's open makes for the rest of the firmware: state.json's last book (the book a wake goes back
// into, and what a heap-recovery restart reopens) and the book's place at the head of the recent books. Nothing reads
// either before the reader's first page, and made in onEnter() they held that page back (on the X3 the state write and
// the recents update took about 170 ms of a warm open), so onEnter() owes them and loop() makes them once a page is on
// the panel. Whatever ends the reader before that (its exit, which a sleep runs too, or a restart) makes them first.
//
// The path goes into APP_STATE at once, unsaved, so any other save of the state in between records this book.
class OpenBookkeeping {
 public:
  // Loop task, in onEnter().
  void owe(const std::string& path, std::string title, std::string author, std::string series);
  // Render task: a page of this book is on the panel.
  void notePageShown() { pageShown_.store(true, std::memory_order_release); }
  bool pageShown() const { return pageShown_.load(std::memory_order_acquire); }
  // Loop task: the writes, once a page has been shown.
  void writeOnceShown() {
    if (owed_ && pageShown()) write();
  }
  // Loop task, before the reader goes: the writes still owed.
  void writeIfOwed() {
    if (owed_) write();
  }

 private:
  void write();

  std::string path_;
  std::string title_;
  std::string author_;
  std::string series_;
  std::atomic<bool> pageShown_{false};
  bool owed_ = false;
};
