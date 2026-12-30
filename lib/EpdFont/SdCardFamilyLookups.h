#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

#include "SdCardFontRegistry.h"

// The families asked for by name, read from the card (SdCardFontRegistry::findOnCard): a book's font, the TXT font, a
// regional sibling, the Noto family of a script, and the names not found there (no files). Kept across books, so a
// folder is read once and not at every open. Never moved, so what find() returned stays valid until release() drops
// them.
class SdCardFamilyLookups {
 public:
  // Up to this many outlast an activity change: a book asks for no more names. ~0.5 KB each, with four files.
  static constexpr uint8_t kKept = 8;

  explicit SdCardFamilyLookups(const SdCardFontRegistry& registry) : registry_(registry) {}
  ~SdCardFamilyLookups() { drop(); }
  SdCardFamilyLookups(const SdCardFamilyLookups&) = delete;
  SdCardFamilyLookups& operator=(const SdCardFamilyLookups&) = delete;

  // The family `name`, read from the card the first time it is asked for, and again after an install (the registry's
  // generation()).
  const SdCardFontFamilyInfo* find(const char* name) const;
  // A family asked for could not be read, so that find() has none of that name says nothing of the card. The answer
  // stands until release(): a page laid out on a failing card would otherwise wait for it at every word.
  bool unread() const { return unread_.load(std::memory_order_acquire); }
  // How many names are held.
  uint8_t count() const;
  // At an activity change, under its exclusive render lock: drops them when an install has changed the card since, one
  // could not be read, or there are more than a book asks for.
  void release();

 private:
  struct Node {
    SdCardFontFamilyInfo family;          // no files: none of that name is on the card
    std::atomic<uint32_t> generation{0};  // the registry's, as it was read
    Node* next = nullptr;
  };
  // The node of `name` that holds for `generation`, or, with `any`, for an earlier one.
  Node* nodeOf(const char* name, uint32_t generation, bool any = false) const;
  void drop();

  const SdCardFontRegistry& registry_;
  mutable std::atomic<Node*> first_{nullptr};
  mutable std::atomic<bool> unread_{false};
  mutable std::mutex mutex_;  // a read from the loop or the render task
};
