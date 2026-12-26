#include "ProfileRow.h"

#include <I18n.h>

#include <utility>

#include "ReadingProfileChoice.h"
#include "RecentBooksStore.h"
#include "activities/RenderLock.h"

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
  take(bookReaderSettings(withChoice(pending_.own, profileChoice(slot, profiles_), profiles_), profiles_,
                          pending_.traits));
}

bool ProfileRow::savedTo(const uint8_t id, const std::string& bookPath) {
  BookReaderOverrides own = pending_.own;
  const bool stored =
      takeSavedProfile(own, id, bookPath, [](const std::string& path, const BookReaderOverrides& overrides) {
        return RECENT_BOOKS.setReaderOverrides(path, overrides);
      });
  // Either way: the profile that was saved can be the one the book had already.
  ReadingProfiles profiles = ReadingProfiles::load();
  BookReaderSettings settings = bookReaderSettings(std::move(own), profiles, pending_.traits);

  RenderLock lock;
  profiles_ = std::move(profiles);
  take(std::move(settings));
  return stored;
}

void ProfileRow::take(BookReaderSettings settings) {
  const int8_t bionicBefore = pending_.own.bionicReadingOverride;
  pending_ = std::move(settings);
  // Only then: what the row has flipped since the screen opened still goes back to what it opened with.
  if (openedBionicReading_ != nullptr && pending_.own.bionicReadingOverride != bionicBefore) {
    *openedBionicReading_ = pending_.own.bionicReadingOverride;
  }
}

std::string ProfileRow::label(const uint8_t slot) const {
  if (slot == 0) {
    // What the book would get with nothing picked, whatever it has now.
    const ReadingProfile* const fallback = profiles_.defaultFor(pending_.traits);
    std::string automatic = tr(STR_AUTOMATIC);
    if (fallback != nullptr) automatic += " (" + fallback->name + ")";
    return automatic;
  }
  if (slot == 1) return tr(STR_NONE_OPT);
  const auto all = profiles_.all();
  return static_cast<size_t>(slot - 2) < all.size() ? all[slot - 2].name : std::string();
}
