#include "SdCardFamilyLookups.h"

#include <Arduino.h>
#include <Logging.h>

using Found = HalStorage::Found;

const SdCardFontFamilyInfo* SdCardFamilyLookups::fromList(const char* name) const {
  const SdCardFontFamilyInfo* const family = registry_.findFamily(name);
  if (!family && !registry_.wholeList()) {
    LOG_DBG("SDFS", "%s is not in the font list, which does not hold every family of the card", name);
  }
  return family;
}

const SdCardFontFamilyInfo* SdCardFamilyLookups::find(const char* name) const {
  const auto known = [this, name](const uint8_t count, const SdCardFontFamilyInfo*& family) {
    for (uint8_t i = 0; i < count; ++i) {
      if (families_[i].name != name) continue;
      family = families_[i].files.empty() ? nullptr : &families_[i];
      return true;
    }
    return false;
  };
  if (generation_.load(std::memory_order_acquire) != registry_.generation()) return fromList(name);
  const SdCardFontFamilyInfo* family = nullptr;
  if (known(count_.load(std::memory_order_acquire), family)) return family;
  const std::lock_guard<std::mutex> guard(mutex_);
  const uint8_t count = count_.load(std::memory_order_relaxed);
  if (known(count, family)) return family;  // read meanwhile by the other task
  if (count == kCount) {
    LOG_DBG("SDFS", "%u families read one at a time; the list answers for %s", static_cast<unsigned>(kCount), name);
    return fromList(name);
  }
  SdCardFontFamilyInfo& slot = families_[count];
  const unsigned long startMs = millis();
  Found found = registry_.findOnCard(name, slot);
  // Once more at once: a read that fails now and then goes through, and without the font the book is laid out anew.
  if (found == Found::Unknown) found = registry_.findOnCard(name, slot);
  if (found == Found::Unknown) {
    LOG_ERR("SDFS", "Family %s could not be read; asked for again at the next screen", name);
    unread_.store(true, std::memory_order_release);
  }
  slot.name = name;  // a name not on the card is kept too, with no files: it is not looked for again
  count_.store(static_cast<uint8_t>(count + 1), std::memory_order_release);
  LOG_DBG("SDFS", "Family %s read from the card: %u files, %lu ms", name, static_cast<unsigned>(slot.files.size()),
          millis() - startMs);
  return found == Found::Yes ? &slot : nullptr;
}

void SdCardFamilyLookups::release() {
  const std::lock_guard<std::mutex> guard(mutex_);
  const uint8_t count = count_.load(std::memory_order_relaxed);
  // An install since they were read may have changed a family (FontInstaller reads the names again); with all taken,
  // the families of the next book find room.
  if (!unread() && count < kCount && generation_.load(std::memory_order_relaxed) == registry_.generation()) return;
  for (uint8_t i = 0; i < count; ++i) {
    families_[i].name.clear();
    std::vector<SdCardFontFileInfo>().swap(families_[i].files);
  }
  count_.store(0, std::memory_order_release);
  unread_.store(false, std::memory_order_release);
  generation_.store(registry_.generation(), std::memory_order_release);
}
