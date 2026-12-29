#include "SdCardFamilyLookups.h"

#include <Arduino.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

using Found = HalStorage::Found;

namespace {

bool sameFiles(const SdCardFontFamilyInfo& a, const SdCardFontFamilyInfo& b) {
  return std::equal(a.files.begin(), a.files.end(), b.files.begin(), b.files.end(),
                    [](const SdCardFontFileInfo& x, const SdCardFontFileInfo& y) {
                      return x.path == y.path && x.pointSize == y.pointSize && x.style == y.style &&
                             x.fileBytes == y.fileBytes;
                    });
}

}  // namespace

SdCardFamilyLookups::Node* SdCardFamilyLookups::nodeOf(const char* const name, const uint32_t generation,
                                                       const bool any) const {
  for (Node* node = first_.load(std::memory_order_acquire); node; node = node->next) {
    if ((any || node->generation.load(std::memory_order_acquire) == generation) && node->family.name == name) {
      return node;
    }
  }
  return nullptr;
}

const SdCardFontFamilyInfo* SdCardFamilyLookups::find(const char* const name) const {
  const auto familyOf = [](const Node& node) { return node.family.files.empty() ? nullptr : &node.family; };
  // Asked before the read: an install during it makes the answer out of date.
  const uint32_t generation = registry_.generation();
  if (const Node* const node = nodeOf(name, generation)) return familyOf(*node);
  const std::lock_guard<std::mutex> guard(mutex_);
  if (const Node* const node = nodeOf(name, generation)) return familyOf(*node);  // read meanwhile by the other task

  const unsigned long startMs = millis();
  SdCardFontFamilyInfo family;
  const Found found = registry_.findOnCard(name, family);
  if (found == Found::Unknown) {
    LOG_ERR("SDFS", "Family %s could not be read; asked for again at the next screen", name);
    unread_.store(true, std::memory_order_release);
  }
  LOG_DBG("SDFS", "Family %s read from the card: %u files, %lu ms", name, static_cast<unsigned>(family.files.size()),
          millis() - startMs);
  // An install of another family left this one as it was. Without this, each install in one File Transfer session,
  // where no activity changes, left a record more of the reader's font.
  if (Node* const before = nodeOf(name, generation, /*any=*/true); before && sameFiles(before->family, family)) {
    before->generation.store(generation, std::memory_order_release);
    return familyOf(*before);
  }
  auto node = makeUniqueNoThrow<Node>();
  if (!node) {
    LOG_ERR("SDFS", "OOM: %u bytes for the family %s", static_cast<unsigned>(sizeof(Node)), name);
    unread_.store(true, std::memory_order_release);
    return nullptr;
  }
  node->family = std::move(family);
  node->family.name = name;  // a name not on the card is kept too, with no files: it is not looked for again
  node->generation.store(generation, std::memory_order_relaxed);
  node->next = first_.load(std::memory_order_relaxed);
  first_.store(node.get(), std::memory_order_release);
  return familyOf(*node.release());
}

uint8_t SdCardFamilyLookups::count() const {
  uint8_t count = 0;
  for (const Node* node = first_.load(std::memory_order_acquire); node && count < UINT8_MAX; node = node->next) ++count;
  return count;
}

void SdCardFamilyLookups::drop() {
  std::unique_ptr<Node> node(first_.exchange(nullptr, std::memory_order_acq_rel));
  while (node) node.reset(node->next);
}

void SdCardFamilyLookups::release() {
  const std::lock_guard<std::mutex> guard(mutex_);
  const uint32_t generation = registry_.generation();
  bool current = true;
  for (const Node* node = first_.load(std::memory_order_acquire); node; node = node->next) {
    current &= node->generation.load(std::memory_order_acquire) == generation;
  }
  if (current && !unread() && count() <= kKept) return;
  drop();
  unread_.store(false, std::memory_order_release);
}
