#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "BookReaderOverrides.h"
#include "BookReaderSettings.h"
#include "activities/reader/ReaderLayoutValues.h"

struct ReadingProfile;
class ReadingProfiles;

// Picking a reading profile for a book, saving a book's settings to one, and what the reader bars' Layout sheet stores.
// A choice is what BookReaderOverrides::profileOverride stores: -1 Automatic, 0 None, else a profile's id.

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

// Leaves the book at `bookPath` with the profile `id`, which its settings were just saved to, and no values of its own,
// and puts that on the card with `store` (RecentBooksStore::setReaderOverrides()). False when it could not: `own` is
// then as it was.
bool takeSavedProfile(BookReaderOverrides& own, uint8_t id, const std::string& bookPath,
                      bool (*store)(const std::string& bookPath, BookReaderOverrides& own));

// A typed profile name without the spaces at its ends. Empty: no name.
std::string_view trimmedProfileName(std::string_view typed);

// The scope the Layout sheet opens in: the book's when it has a value of its own that the tab shows, else its
// profile's, else all books'.
LayoutScope firstScope(const BookReaderSettings& book);

// The one after it.
constexpr LayoutScope nextScope(const LayoutScope scope, const bool hasProfile) {
  switch (scope) {
    case LayoutScope::ThisBook:
      return LayoutScope::AllBooks;
    case LayoutScope::AllBooks:
      return hasProfile ? LayoutScope::Profile : LayoutScope::ThisBook;
    case LayoutScope::Profile:
      break;
  }
  return LayoutScope::ThisBook;
}

// ReaderLayoutValues::font as it is stored: a built-in family, or a card font by name, or neither, the book's own
// fonts.
struct LayoutFont {
  int8_t family = -1;
  std::string card;
};

// The font settings of a scope as they are stored, for the book, the profile or all books. The tab's one number for
// them does not tell Body Text from All Text, nor a font that is set from one that is only followed.
struct ScopeFont {
  // All books have both: the family draws where the card font cannot be loaded.
  LayoutFont font;
  int8_t publisherFonts = -1;

  static ScopeFont of(const BookReaderOverrides& values) {
    return {{values.fontFamilyOverride, values.sdFontFamilyOverride}, values.publisherFontsOverride};
  }
};

// The reading profile the Layout sheet offers, as it was when the reader bars opened: All books takes the book out of
// it.
struct OfferedProfile {
  // The book with nothing but the profile: what it has without values of its own. Its profileId is 0 without one.
  BookReaderSettings settings;
  // The book's choice of a profile (BookReaderOverrides::profileOverride) that put it in effect.
  int8_t choice = -1;
};

// The card font behind the books' own fonts in `scope`: the one a book has there with no font of its own, "" for a
// built-in family. The tab's text size steps through what it offers. Points into `offered` or SETTINGS.
const char* baseCardFont(LayoutScope scope, const OfferedProfile& offered);

struct LayoutStores {
  // The book's own values from here on.
  BookReaderOverrides own;
  // The profile's from here on, to be written with writeProfile.
  BookReaderOverrides profile;
  // The global settings to change, with writeGlobals: only those (setGlobalReaderValues()).
  BookReaderOverrides globals;
  bool writeProfile = false;
  bool writeGlobals = false;
};

// Where a change on the Layout sheet goes. `before`: what the book is read with. `onCard`: the offered profile as the
// card has it, for a change that has something to store there; else null. `languageFontStandsIn`: the book is drawn in
// a font its language needs, or would be with the offered profile alone (ReaderLayoutChange::takesFontOfBase()); a font
// of the book's own would take it away. `atEntry`: the tab's (TabState::fontAtEntry()), the scope's font settings when
// it was entered: filled in here while they are not known, and put back for ReaderLayoutChange::fontOfEntry. Null where
// the scope's font is stored only once.
LayoutStores storesFor(const ReaderLayoutChange& change, const LayoutFont& font, const BookReaderSettings& before,
                       const OfferedProfile& offered, const ReadingProfile* onCard, bool languageFontStandsIn,
                       std::optional<ScopeFont>* atEntry);

// What the book was laid out with before a change on the Layout sheet.
struct LaidOutWith {
  BookReaderSettings settings;
  // The tab's values.
  ReaderLayoutValues values;
  // BookReaderSettings::publisherFonts() of that moment: `settings` reads the global ones as they are at each call.
  uint8_t publisherFonts = 0;
  bool languageFontStandsIn = false;
};

// What the change makes of the chapter's layout.
enum class Relayout : uint8_t {
  None,
  PageFirst,  // the page is laid out alone first (LayoutPreview)
  Chapter
};
// `after` and `values`: what the book is read with now, and the tab's values of that.
Relayout relayoutAfter(const LaidOutWith& before, const BookReaderSettings& after, const ReaderLayoutValues& values);
