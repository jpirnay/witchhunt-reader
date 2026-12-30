#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>

#include "SdCardFontRegistry.h"

// The families read from the card by name while the registry's list is not in memory: a book's font, the TXT font, a
// regional sibling, the Noto family of a script, and the names asked for and not found there (no files). Kept across
// books, so a folder is read once and not at every open. Never moved, so what find() returned stays valid until
// release() empties them. Eight cover a book's names; with all taken, the list answers.
class SdCardFamilyLookups {
 public:
  static constexpr uint8_t kCount = 8;

  explicit SdCardFamilyLookups(const SdCardFontRegistry& registry) : registry_(registry) {}
  SdCardFamilyLookups(const SdCardFamilyLookups&) = delete;
  SdCardFamilyLookups& operator=(const SdCardFamilyLookups&) = delete;

  // The family `name`, read from the card the first time it is asked for (SdCardFontRegistry::findOnCard).
  const SdCardFontFamilyInfo* find(const char* name) const;
  // A family asked for could not be read, so that find() has none of that name says nothing of the card. The answer
  // stands until release(): a page laid out on a failing card would otherwise wait for it at every word.
  bool unread() const { return unread_.load(std::memory_order_acquire); }
  // At an activity change, under its exclusive render lock: drops them when an install has changed the card since, one
  // could not be read, or there is no room for another.
  void release();

 private:
  // The family `name` from the list, where families_ cannot take it.
  const SdCardFontFamilyInfo* fromList(const char* name) const;

  const SdCardFontRegistry& registry_;
  mutable SdCardFontFamilyInfo families_[kCount];
  mutable std::atomic<uint8_t> count_{0};
  mutable std::atomic<bool> unread_{false};
  // The registry's generation they were read at: from an install until release() the list answers for them.
  std::atomic<uint32_t> generation_{0};
  mutable std::mutex mutex_;  // a read from the loop or the render task
};
