# Reading profiles: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** a named set of reading settings that many books share, picked per book or by default for a file type or
language, with the book's own settings on top.

**Architecture:** a book's own values stay in its `overrides.bin`, which gains the id of its profile. The profiles are
in `/.crosspoint/profiles.bin`. One function, `bookReaderSettings(path)`, puts own value, profile and global setting in
order, and everything that draws the open book asks it.

**Tech stack:** C++20 without exceptions, host GoogleTest under CMake.

**Spec:** `docs/superpowers/specs/2026-12-25-reading-profiles-design.md` (approved 2026-12-25). Read it first; this plan
does not repeat its reasons.

## Pull requests

| PR | Tasks | Waits for |
|---|---|---|
| 1. Refactor, no change in behaviour | 1, 2 (one commit each) | |
| 2. Storage and lookup | 3, 4, 5 | 1 |
| 3a. Pick, save, manage | 6, 7, 8 | 2 |
| 3b. "Applies to" | 9 | 3a |
| 4. Default for a file type | 10 | 3b |
| 5. Default for a language | 11, 12 | 4 |

Each is against `master` after the one before has merged, never stacked. #300 touches the same reader files: look at its
state before PR 1.

## Global constraints

- Value order: the book's own value, the profile, the global setting. Profile and global setting together are the
  **base**. The base takes the place of the global setting everywhere, never of the book's own value.
- The base is looked up when asked for: a serial or web `SET` under an open book must go on working.
- A font is one group: built-in family, card font and Publisher Fonts. A profile that sets a built-in family hides the
  global card font, and the other way round.
- At most 8 profiles, names up to 32 bytes, ids 1 to 126. `profiles.bin` under 2 KB.
- No profile, no difference: without `profiles.bin` every book looks as before and no chapter is laid out again.
- `SECTION_FILE_VERSION` and the format version of `overrides.bin` stay. Enums and fields are appended.
- Nothing of the profiles in RAM while no book and no profile screen is open. No growth of a container without
  `heapHasBlockFor` (`lib/Memory/HeapFit.h`).
- Whole files are replaced through `FileReplace`. New strings go in with their first use, `english.yaml` only.
- Do not add: dictionary, orientation, light or Dark Mode in a profile; editing on the web; XTC; EPUB code styling.

## Review focus

- A profile names a card font that has since been deleted: the global font is used, and changing another value of the
  profile must not lose the name (Tasks 5 and 9).
- `profiles.bin` from a newer firmware, or a card error while reading it: the file must not be overwritten (Task 4).
- The profile a book uses is deleted while the book is closed: it opens with its defaults, no error (Task 5).
- "Next profile" pressed several times fast, on a page that is still being laid out: the last press counts, and each
  press drops only what its own profile sets (Task 6).
- A card error while saving to a profile: the book keeps its own values (Task 7).

---

## PR 1: refactor

### Task 1: one struct instead of 18 members

**Files:** modify `src/activities/reader/EpubReaderActivity.{h,cpp}`, `EpubReaderMenuActivity.{h,cpp}`,
`QuickOverridesActivity.{h,cpp}` (all in `src/activities/reader/`), `src/activities/ActivityResult.h`, and the users of
`MenuResult`: `SettingsSubmenuActivity.cpp:36` and the positional initialisers in `EpubReaderMenuActivity.cpp:505,
:595`.

**Produces:**
- `BookReaderOverrides own_` in the reader, in place of its `book*Override` members.
- `BookReaderOverrides MenuResult::overrides`, in place of the 15 single fields. The menu gets the whole struct and
  returns it whole, so margin, paragraph spacing and text darkness pass through it unchanged.
- `void EpubReaderActivity::applyBookReaderOverrides(BookReaderOverrides next)`, the only overload.
- `QuickOverridesActivity(GfxRenderer&, MappedInputManager&, BookReaderOverrides initial, bool verticalAllowed)`.

