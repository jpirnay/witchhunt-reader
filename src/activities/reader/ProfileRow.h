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

  // The settings of the book at `bookPath` were saved to the profile `id`: reads the profiles again and leaves the book
  // with that profile and no values of its own, on the card too, whatever ends the visit. False when the card did not
  // take that: the book then keeps its values, on the card and here. The render task reads what is replaced: takes the
  // render lock for it, after the card work, so the caller must not hold it.
  bool savedTo(uint8_t id, const std::string& bookPath);

 private:
  void pick(uint8_t slot);
  void take(BookReaderSettings settings);
  std::string label(uint8_t slot) const;

  BookReaderSettings& pending_;
  int8_t* const openedBionicReading_;
  ReadingProfiles profiles_;
};
