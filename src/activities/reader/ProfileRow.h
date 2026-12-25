#pragma once

#include <cstdint>
#include <string>

#include "BookReaderSettings.h"
#include "ReadingProfiles.h"
#include "activities/settings/SettingInfo.h"

// The "Profile" row of the reader menu and Quick Overrides: Automatic, None, then the profiles by name. A pick goes
// into the screen's settings at once, so its other rows show what the book has under that profile. Holds the profiles
// for as long as the screen is open.
class ProfileRow {
 public:
  // `pending` and `openedBionicReading` outlive the row. The latter is for the reader menu's Off / On row
  // (OnOffOverride): a pick can drop the value that row opened with, which it must then not bring back.
  explicit ProfileRow(BookReaderSettings& pending, int8_t* openedBionicReading = nullptr);
  ProfileRow(const ProfileRow&) = delete;
  ProfileRow& operator=(const ProfileRow&) = delete;

  // Its accessors point at this object.
  SettingInfo item();

 private:
  void pick(uint8_t slot);
  std::string label(uint8_t slot) const;

  BookReaderSettings& pending_;
  int8_t* const openedBionicReading_;
  const ReadingProfiles profiles_;
};