- [ ] Before the change, build and run `BookReaderOverridesTest`, `RecentBooksFileTest`, `RecentBooksStoreTest` and
      `ReaderBarsLayoutTest`. They must pass unchanged afterwards: this task has no new test.
- [ ] Replace the members, the parameter lists and the fields. Keep the comparisons on the book's raw values
      (`layoutOverridesUnchanged`, guide dots left out, images through `ReaderImageMode::forLayout`).
- [ ] `grep -nE "book[A-Z][A-Za-z]+Override\b" src/activities/reader/EpubReaderActivity.*` finds nothing.
- [ ] Run the four suites. Commit: `refactor(reader): keep a book's own settings in one struct`

### Task 2: one place that puts the values in order

**Files:** create `src/BookReaderSettings.{h,cpp}` (pure, for host tests) and `src/BookReaderSettingsLookup.cpp` (the
card and the stores); modify `src/main.cpp`, `src/SdCardFontSystem.cpp`,
`src/activities/reader/EpubReaderActivity.{h,cpp}`, `EpubReaderMenuActivity.cpp`, `ReaderBarsController.cpp`,
`ReaderActivity.cpp`, `ReaderUtils.h`. Test: create `test/book_reader_settings/`.

**Produces:**

```cpp
// The global setting behind `field`, read from SETTINGS at each call.
int8_t globalReaderValue(BookReaderOverrides::Field field);

struct BookReaderSettings {
  BookReaderOverrides own;
  int8_t base(BookReaderOverrides::Field field) const;   // what the book has without a value of its own
  int8_t value(BookReaderOverrides::Field field) const;  // own, else base()
  bool hasOwnFont() const;                               // a built-in family or a card font, not Publisher Fonts
  const char* baseSdFontFamily() const;                  // "": the base font is baseFontFamily(), a built-in one
  uint8_t baseFontFamily() const;
};

BookReaderSettings bookReaderSettings(const std::string& path);  // BookReaderSettingsLookup.cpp
```

- [ ] Tests, for every `Field` in a loop: `value()` is the own value when set, `globalReaderValue()` when not; a change
      of `SETTINGS` after construction shows in `base()`; `hasOwnFont()` is false with only Publisher Fonts set.
- [ ] See them fail, implement, run.
- [ ] The four places that read a book's settings use it: `chooseEpubFonts()`, `bookFontsPendingForPath()`,
      `EpubReaderActivity::onEnter()`, `drawCurrentPageToBuffer()`.
- [ ] Every read of a global value *for the open book* goes to it. To change: the 67 reads in `EpubReaderActivity.cpp`
      and 18 in `EpubReaderMenuActivity.cpp`; `publisherFontsMode()`, `publisherFontsCache()` and `chooseEpubFonts()` in
      `main.cpp`; the last return of `bookSdFontFamily()` (`SdCardFontSystem.cpp`); `ReaderBarsController::nextFont()`;
      the default argument of `ReaderUtils::addReaderMargins`. To leave: writes; `globalLayoutValues()`;
      `applyTextDarkness()`; the settings-row functions (`SdCardFontSystem.cpp:160-229`); `DictHtmlPages.cpp`;
      `main.cpp:2589`; `CrossPointSettings::getReaderFontId/getReaderLineCompression`; the built-in family as the last
      resort in `resolveReaderFont()`.
- [ ] Leave `ReaderActivity.cpp:746` for Task 5: it is a change in behaviour.
- [ ] Commit: `refactor(reader): resolve a book's settings in one place`

**Check of PR 1:** CI on the final tree, size against master, and one reader with a book that has its own settings:
menu, Quick Overrides, Layout sheet, sleep page, each against a master build.

## PR 2: storage and lookup

### Task 3: the shared encoder and the book's profile id

**Files:** modify `src/BookReaderOverrides.{h,cpp}`. Test: `test/book_reader_overrides/`.

