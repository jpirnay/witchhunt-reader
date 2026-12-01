#pragma once

#include <atomic>

#include "activities/RenderLock.h"

// A progress.bin write the render task owes for the page it has just shown, made by the loop task instead.
//
// The TXT, Markdown and XTC readers used to write it at the end of render(): an SD open, write and close after the
// refresh, with the render lock still held, so a page turn pressed meanwhile waited for the card. The EPUB reader posts
// its save the same way (EpubReaderActivity's pendingProgressSave); this is that post for the readers whose record is
// a page number.
template <typename Page>
class DeferredProgressSave {
 public:
  // Render task, under the render lock: the page now on the panel.
  void post(const Page page) {
    page_ = page;
    pending_.store(true, std::memory_order_release);
  }

  // Loop task. Never waits for the lock: a busy render pass leaves the post for the next loop() or for flush(). Under
  // the lock the render task is not drawing, so `save` reads a settled document.
  template <typename Save>
  void service(Save&& save) {
    if (!pending_.load(std::memory_order_acquire)) return;
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock() && pending_.exchange(false, std::memory_order_acquire)) save(page_);
  }

  // onExit(), which ActivityManager runs under the exclusive render lock: the post still owed, written now.
  template <typename Save>
  void flush(Save&& save) {
    if (pending_.exchange(false, std::memory_order_acquire)) save(page_);
  }

  // A caller that writes a newer record itself (the finished-book flow) drops the post, which flush() would otherwise
  // write over it at exit.
  void discard() { pending_.store(false, std::memory_order_relaxed); }

 private:
  std::atomic<bool> pending_{false};
  Page page_{};
};
