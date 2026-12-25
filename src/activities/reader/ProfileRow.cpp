#include "ProfileRow.h"

#include <I18n.h>

#include "ReadingProfileChoice.h"

ProfileRow::ProfileRow(BookReaderSettings& pending, int8_t* const openedBionicReading)
    : pending_(pending), openedBionicReading_(openedBionicReading), profiles_(ReadingProfiles::load()) {}

SettingInfo ProfileRow::item() {
  // A list and never a cycle: each step of a cycle would drop more of the book's values.
  return SettingInfo::DynamicEnumCtx(
             StrId::STR_PROFILE, {}, this,
             [](const void* ctx) -> uint8_t {
               const auto* row = static_cast<const ProfileRow*>(ctx);
               return profileSlot(row->pending_.own.profileOverride, row->profiles_);
             },
             [](void* ctx, uint8_t v) { static_cast<ProfileRow*>(ctx)->pick(v); })
      .withDynamicOptions(
          [](const void* ctx) -> uint8_t {
            return static_cast<uint8_t>(2 + static_cast<const ProfileRow*>(ctx)->profiles_.all().size());
          },
          [](const void* ctx, const uint8_t index) -> std::string {
            return static_cast<const ProfileRow*>(ctx)->label(index);
          })
      .withSelectorActivity();
}

void ProfileRow::pick(const uint8_t slot) {
  const int8_t choice = profileChoice(slot, profiles_);
  const int8_t bionicBefore = pending_.own.bionicReadingOverride;
  pending_ = bookReaderSettings(withChoice(pending_.own, choice, profiles_), profiles_);
  // Only then: what the row has flipped since the screen opened still goes back to what it opened with.
  if (openedBionicReading_ != nullptr && pending_.own.bionicReadingOverride != bionicBefore) {
    *openedBionicReading_ = pending_.own.bionicReadingOverride;
  }
}

std::string ProfileRow::label(const uint8_t slot) const {
  if (slot == 0) return tr(STR_AUTOMATIC);
  if (slot == 1) return tr(STR_NONE_OPT);
  const auto all = profiles_.all();
  return static_cast<size_t>(slot - 2) < all.size() ? all[slot - 2].name : std::string();
}