**Produces:**
- `BookReaderOverridesCodec::append(std::string& out, const BookReaderOverrides&)` and
  `size_t BookReaderOverridesCodec::read(std::string_view bytes, BookReaderOverrides& out)`: the bytes it used, 0 when
  cut short. The bytes are those of `overrides.bin` from the font-size numbering to the end of the font's name.
- `Field::Profile`, last before `Count`, and `int8_t profileOverride = -1`: -1 nothing picked, 0 "None", 1 to 126 an id.

- [ ] Tests: the file written for a given struct is byte for byte what master writes, apart from the count and the one
      new value; a file with 17 fields loads with `profileOverride == -1`; 0, 1 and 126 come back, 127 and -2 load as
      -1; a struct with only `profileOverride = 0` is written, not removed.
- [ ] See them fail, implement, run. `value(Field::Profile)` and `base(Field::Profile)` return -1.
- [ ] Commit: `feat(reader): let a book name its reading profile`

### Task 4: the profiles' file

**Files:** create `src/ReadingProfiles.{h,cpp}`; modify `docs/file-formats.md`. Test: create `test/reading_profiles/`,
on the file-backed `HalStorage` of `test/zip_entry_reader`.

**Produces:**

```cpp
struct ReadingProfile {
  struct DefaultFor {
    enum class FileType : uint8_t { Any, Epub, Txt, Markdown };  // stored as a number: append only
    FileType fileType = FileType::Any;
    std::string language;      // the main part of a tag, lower case: "zh". "": any
    bool rightToLeft = false;  // only with a language
    bool any() const;          // false for {Any, ""}: this profile is no default
    bool operator==(const DefaultFor&) const = default;
  };
  uint8_t id = 0;
  std::string name;
  DefaultFor defaultFor;
  BookReaderOverrides values;  // its profileOverride is stored and read as -1
};

class ReadingProfiles {
 public:
  static constexpr size_t kMaxProfiles = 8, kMaxNameBytes = 32;
  static constexpr uint8_t kMaxId = 126;
  enum class Change : uint8_t { Ok, Full, NotFound, CardError };
  static ReadingProfiles load();  // empty without a file
  std::span<const ReadingProfile> all() const;
  const ReadingProfile* find(uint8_t id) const;
  Change add(std::string_view name, const BookReaderOverrides& values, uint8_t& id);
  Change update(const ReadingProfile& profile);  // by id
  Change remove(uint8_t id);
};
```

Each change writes the file; when that fails, the object stays as it was. Layout: magic `RP`, `u8` version 1, `u8` next
id, `u8` count, then per profile a `u16` length and id, file type, right-to-left flag, language and name (`u8` length
each) and the codec's bytes. The length lets an older reader skip what a later one appends to a record.

- [ ] Tests, writing: 8 profiles come back equal; the ninth gives `Full`; a name of 40 bytes is cut to at most 32 at a
      whole UTF-8 character; ids count up past a removed one, and after 126 the lowest free one is taken; the file of 8
      profiles with the longest names is under 2 KB.
- [ ] Tests, reading: only `profiles.bin.old` there; a record with extra bytes at its end; a cut last record keeps the
      whole ones before it, a wrong magic gives none, and in both cases the next change replaces the file; **version 2,
      or an open or read that fails: empty list, every change returns `CardError`, the file's bytes are untouched**.
- [ ] See them fail, implement, run. Commit: `feat(reader): store reading profiles`

### Task 5: the resolver

**Files:** modify `src/BookReaderSettings.{h,cpp}`, `src/BookReaderSettingsLookup.cpp`,
`src/activities/reader/EpubReaderActivity.cpp`, `ReaderActivity.cpp:746`. Test: `test/book_reader_settings/`.

**Produces:**
- `BookReaderSettings` gains `BookReaderOverrides profile` and `uint8_t profileId = 0` (0: none in effect).
- `BookReaderSettings resolveBookReaderSettings(BookReaderOverrides own, const ReadingProfiles&, bool
  (*familyOnCard)(const char*))`.
