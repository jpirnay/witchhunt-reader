# Reading profiles: design

Discussion #1276 (sungyachang). Read from the code on master 44d7f84a1; nothing here has been built or measured yet.

## Intent

A reading profile is a named set of reading settings ("English", "Chinese vertical", "Technical") that many books
share. Someone who reads English and Chinese wants another font, size and line spacing for each. Today they set these
again in every new book, as this book's own settings. With profiles they set them once, a book remembers which profile
it uses, and a change to the profile reaches all of its books.

Since #1283 TXT and Markdown files are read with the same settings as EPUBs. A profile that is the default for Markdown
gives technical documents their own look again.

- **Goals**
  - Save a set of settings under a name, pick it for a book with one row or one button, change it in one place.
  - The book's own settings stay, on top of the profile.
  - A profile can be the default for a file type, for a language, or for both.
- **Non-goals**
  - The dictionary (`docs/dictionary.md` rules out automatic switching per language), the orientation, the reading
    light and Dark Mode in a profile.
  - Editing profiles on the web pages.
  - XTC books, which have no such settings.
  - Telling technical books from others in the Library, or by their content.
  - Code block styling for EPUBs. It stays tied to Markdown (`Section::BuildParams::codeStyle`).
- **Anti-goals**
  - A book that looks different after the update although nobody made a profile.
  - A Chinese book that loses its characters because its profile names a Latin font.
  - Permanent RAM for profiles on the C3 boards while no book is open.

## Approaches

- **A. Linked profiles. Picked (user, 2026-12-25).** The book stores which profile it uses, and the values are looked up
  when it opens. Changing "Chinese" changes all its books. It needs the reader's override code tidied first (step 1).
- **B. Templates.** Picking a profile copies its values into the book. This is the smallest change, but a later change
  to the profile does not reach the books already set up.
- **C. Settings per language, without names.** Nothing to manage, but horizontal and vertical Chinese could not differ,
  nor could a technical document in the same language.

## How a value is found

