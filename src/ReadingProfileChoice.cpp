#include "ReadingProfileChoice.h"

#include "BookReaderSettings.h"
#include "ReadingProfiles.h"

void dropValuesSetBy(BookReaderOverrides& own, const BookReaderOverrides& profile) {
  using Field = BookReaderOverrides::Field;
  const bool setsFont =
      profile.fontFamilyOverride >= 0 || !profile.sdFontFamilyOverride.empty() || profile.publisherFontsOverride >= 0;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;  // the pick itself
    const bool isFont = field == Field::FontFamily || field == Field::PublisherFonts;
    if (isFont ? setsFont : profile.get(field) >= 0) own.setFromStored(field, -1, BookReaderOverrides::current());
  }
  if (setsFont) own.sdFontFamilyOverride.clear();
}

BookReaderOverrides withChoice(BookReaderOverrides own, const int8_t choice, const ReadingProfiles& profiles) {
  own.profileOverride = choice;
  if (choice > 0) {
    if (const ReadingProfile* picked = profiles.find(static_cast<uint8_t>(choice))) {
      dropValuesSetBy(own, picked->values);
    }
  }
  return own;
}

int8_t nextChoice(const BookReaderSettings& settings, const ReadingProfiles& profiles) {
  const auto all = profiles.all();
  if (all.empty()) return 0;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id != settings.profileId) continue;
    return i + 1 < all.size() ? static_cast<int8_t>(all[i + 1].id) : int8_t{0};
  }
  return static_cast<int8_t>(all.front().id);
}

uint8_t profileSlot(const int8_t choice, const ReadingProfiles& profiles) {
  if (choice == 0) return 1;
  const auto all = profiles.all();
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id == choice) return static_cast<uint8_t>(2 + i);
  }
  return 0;
}

int8_t profileChoice(const uint8_t slot, const ReadingProfiles& profiles) {
  if (slot == 1) return 0;
  const auto all = profiles.all();
  if (slot < 2 || static_cast<size_t>(slot - 2) >= all.size()) return -1;
  return static_cast<int8_t>(all[slot - 2].id);
}