- `bool sameLayout(const BookReaderSettings& a, const BookReaderSettings& b)`: compares `value()` of every field and the
  font, guide dots left out, images through `ReaderImageMode::forLayout`. It replaces the raw comparison of Task 1.

- [ ] Tests, for every `Field`: own over profile over global. The font: a profile's built-in family gives
      `baseSdFontFamily() == ""` although a global card font is set; a profile's card font hides the global built-in
      one; **a card font that is not on the card counts as unset, and `profile` in `ReadingProfiles` keeps its name**;
      `hasOwnFont()` is false with only a profile font.
- [ ] Tests, the id: 0 gives no profile; **an id that does not exist gives none, and `own.profileOverride` is kept**.
- [ ] See them fail, implement, run. `bookReaderSettings()` opens `profiles.bin` only when the book names a profile
      (Tasks 10 and 11 add the defaults).
- [ ] `ReaderActivity.cpp:746` passes the resolved Publisher Styles to `Epub::load()`. Today it passes the global one,
      so with the global setting off, a book with its own set to on never gets its stylesheet read by the reader (read
      from the code; confirm it on a reader before the pull request says so).
- [ ] Commit: `feat(reader): read a book with its profile's settings`

**Check of PR 2:** X3, with `overrides.bin` and `profiles.bin` written by a host test and copied to the card: the page,
the sleep page without a second layout in the log, the heap at the open against master.

## PR 3a: pick, save, manage

### Task 6: picking a profile

**Files:** create `src/ReadingProfileChoice.{h,cpp}` (pure); modify `EpubReaderMenuActivity.{h,cpp}`,
`QuickOverridesActivity.{h,cpp}`, `EpubReaderActivity.cpp`, `src/CrossPointSettings.{h,cpp}` (`BTN_NEXT_PROFILE`, last
in `BUTTON_ACTION`), `src/ButtonActionNames.h` (`"nextProfile"`), `src/ButtonActionOptions.h`, `english.yaml`. Tests:
`test/reading_profile_choice/` (new), `test/button_action_mirror`, `test/button_action_options`.

**Produces:**
- `void dropValuesSetBy(BookReaderOverrides& own, const BookReaderOverrides& profile)`
- `BookReaderOverrides withChoice(BookReaderOverrides own, int8_t choice, const ReadingProfiles&)`: -1 Automatic, 0
  None, else an id. Sets `profileOverride`; drops values only for an id.
- `int8_t nextChoice(const BookReaderSettings&, const ReadingProfiles&)`: None, then the profiles in the file's order.

- [ ] Tests: a book with images off, picked onto a profile with only a size, keeps images off and loses its size; a
      profile that sets any of built-in family, card font and Publisher Fonts drops all three of the book's, one that
      sets none of them drops none; None and Automatic drop nothing; `nextChoice` goes None, A, B, None, starts at the
      profile *in effect*, and gives 0 without profiles; **three presses in a row drop the union of what the three
      profiles set, and nothing else**.
- [ ] See them fail, implement, run.
- [ ] The "Profile" row, first on the menu's Settings tab and in Quick Overrides, opens a list like the font row's:
      Automatic, None, the profiles. Before PR 4 no defaults exist, and Automatic has no name beside it.
- [ ] "Next profile" applies the choice through `applyBookReaderOverrides()` and shows the name with
      `ToggleNotice::showMessage`. Without profiles it shows "No reading profiles" and changes nothing.
- [ ] "Default" in the reader menu names the base's value.
- [ ] Commit: `feat(reader): pick a reading profile for a book`

### Task 7: saving to a profile

**Files:** create `src/activities/settings/ReadingProfilesActivity.{h,cpp}` with `enum class Mode { Save, Manage }`,
after `OpdsServerListActivity`; modify `src/ReadingProfileChoice.{h,cpp}`, `EpubReaderMenuActivity.cpp`,
`EpubReaderActivity.cpp`, `english.yaml`. Test: `test/reading_profile_choice/`.