For each of the values in `BookReaderOverrides` (17 numbers and the card font's name), the first that is set counts:

1. the book's own value (`overrides.bin`),
2. the value in the book's profile,
3. the global setting.

Steps 2 and 3 together are the **base**. It takes the place of the global setting, not of the book's own value. This
decides three things:

- **Fonts.** `chooseEpubFonts()` (`src/main.cpp`) leaves out the Noto font for the book's language when the book has a
  font of its own (`ownFont`), and `resolveReaderFont()` puts a book's own font before Publisher Fonts. A profile's font
  must behave like the global font in both places. Then a Chinese `.md` under a "Technical" profile with a Latin font
  still gets its Chinese font. It also means that Publisher Fonts, where they are on, come before a profile's font. So
  whenever a font is written into a profile, Publisher Fonts is written as Off with it, as `storeReaderLayout()` does
  for the global settings.
- **A missing font.** A profile's card font that is no longer on the card (`SdCardFontSystem::hasFamily`) counts as not
  set, and the global font is used.
- **"Default" in the reader menu.** It names the base value there, where it names the global setting now. Quick
  Overrides shows a plain "Default" and stays as it is.

The reader keeps two structs: the book's own values, which are the only ones saved to the book, and the profile's. The
global setting behind them is read when it is asked for, so that a change over the web or the serial port under an open
book works as it does now. Every read of a global value for the open book goes to the base instead.
`EpubReaderActivity.cpp` has 67 such reads and `EpubReaderMenuActivity.cpp` 18. Those in `SdCardFontSystem.cpp` (16),
`DictHtmlPages.cpp` (5) and `main.cpp` (5) have to be sorted one by one: what is drawn for the open book takes the
base, the rest keeps the setting.

Four places read a book's settings through `RecentBooksStore::readerOverrides()`: `chooseEpubFonts()`,
`bookFontsPendingForPath()`, `EpubReaderActivity::onEnter()` and `drawCurrentPageToBuffer()` (the sleep screen's page).
All four must resolve the profile in the same way. If one does not, the sleep page lays the chapter out a second time.

The section header already records the resolved values, so `SECTION_FILE_VERSION` stays as it is. A chapter keeps its
five newest layouts (`evictOldVariants`), so going back to a profile used shortly before usually finds them.

## What is stored

**In the book.** One more field at the end of `BookReaderOverrides::Field`, `Profile`:

| Value | Meaning |
|---|---|
| -1 (or no file) | nothing picked: the default for the file type and language, if there is one, else the global settings |
| 0 | "None" picked: the global settings, whatever defaults exist |
| 1 to 126 | the profile with that id |

`overrides.bin` keeps its format version, because fields are append-only and older firmware skips the ones it does not
know. Older firmware that saves the book's settings again drops the choice. An id that no longer exists counts as -1.

**The profiles.** `/.crosspoint/profiles.bin`, at most 8 (as `OpdsServerStore::MAX_SERVERS`). It has a header (magic,
version, next id, count) and one length-prefixed record per profile: id, name (up to 32 bytes), file type, language
tag, a flag for right-to-left books, and the values in the bytes of `overrides.bin`. The encoder and decoder move out
of `BookReaderOverridesFile` so that both files share them, with their range checks and size numbering. The file stays
under 2 KB, is replaced whole through `FileReplace`, and is read back from its `.old` copy as `overrides.bin` is.

The file is read when a book opens and when a profile screen opens. Only the open book's profile stays in RAM, with the
reader. Ids count up and are not used again until 126 is reached, so a new profile does not inherit a deleted one's
books.

## Which profile a book uses

1. The one picked for the book, or "None".
2. A profile set as default for this file type **and** this language.
3. A profile set as default for this file type.
4. A profile set as default for this language.
5. None: the global settings.

- **File type** is any, EPUB, TXT or Markdown, from the extension (`Epub::formatOf()`), so it is known before the file
  is opened.
- **Language** compares the main part of the tag: "zh" takes "zh-Hant-TW".
- **Right-to-left books.** Languages that can be set vertically (`TypographyProfile::verticalAllowed`) are offered
  twice: "Chinese" and "Chinese, right to left". The second takes only books whose spine says
  `page-progression-direction` rtl, and beats the first for those. The real writing mode is known only once a chapter
  is laid out, so a vertical book without that mark needs its profile picked by hand.
- **One profile per condition.** Setting a default that another profile has takes it over from that profile.
- No defaults exist until someone sets one, and no profiles are supplied.

**When the fonts are loaded.** `ReaderActivity::onEnter()` loads the fonts before the book itself, from what `book.bin`
says. A wrong choice there is put right after `load()`, but on the X3 and X4 it copies a font into flash for nothing,
which takes seconds. So for a language default:

- **First open:** the language is known only once the book is indexed. While it is pending and a language default could
  apply to the book, its settings say so (`BookReaderSettings::profileAwaitsLanguage`): `chooseEpubFonts()` loads no
  font yet, and `ReaderActivity::loadEpub()` does not skip the style sheet, which the profile may ask for.
- **First open, Publisher Fonts:** `bookFontsPendingForPath()` is asked before the book is loaded, and again once the
  language is known, while the framebuffer is still lent, in case the profile turns Publisher Fonts on.
- **Later opens:** `BookMetadataCache::readLanguage()` reads on from the language to the page direction, five fields
  later, for the right-to-left defaults.
- **A metadata sidecar** can change the language, and `book.bin` does not know it (`Epub::applyMetadataSidecar()`). When
  a language default could apply, a book that has a sidecar waits for `load()`, as a first open does
  (`setReaderLanguageBeforeLoad()`).
- **The sleep screen's page** learns the language in the same two steps, so it is read with the reader's settings and
  finds the chapter as the reader laid it out.
- **Titles on Home and in the Library** use what `book.bin` says. With a sidecar that names another language, they may
  be drawn in another profile's font than the book.

## What the reader sees

**Picking.** A "Profile" row at the top of the reader menu's Settings tab and of Quick Overrides. It offers Automatic
(with the name it resolves to, once defaults exist), None and the profiles. A new button action, "Next profile", goes
round None and the profiles and shows the name (`ToggleNotice`). The book is laid out again as after any change of a
setting (`relayoutWithChangedSettings()`).

**What picking does to the book's own values (user, 2026-12-25).** They come before the profile, so left alone they
would hide it. Picking a profile, in the menu or with the button, drops the ones the profile itself sets and keeps the
rest: a book with its images switched off keeps them off under a profile that says nothing about images. "None" and
"Automatic" drop nothing. The font is one value here: a profile that sets a font drops the book's built-in family, its
card font and its Publisher Fonts choice together. Dropping all of the book's values was the alternative; one press of
the button would have deleted settings the profile has no part in.

**Changing.** On the reader bars' Layout sheet the "This book only" cell becomes "Applies to":

```
+-----------------------+-----------------------+
| Font                  | Applies to            |
| Noto Serif CJK        | Chinese               |   This book -> All books -> Chinese
+-----------------------+-----------------------+
```

- **This book:** the values on show become the book's own, and it keeps its profile underneath. The font is left out
  where a Noto font stands in for it because of the book's language (`SdCardFontSystem::languageFamily()`): as the
  book's own font it would switch that off. Today's "This book only" does pin it, so this corrects that case too.
- **All books:** as "This book only: off" today. The book also leaves its profile, or the global values would not show.
- **The profile's name:** the book drops its own layout values, uses the profile and shows its values.

The order matters, because each press is applied at once. "This book" always comes after the profile, so it starts from
the profile's values and not from the global ones. The sheet remembers the profile until the bars close, so that going
round brings it back. Without a profile the cell has two values, as now. It starts on what the book uses: its own
values, else its profile, else the global settings.

**Only what was pressed goes into a profile.** For the global settings and for the book the sheet stores all nine of its
values. For a profile it stores the one that was changed. Otherwise the first press would fix every value, so that later
changes of the global settings no longer reach the profile's books, and it would turn Publisher Fonts "Body text" or
"Accents" into "All text", which the sheet shows alike. A font that waits for the bars to close (X3, X4) is stored when
they do.

The profile is written before the page is laid out, as `overrides.bin` is. It cannot wait until the page is up, as the
global settings do (`settingsSaveOwed_`), because the font code reads it from the card.

**Saving.** "Save to profile" in the reader menu's Settings tab lists "New profile" and the existing ones. It stores
the values the book is read with now, except those that only follow the global settings. A font brings Publisher Fonts
Off with it, or the book would change its font by being saved. The book then uses that profile and has no values of its
own. A new profile asks for its name on the keyboard. This is also how a profile gets the values the Layout sheet does
not have, such as Vertical Text, Images or Bionic Reading: change them for the book, then save to the profile.
Replacing an existing profile asks first (`ConfirmationActivity`).

**Managing.** Settings > Reader > "Reading profiles" lists them, after the pattern of `OpdsServerListActivity`. A
profile opens a page with Rename, Default for file type, Default for language, and Delete, which asks first. With no
profiles, one line says how to make one.

**Unchanged.** The size keys, the pinch, the Bionic Reading action and the rows of the reader menu and Quick Overrides
go on changing this book only. The reader menu's Text Darkness row goes on changing the global setting.

## Steps

One pull request each, against master, each after the one before has merged. #300 touches the same files.

1. **Refactor, no change in behaviour.** The reader's 18 `book*Override` members (212 references), the parameter lists
   of `QuickOverridesActivity`, `EpubReaderMenuActivity` and `applyBookReaderOverrides()`, and the matching
   `MenuResult` fields become `BookReaderOverrides`. Separate from it, in a second commit: the base, from the settings
   alone.
2. **Storage and lookup.** The shared encoder, `profiles.bin`, the `Profile` field, the resolver, used in all four
   places. Nothing to see yet.
3. **Screens.** (a) Pick, "Next profile", save and manage. (b) "Applies to" on the Layout sheet.
4. **Default for a file type.**
5. **Default for a language**, right-to-left books included.

Steps 3 to 5 bring their strings, the user guide (`reading.md`, `settings.md`) and `docs/file-formats.md`, and remove
"Text settings per script" from `docs/future_work/cjk.md`.

## Checks

- **Host tests:** the existing override suites pass unchanged after step 1. New: both files written and read back, cut
  short, from an older and a newer firmware; the order of the three levels for every field; the profile font as the
  global font; the order of the defaults, with every pair of conditions; what a round of "Applies to" and a single
  press leave in the book and in the profile; saving a book with its own font while Publisher Fonts are on; the Layout
  sheet with a long profile name at every board's size (`test/reader_bars_layout`).
- **Device:** step 1 on one reader, against master, with a book that has its own settings. From step 2 on the X3, the
  board with the least memory: a first open with a language default, the sleep page after a change of profile without a
  second layout, and the heap while the book opens. The Murphy for the small screen.
- **Size:** RAM and flash against master for each step, from the CI build. The X3/X4 build has about 245 KB of its app
  slot left (6,302,085 of 6,553,600 bytes, CI, 2026-12-25).
- **Serial test API:** the reader's `STATE` names the profile, and the Layout sheet's `own=` field keeps its meaning
  beside a new `scope=`.

## Calls made here, not by the user

- At most 8 profiles, names up to 32 bytes, a binary file.
- The right-to-left variant of a language as its own default, in step 5.
- "Save to profile" can replace an existing profile, after a question.
- "Applies to" goes round in the order This book, All books, the profile.
- The Layout sheet writes only the pressed value into a profile, and does not pin a font that a Noto font stands in for.
- A book with a metadata sidecar loads its fonts after the book, once language defaults are in use.

## Left to the builder

The names of types and functions, the byte layout of the records, the wording of the strings, the look of the two lists,
and how the languages on offer are named and listed.
