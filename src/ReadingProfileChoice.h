#pragma once

#include <cstdint>
#include <string_view>

#include "BookReaderOverrides.h"

struct BookReaderSettings;
class ReadingProfiles;

// Picking a reading profile for a book, and saving a book's settings to one. A choice is what
// BookReaderOverrides::profileOverride stores: -1 Automatic, 0 None, else a profile's id.

// A book's own values come before its profile, so they would hide it: drops those `profile` sets itself. The font is
// one value here: a built-in family, a card font and Publisher Fonts.
void dropValuesSetBy(BookReaderOverrides& own, const BookReaderOverrides& profile);

// `own` with `choice` picked. Only picking a profile drops values.
BookReaderOverrides withChoice(BookReaderOverrides own, int8_t choice, const ReadingProfiles& profiles);

// The choice after the profile in effect: None, then the profiles in the file's order, and round.
int8_t nextChoice(const BookReaderSettings& settings, const ReadingProfiles& profiles);

// The options of the "Profile" row are Automatic, None, then the profiles. A profile that is gone shows as Automatic.
uint8_t profileSlot(int8_t choice, const ReadingProfiles& profiles);
int8_t profileChoice(uint8_t slot, const ReadingProfiles& profiles);

// What "Save to Profile" stores: the values the book is read with that are its own or its profile's. What only follows
// the global setting stays unset, so that the profile's books go on following it.
BookReaderOverrides valuesToSave(const BookReaderSettings& settings);

// A typed profile name without the spaces at its ends. Empty: no name.
std::string_view trimmedProfileName(std::string_view typed);