**Produces:** `BookReaderOverrides valuesToSave(const BookReaderSettings&)`; `ReadingProfilesActivity(GfxRenderer&,
MappedInputManager&, Mode, BookReaderOverrides toSave = {})`, whose result in Save mode is the id saved to.

- [ ] Tests for `valuesToSave`: a value only the global setting has is -1; own over profile; an own font while the
      global Publisher Fonts are "All text" is saved with Publisher Fonts Off; a profile's font with the book's own
      Publisher Fonts "All text" keeps both; `profileOverride` is -1.
- [ ] Test: resolving a book with `own = {profileOverride: id}` and the saved profile gives `sameLayout` with the book
      before saving.
- [ ] See them fail, implement, run.
- [ ] The screen: "New profile", then the existing ones. New asks for a name (`KeyboardEntryActivity`, 32 bytes) and
      does nothing on an empty one. Existing asks first (`ConfirmationActivity`), then replaces the values and keeps
      name, id and default. With 8 profiles "New profile" shows that the list is full.
- [ ] The profile is written first. **Only on `Change::Ok` does the book become `{profileOverride: id}`**; otherwise a
      message, and the book keeps what it had.
- [ ] Commit: `feat(reader): save a book's settings as a reading profile`

### Task 8: managing profiles, and the documentation

**Files:** create `src/activities/settings/ReadingProfileActivity.{h,cpp}` (one profile's page); modify
`ReadingProfilesActivity.cpp`, `src/activities/settings/SettingInfo.h` (`SettingAction::ReadingProfiles`),
`SettingActionDispatch.cpp`, `src/SettingsList.h`, `english.yaml`, `docs/user-guide/reading.md`, `settings.md`,
`docs/future_work/cjk.md:272` ("Text settings per script" goes).

- [ ] Settings > Reader > "Reading profiles" opens Manage mode. A profile opens a page with Rename and Delete; Delete
      asks first and says that its books go back to the global settings. An empty list shows one line: how to make one
      from the reader menu.
- [ ] Run `SettingsGroupingTest` and `TimezoneTest` (it compiles `SettingsList.h`).
- [ ] The guide says what a profile holds, how to pick, save, change and delete one, and that a book's own settings come
      first.
- [ ] Commit: `feat(settings): manage reading profiles`

**Check of PR 3a:** X3 and Murphy: make a profile from a book, pick it for a second one, go round with the button,
rename, delete, open the second book again.

## PR 3b: "Applies to"

### Task 9: the Layout sheet writes to the book, to all books or to the profile

**Files:** modify `src/activities/reader/ReaderLayoutValues.h`, `ReaderLayoutSheet.h`, `ReaderLayoutControls.h`,
`ReaderBarsController.{h,cpp}`, `src/activities/ActivityResult.h` (`ReaderBarsResult`), `EpubReaderActivity.{h,cpp}`,
`src/ReadingProfileChoice.{h,cpp}`, `english.yaml`, `docs/serial-test-api.md`, `docs/user-guide/reading.md`. Tests:
`test/reader_layout_controls`, `test/reader_bars_layout`, `test/reading_profile_choice`.

**Produces:**

```cpp
enum class LayoutScope : uint8_t { ThisBook, AllBooks, Profile };
LayoutScope nextScope(LayoutScope scope, bool hasProfile);  // ThisBook, AllBooks, Profile, ThisBook

struct ReaderLayoutChange {
  ReaderLayoutValues values;
  LayoutScope scope = LayoutScope::AllBooks;
  uint16_t pressed = 0;  // a bit per value of ReaderLayoutValues changed since the scope was entered
};

struct LayoutStores {
  BookReaderOverrides own;      // of the book
  BookReaderOverrides profile;  // the profile's values, to write when writeProfile
  bool writeProfile = false;
  bool writeGlobals = false;
};
// `sheetChoice`: the book's profileOverride when the bars opened. `sheetProfile`: the profile the sheet offers, as
// stored; null without one.
LayoutStores storesFor(const ReaderLayoutChange&, const BookReaderSettings& before, int8_t sheetChoice,
                       const ReadingProfile* sheetProfile, bool languageFontStandsIn);
```

`ReaderBarsController::Info` gets `scope`, `profileName` and `profileValues` in place of `thisBookOnly`;
`liveLayoutValues()`, `resync()`, `OwedLayout`, `applyReaderLayout()` and `storeReaderLayout()` take the scope with
them.

- [ ] Tests for a round: with a profile, ThisBook, AllBooks, Profile, ThisBook, and the values shown are the book's,
      the global ones, the profile's, the profile's; without one, two values, as now. It starts on ThisBook when the
      book has a layout value of its own, else on Profile, else on AllBooks.
- [ ] Tests for `storesFor`: ThisBook sets all nine own values and keeps `profileOverride`; with `languageFontStandsIn`
      it leaves the font out unless the font's bit is set; AllBooks clears the nine, sets `writeGlobals`, and sets
      `profileOverride = 0` where a profile was in effect; Profile clears the nine, puts `sheetChoice` back (-1 where a
      default had chosen the profile), and changes only the pressed values of the profile; a pressed font brings
      Publisher Fonts Off; Profile with nothing pressed has `writeProfile == false`.
- [ ] Test: **a profile whose card font is missing keeps that font's name when only its size is pressed**
      (`before.profile` has lost it, so `storesFor` starts from `sheetProfile`).
- [ ] Tests for the look: the cell with a profile name of 32 bytes fits at every size in `test/reader_bars_layout`.
- [ ] See them fail, implement, run.
- [ ] The reader writes the profile before it lays the page out, `settings.json` after it (`settingsSaveOwed_`). A font
      that waits for the bars to close is written when they do. When the profile cannot be written: a message, and the
      sheet goes back to the values before.
- [ ] Serial: `own=` stays, `scope=book|all|profile` is new, and the reader's `STATE` has `profile=<id>:<name>`.
- [ ] Commit: `feat(reader): change a reading profile on the layout sheet`

**Check of PR 3b:** X3 (a font waits for the bars to close) and Murphy (small screen, touch): a round, one press in each
scope, a second book of the same profile afterwards.

## PR 4: default for a file type

### Task 10

**Files:** modify `src/ReadingProfiles.{h,cpp}`, `src/BookReaderSettings.{h,cpp}`, `src/BookReaderSettingsLookup.cpp`,
`src/activities/settings/ReadingProfileActivity.cpp`, `EpubReaderMenuActivity.cpp`, `english.yaml`, the user guide.
Tests: `test/reading_profiles`, `test/book_reader_settings`.

**Produces:**
- `struct BookTraits { BookFormat format = BookFormat::Epub; }`, which `resolveBookReaderSettings()` takes as its third
  parameter. Task 11 adds the language.
- `const ReadingProfile* ReadingProfiles::defaultFor(const BookTraits&) const`.
- `ReadingProfiles::update()` takes a default another profile has away from that one, in the same write.

- [ ] Tests: `profileOverride` -1 takes the Markdown default for a `.md` and none for an `.epub`; 0 takes none; an id
      beats the default; an id that no longer exists takes the default; taking a default over leaves one owner after a
      reload.
- [ ] See them fail, implement, run. The format is `Epub::formatOf(path)`. `profiles.bin` is now opened for every book
      with -1 when it exists.
- [ ] The page gets "Default for file type": None, EPUB, TXT, Markdown. Automatic names the profile it resolves to.
- [ ] Commit: `feat(reader): use a reading profile by default for a file type`

**Check of PR 4:** one reader, one book of each type, with the time to the first page of a known book against master.

## PR 5: default for a language

### Task 11: the match

**Files:** as Task 10, and `lib/Epub/Epub/BookMetadataCache.{h,cpp}`, `src/SdCardFontSystem.{h,cpp}`. Tests:
`test/reading_profiles`, `test/book_reader_settings`, `test/book_metadata_cache/BookLanguageTest.cpp`.

**Produces:**
- `BookTraits` gains `std::string language` ("": unknown or none) and `bool rightToLeft = false`.
- `static bool BookMetadataCache::readLanguage(const std::string& cachePath, std::string& language, bool& rightToLeft)`,
  which reads on over cover, text reference, series, series index and description to the page direction.
- `SdCardFontSystem::setReaderLanguage(const std::string& language, bool rightToLeft)`, `readerLanguage()` and
  `readerRightToLeft()`; `clearReaderLanguage()` and `setReaderLanguagePending()` clear both. `bookReaderSettings()`
  takes the traits from there.

- [ ] Tests for the order: picked, then type and language, then type, then language, then none, with every pair of
      defaults present. "zh" takes "zh-Hant-TW" and "ZH_cn", not "zha"; "Chinese, right to left" beats "Chinese" for an
      rtl spine and takes no other book; type and plain language beats the right-to-left language alone.
- [ ] Tests for `readLanguage`: a book with a long description and an rtl spine; a file cut inside the description gives
      false.
- [ ] See them fail, implement, run. Compare with `language_tag::normalised` and `language_tag::hasPrimary`.
- [ ] The page gets "Default for language": None, then the main part of each interface language (`LANGUAGE_CODES`),
      each once, named by `HyphenationPacks::languageName`. Its table lacks some, Chinese, Japanese and Korean among
      them: add them by its rule, the English name where the interface fonts do not draw the script. A language with
      `TypographyProfile::verticalAllowed` is followed by its "right to left" line. File type and language set together
      count together, and the page says so.
- [ ] Commit: `feat(reader): use a reading profile by default for a language`

### Task 12: the right font from the start

**Files:** modify `src/activities/reader/ReaderActivity.cpp` (`onEnter()`, from the cached language to
`ensureSdFontLoadedForPath`), `src/main.cpp` (`bookFontsPendingForPath`, `openUiBookFonts`), `src/SdCardFontSystem.cpp`
(`waitsForReaderLanguage`), `EpubReaderActivity::drawCurrentPageToBuffer()`. Test: `test/reading_profiles`.

**Produces:** `bool ReadingProfiles::languageCouldDecide(const BookReaderOverrides& own, BookFormat) const`: nothing is
picked, and a profile with a language, for any type or for this one, exists.

- [ ] Tests: false without language defaults, with a profile or "None" picked, and with a language default for another
      file type only; true otherwise, also when the type alone has a default.
- [ ] `waitsForReaderLanguage()` is also true, while the language is pending, when `languageCouldDecide()` is.
- [ ] A book with a metadata sidecar (`SidecarFiles::metadataPath`) counts as pending when `languageCouldDecide()`.
- [ ] After `load()`, once the language is known and while the framebuffer is still lent, `bookFontsPendingForPath()` is
      asked again, and `BookFonts::prepare()` runs if it now says yes.
- [ ] The sleep page asks `Epub::readCachedLanguage()` before `bookReaderSettings()`, so that Publisher Styles and font
      are those of the reader.
- [ ] Commit: `perf(reader): choose a language profile's font before loading one`

**Check of PR 5:** X3, a first and a later open of a Chinese and an English book with a default for each, with and
without a metadata sidecar. The log shows one font load per open, and the sleep page lays nothing out again. The time
of a first open and the smallest free block during it, against master.

## Validation of every pull request

- The touched suites here, CI's `unit-tests` on the final tree, `pio check` in CI.
- Local builds: `default` and `gh_release`. The S3 boards are left to CI.
- `RAM:` and `Flash:` from the CI build against master's. The X3/X4 build has about 245 KB of its slot left.
- The pull request says what ran on which reader and what did not.
