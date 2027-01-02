# File Formats

What the firmware keeps on the SD card: where each file lives, what writes it, and the version that
decides whether an old copy is still read. The sections after the overview give the layout of the
binary files worth reading on a card or when debugging a cache.

Binary files are little-endian unless noted. `String` is a `u32` byte length followed by the UTF-8
bytes (`serialization::writeString` in `lib/Serialization/Serialization.h`). `Storage.writeFile`
replaces a file whole (it writes `<path>.tmp` and renames it over the old one); `openFileForWrite`
truncates the file in place.

## Overview

### `/.crosspoint/`

| File | Written by | Version | Contents |
|---|---|---|---|
| `settings.json` | `JsonSettingsIO::saveSettings` | `fontSizeOrderV`: `CrossPointSettings::FONT_SIZE_ORDER_VERSION` (2); `gestureDefaultsV`: `GESTURE_DEFAULTS_VERSION` (3); `buttonActionsV`: `BUTTON_ACTIONS_VERSION` (6) | The settings. From `fontSizeOrderV` 2, `fontSize` is a point size; an older file is converted as it loads and saved again. From `buttonActionsV` 6 the button and gesture actions (`btnShort*`, `btnDouble*`, `btnLong*`, `gest*`) are names (`src/ButtonActionNames.h`, such as `"pageForward"`), not numbers; an older file's numbers are read in its version's numbering and saved again as names. Older firmware reads a name as the row's default |
| `profiles.bin` | `ReadingProfiles` (`src/ReadingProfiles.h`) | `kFormatVersion` (1) in `src/ReadingProfiles.cpp` | The reading profiles, at most 8 named sets of reading settings: `RP`, `u8` version, `u8` next id, `u8` count, then per profile a `u16` length (little-endian) and that many bytes: `u8` id (1 to 126), `u8` default file type (0 any, 1 EPUB, 2 TXT, 3 Markdown), `u8` right-to-left flag, `u8` length and the default language, `u8` length and the name (at most 32 bytes), then the settings as in `overrides.bin` from its font-size numbering on. A reader skips what a later one appends to a record, and takes a file type it does not know as no default. That is for a damaged byte: at its next change the reader writes the file back without what it did not know, so a firmware that adds a file type, a condition of a default or ids above 126 must raise the version, and an older one leaves the file alone. A profile with a file type, a language (the main part of a tag in lower case, `zh`) or both is the default for the books that match all of it and have picked none; with the flag, which needs a language, only those whose spine runs right to left. `ReadingProfiles::defaultFor()` has the order when several match. Setting a default takes the same file type, language and direction away from any other profile. Ids count up so that a removed one is not reused; past 126 a free one is taken. Replaced whole through `FileReplace`; a left-over `profiles.bin.old` is read when the file is missing. A file of another version, over 4096 bytes, of more than 8 profiles, or that could not be read lists no profiles and is never written over; an empty or damaged one is replaced at the next change |
| `home.json` | `CrossPointWebServer` (`POST /api/home-layout`) | none | Custom Home screen widget layout, validated by the device's layout parser before saving whole |
| `state.json` | `JsonSettingsIO::saveState` | none | The open book, the sleep image, a pending KOReader sync or bookmark jump, the pack offers declined (`hyphenationOffersDeclined`, two-letter keys back to back: a hyphenation pack's language in lower case, `de`; a CJK interface pack's UI language in upper case, `ZH`; a UI language pack's capitalised, `De`), the Library tab last left (`libraryTab`) and the views of its lists (`recentBooksView`, `addedBooksView`, `authorsView`; an old `recentBooksGridView` is read to migrate) |
| `state-copy.json` | `JsonSettingsIO::saveState` | as `state.json` | A copy of `state.json`, written before it at every save but a wake's (those come before the book opens); read only when `state.json` is there but empty or not JSON (a save cut short) |
| `recent-books.bin` | `RecentBooksStore` (`RecentBooksFile`) | header version 1 | The books lately opened, at most 100 (not the `recent.bin` of CrossPoint's binary settings, long gone, which a card may still carry and nothing reads): a 512 B header (`RCNT`, version, slot count, slot size), a table of 100 x 8 B entries (FNV-1a hash of the book's path, 0 when free; the sequence it was last opened in, the highest the newest) and a 1 KB slot per book (record version, metadata stamp, the lengths and bytes of path, title, author, series and cover path, CRC-32), entry i describing slot i. Written in place: a reopened book its entry, a removal its entry, a new book its slot and then its entry. A row counts when its slot's CRC holds; a path that no longer hashes to its entry puts the entry right. Grows a slot at a time |
| `recent.json` | (older firmware) | `fontSizeOrderV` (2) | The list before `recent-books.bin`, at most 10 books, with each book's own settings before `overrides.bin`. Read once into `recent-books.bin` (its rows' settings into their books' `overrides.bin`), then deleted |
| `wifi.json`, `opds.json`, `koreader.json` | `JsonSettingsIO::saveWifi`, `saveOpds`, `saveKOReader` | none | Credentials, obfuscated with the key of the reader that saved them, which `wifi.json` names in `lastKnownMacAddress` and the other two in `keyId`, so a card moved to another reader still decodes; `wifi.json` also keeps `arrivedFrom`, the reader it was re-keyed from when the card moved. A file without `keyId` (older firmware) gets one the first time it loads if its passwords decode to plausible text with this reader's key and `wifi.json` does not say the card came from another reader; otherwise it is left as it is, and no later save records a `keyId` until those passwords are entered again. The web file endpoints refuse them (`lib/FsHelpers/ProtectedPaths.h`) |
| `lcp.json` | `LcpStore` (`src/LcpStore.h`) | `v` = 1 | Library loans (Readium LCP): the reader's enrolment with the LCP service (`deviceId`, and the `publicKey` it was given for; the private key is not stored but remade from the device secret), and per library (`providers`) the key the last working passphrase made, obfuscated as the credentials above are, with `keyId`. The web file endpoints refuse it (`lib/FsHelpers/ProtectedPaths.h`) |
| `weather_settings.json`, `weather_cache.json` | `WeatherSettingsStore`, `WeatherClient::saveCache` | cache: `layout=2` in `requestSignature` | Weather settings, the location in millionths of a degree (`latitudeE6`, `longitudeE6`) and as the decimal `latitude` and `longitude` that older firmware reads (a file with only those is read as that firmware held them); and the last forecast, its numbers in `lib/Weather/WeatherUnits.h`'s integer units (dropped when its `requestSignature`, which names the layout, no longer matches the settings) |
| `autosync.json` | `AutoSyncState::saveToFile` | none | KOReader auto-sync state |
| `language.bin` | `I18n::saveSettings` | `SETTINGS_VERSION` (2) | `u8` version, then the UI language's code; version 1 (an enum index) is migrated. See [i18n.md](i18n.md) |
| `global_bookmarks.bin` | `GlobalBookmarkIndex::writeNew` | `FILE_VERSION` (1) | Every book's bookmarks, updated as a book closes; its own `bookmarks.bin` is saved while it is read. A page from 64512 up is none: the chapter is not laid out yet. Books with more than 1,000 bookmarks stand behind all others: older firmware takes such an entry for damage, shows the books before it and writes no others at its next save |
| `bookmarks-due.bin` | `GlobalBookmarkIndex::noteChange` | `NOTE_VERSION` (1) | There while a book with changed bookmarks is open: `u8` version, then what `global_bookmarks.bin` says of a book, with a bookmark count of 0. Found after a start, the book was not closed: `global_bookmarks.bin` takes its bookmarks from its `bookmarks.bin`, and the note goes |
| `reading-stats.bin` | `ReadingStatsStore` | `ReadingStatsSlotFile::kVersion` (1) | Reading history in fixed slots, magic `RSTB`: [design/reading-stats-slot-file.md](design/reading-stats-slot-file.md). A `reading-stats.json` from older firmware is imported once and renamed `reading-stats.json.imported` |
| `ble-remotes.bin` | `BleRadio` (`src/BleRemoteKeyFile.h`) | `kVersion` (1) | The keys taught to each Bluetooth remote, by its address: `BRK`, version, a record count (at most 8; when full the oldest goes), then per record the address (17 bytes), a byte that is 1 for a remote known to report presses and never a release (0 in files up to 2.58, whose firmware does not find a record with a 1), and per slot (`BleRemoteKeys::Slot`'s order: Page Forward, Page Back, each held, Confirm, Back) the raw code in 3 bytes little-endian and the key the SDK read. A record with nothing taught and no 1 is dropped, the file with its last record. Of two records with one address the last counts. Read when a remote links; replaced whole through `FileReplace`. Another version reads as none |
| `bootdiag.bin` | `BootDiagnostics` | `kRingVersion` (2) in `src/BootDiagRing.h` | A ring of the last 16 sleep and wake events, magic `WBD1` |
| `sleep_frame.bin` | `saveSleepFrameBuffer`, `saveWakePage` (`src/main.cpp`) | none | The page the wake paints while the book opens: Quick Resume's frame, or the reader page under another sleep screen, which carries one byte more, the `GfxRenderer::Orientation` it was drawn in; deleted once read |
| `sleep_drive.bin` | `SleepPictureDrive` (BOOX Picco) | `kStateVersion` (1) in the SDK's `Ssd2677Driver.cpp` | What the last 16-level sleep picture owes the panel: `G16S`, version, panel width and height, the return passes' codes per level, the picture's levels at 4 bpp; 192,058 bytes. Handed to the driver and deleted before the next such picture; another size, panel or version is dropped |
| `content-changed` | `HalStorage` | none | Empty marker: [below](#content-changed) |
| `renaming` | `FileReplace::noteAside` | none | Three lines while a file of the user's stands under another name for a moment: that name, its own path, and the new file that is to take its place (empty when there is none). Written by `FileRespell::respell` (a file or folder gets the same name in another letter case, which takes two renames; it waits as `<new path>.renaming`) and by `FileReplace::replaceKeeping` (the File Manager puts a changed book in place; the old one waits as, and then stays, `<path>.bak`). After a cut between the two renames, or when the card took neither name, `FileReplace::recoverCutRename()` gives the file its own name back at the next boot or before the next such rename, removes the new file, and then the note. After a card error the note stays, and a rename made meanwhile has none. Web, WebDAV and plugin requests are refused it (`lib/FsHelpers/ProtectedPaths.h`) |
| `plugin-hosts.json` | `PluginReach::saveApprovals` | none | Per-plugin user-approved external hosts (`{"<plugin>": ["host", ...]}`), kept outside plugin folders so updates preserve approvals; protected from web file endpoints (`lib/FsHelpers/ProtectedPaths.h`) |
| `plugins/` | Web UI (`POST /api/plugin-fs`) or copied by hand | none | Canonical folder for installed plugins (`/plugins` and `/.plugins` are also scanned, `src/util/PluginLocations.h`), plus each plugin's `wanted-hosts` file |
| `web/` | `WebAssets` (`POST /api/web/install`, staged via `web.new/` and `web-download.bin`) | `web_bundle::PAGES_ID` / `WEB_API_VERSION` | Unpacked gzip-compressed web interface assets verified against the build's SHA-256 bundle hash |
| `flash-area.img` | `FlashArea` (`CardImageFile`) | mirrors `spiffs` partition | Card-backed PSRAM flash-area image on PSRAM boards without a usable `spiffs` partition, synced on planned restart and before deep sleep |
| `library/library.bin` | `LibraryPublish` | `library::VERSION` (3) | The Library's book index: [below](#librarybin) |
| `fileindex/<hash>.idx` | `FileIndex` | `INDEX_VERSION` (2) | A large folder's sorted listing, magic `CPFI`, one per folder and view; `<hash>` is FNV-1a 64 of the folder's path, with the view's filter id (`FileBrowserModel::indexFilter()`) folded in for every view but Books |
| `fileindex/runs.a`, `fileindex/runs.b` | `FileIndex` | none (scratch) | Sorted runs of a folder's sort keys while its `.idx` is built: one run when the heap holds every key, else runs merged pass by pass |
| `fileindex/ties.a`, `fileindex/ties.b` | `FileIndex` | none (scratch) | Temporary external-sort tie-breaking run files written while building a folder's `.idx` |
| `search_0/*.row` | `FoundRows` (`FileBrowserModel`) | none (scratch) | The matches of a **Search** in a folder, a `u32` row number each, once there are more than 64. One file per kind of browser (`library`, `files`, `firmware`, `folders`), removed as the search ends. `titled.row`, while such a search runs: a hash of the filename of each book found by its title |
| `search_0/*.pth`, `search_0/*.idx` | `FoundPaths` (`FileBrowserModel`) | none (scratch) | The matches of a **Search all folders**: per path its `u16` length and that of its note, the path below the folder searched, and the note (title and author, for a book found by those); and where each starts, a `u32` each, once there are more than 64. Those the book index finds are in `titled.pth` and `titled.idx` |
| `fonts/<Family>/<Family>_<size>.cpfont` | Font Manager, web upload | `CPFONT_VERSION` (4) in `lib/EpdFont/SdCardFont.cpp` | SD fonts; one of another version is refused. Downloads are staged in `<Family>__staging/` and swapped in. See [contributing/font-cache-structures.md](contributing/font-cache-structures.md) |
| `font_names.bin` | `FontFamilyNames` (`SdCardFontRegistry`) | none | The names of the card's font families in alphabetical order, once they no longer fit in memory: [below](#font_namesbin) |
| `hyphenation/hyph-<code>.cphyph` | Font Manager | `hyphpack::kVersion` (1) | One language's hyphenation pack, magic `CPHY`: [below](#hyphenation-packs-cphy-and-the-store-whhs). The same file in CrossInk's `/.crossink/hyphenation/` is read when this folder lacks it |
| `lang/<code>.cplang` | Font Manager, web font page, copied by hand, or the conversion of a 2.40 or 2.41RC slot | `langpack::FORMAT_VERSION` (1) | One UI language's strings, magic `CPLG`, `<code>` the language's code in lower case (`de`). Strings by the FNV-1a of their key's name, so one file serves every firmware from 2.41 on. See [i18n.md](i18n.md#how-the-strings-reach-the-screen) |
| `lang/strings.bin` | `langcard::CardStrings` (`CardStringsFile`) | `langcard::FORMAT_VERSION` (1) | Unpacked active UI language strings for card mode (when flash has no room for the language slot), magic `CPLS`, read on demand into a 1 KB-chunk arena |
| `fontprev/*.fpv` | `FontPreviewCache::store` | `FORMAT_VERSION` (2) | Rendered font previews, magic `CPFP` |
| `opds_<hash>_disc.bin` | `OpdsRootPage::keep` (`src/util/OpdsEntryList.h`) | `kVersion` (3) in `src/util/OpdsEntryList.cpp` | An OPDS server's root page: its entries, where each starts, and the search template; `<hash>` is FNV-1a of the server's URL. The same file as `opds_0/page.dat`, copied whole. Kept only for a root without books. Earlier firmware kept its folders alone, in `opds_<hash>_disc.json`: that one goes when the new one is written |
| `opds_0/page.dat`, `opds_0/back.dat`, `opds_0/cover.*` | `OpdsEntryList`, `OpdsWayBack`, `OpdsBookBrowserActivity` (`src/util/OpdsScratch.h`) | none (scratch) | The entries of the OPDS page on screen (layout in `src/util/OpdsEntryList.cpp`; `page.idx` beside it while the page arrives), the addresses of the pages before it (`src/util/OpdsWayBack.h`) and the cover being shown. Removed when the browser closes, and when it opens (a power cut or a crash leaves them). Up to 2.60 they lay at the card's root as `/.tmp_opds_*`, where each write had the Library indexed again; the first catalog opened removes those |
| `epub_<hash>/`, `xtc_<hash>/`, `txt_<hash>/` | | | One per book: next table |

The JSON files above but `state.json` (`settings.json`, the four credential stores including `lcp.json`, `autosync.json`, both weather
files) go through `JsonFile::save()` (`lib/Serialization/JsonFile.h`): written whole or not
at all. A document that ran out of memory as it was built, or a text shorter than `measureJson()` says (ArduinoJson's
String writer stops appending, without an error, when the String cannot grow), is refused and logged, and the file on
the card stays as it was. The old file waits as `<file>.bak` while the new one moves in, so a save cut short between
the two leaves that alone. At a boot that follows neither a sleep nor a planned restart (the sleep log in
`bootdiag.bin` tells), `JsonFile::recoverCutSaves()` puts every such `.json.bak` of `/.crosspoint` back before anything
is loaded, and removes one whose file is there.

A file that is there and cannot be read (`JsonFile::load()`: a card error, or no memory for it) is not taken for a
missing one. A save of its store is refused while the file can be read again or cannot be looked for, and the next start
loads it. One whose content still cannot be read at the save, twice, goes to `<file>.unread` (later ones to `.unread2`
and `.unread3`; a fourth is removed), and a new file is written; so does one over 50,000 bytes, longer than any the
firmware saves this way. A file that is read whole but holds no JSON is started anew. `lcp.json` and `plugin-hosts.json`, which no store holds in RAM, are asked the same way before each change
(`JsonFile::readToChange()`).

`state.json` is streamed to its file and checked against `measureJson()` the same way.
It is rewritten in place, as `FileReplace` would have to create names in a `/.crosspoint` that holds a folder per
book (each a scan of the whole folder), so a save writes `state-copy.json` first: a save cut short leaves one of the
two whole, and a `state.json` that is there but cannot be read is loaded from the copy. A wake's saves skip the copy
(they come before the book opens); one of them cut short loads the copy of the last sleep, which resumes into the
book once more.

The firmware's other files that are replaced whole (`overrides.bin`, both bookmark files, `ble-remotes.bin`,
`profiles.bin`, `plugin-hosts.json`, `home.json`, `wanted-hosts`, a plugin's outbox, `lang/strings.bin`, a book's `.key`,
`/sleep/weather.bmp`) go through `FileReplace::replaceOwn()`: the old file waits as `<file>.old`, and one a cut save left
goes back, or goes away beside its file, before the next save. `FileReplace::replace()`, for the files the user names,
refuses over a `.old` instead, which may be theirs. The loaders of settings (`overrides.bin`, the bookmarks,
`ble-remotes.bin`, `profiles.bin`, `plugin-hosts.json`, `home.json`) also look for it when the file is missing.

A store that starts its file anew when there is none must not take a card error for that: `Storage.exists()` is false for
both, `Storage.lookUp()` tells them apart. `overrides.bin`, `recent-books.bin`, the bookmarks and `ble-remotes.bin` go by
it: what could not be read is not written over. The reader puts each change to a book's own settings into what `overrides.bin`
holds, value by value (`RecentBooksStore::setReaderOverrides()`), and has those of a book it opened without them from then
on.

### Per book

`<hash>` is `std::hash` of the book's path, so a book moved or renamed gets a new directory (the
`Epub`, `Xtc` and `Txt` constructors; `ReaderActivity::bookCacheDir`). TXT and Markdown books share
`txt_`. Settings → System → Clear Reading Cache (`ClearCacheActivity`, which also removes
`fontprev/` and `aside_0/`) and a book's Delete Book Cache clear them through `BookCache` (`lib/FsHelpers/`):
**Keep** leaves the reading state, `progress.bin`, `linkstack.bin`, `bookmarks.bin`, `kosync_push.bin`,
`koreader_syncmethod.txt`, `overrides.bin`, an old `index.bin` and what was set aside of them because it could not be
read (`.unread`, `.unread2`, `.unread3`; `BookCache::isReadingState`), and removes the rest;
**Reset** removes the directory whole. A book renamed to a name that is no book's, or another kind of book's, leaves a
directory cleared with **Keep** behind (`BookRelocation::bookMoved()`). The next book that gets the old name brings its
own directory if it was ever opened. One that was not opens at the place that waits there, even if it is another book.

A clear somebody waits for (an upload or a removal on the USB Transfer screen) moves the directory, or the folders in
it, to `aside_0/` instead of deleting them (`BookCache::Removal::SetAside`): a rename, whatever their size. The screen
deletes what is there while the computer is quiet. What a restart leaves goes in the next session or with Clear Reading
Cache; nothing reads it.

A protected book's directory (Adobe or LCP, `lib/BookProtection/`) is enciphered: [below](#enciphered-cache-folders-cipherbin).
Every file in it has the format given here, behind a 512-byte header, and enciphered on the card.

| File | Formats | Version | Contents |
|---|---|---|---|
| `cipher.bin` | EPUB | `WCF1` | Only in a protected book's directory, which it marks enciphered: [below](#enciphered-cache-folders-cipherbin) |
| `protect.bin` | EPUB | in its header | A protected book's manifest: which archive entries are encrypted, and how (`lib/BookProtection/ProtectionManifest.cpp`). Version 2. Version 1 is taken for missing: one that says the book is plain could also stand for a card error, and one of a protected book lacks the entries whose names differ from those in `encryption.xml` in case, slashes or escapes (Home and the Library still read a cover with that one) |
| `progress.bin` | all | none (told apart by length) | Where the book was left: [below](#progressbin) |
| `bookmarks.bin` | all | 4, and for more than 1,000 bookmarks `bookmark_file::kStarsVersion` (5) | `u8` version, `u16` count, then per bookmark `u16` spine, `u16` page, `u16` name length, the name, and what finds an EPUB page's text again after a relayout (`StarAnchor`): `u32` layout (`Section::layoutFingerprint()` of the layout the page was counted in; 0 = not known: a bookmark from older firmware, which the reader anchors when its chapter is first shown complete, its page taken as counted in that layout; 1 = a bookmark of the old TXT reader, whose text is known and whose page is not until its chapter is laid out: its `u16` page is then a number from 64512 up (`Bookmark::kFirstUnlaid`) that only tells it from the chapter's others; 2.60.0-rc.1 counted those from 0, and the next open renumbers them), `u16` that layout's page count for the chapter, `u16` XPath length, the KOReader XPath of the page's first text (at most 512 bytes; longer is written as none), `u8` the section format the offset was counted under (`Section::formatVersion()`; 0 = none) and `u32` the visible-text offset of that text in the chapter. The offset finds the text with no parse while that format stands; the XPath is what the text is, resolved again under another format, where the offset serves only a bookmark without an XPath. A page with nothing but pictures starts at the offset of the text after it, so blocks can follow the last bookmark, each `u8` kind (never 0) and `u16` length in bytes, by which one of an unknown kind is passed over. The only kind, 1, is there when any bookmark says it, with 6 bytes per such bookmark: `u16` its place in the list, `u16` which of the pages before that text it is (0 the first, 0xFFFE none: it is on the page with the text) and `u16` how many there were (0 = not known). A bookmark not listed (from before 2.60) keeps its page while that still starts at the offset. Firmware before 2.60 does not look past the last bookmark and saves the file without this; a higher version it would read as no bookmarks. So version 5, which has the same layout as 4, is written only for more than 1,000 bookmarks: a count that firmware up to 2.60.0-rc.2 takes for damage anyway, and writes over at the next bookmark. As many as the count can say (65,535) are kept. Versions 3 (no offset; it never left test devices), 2 (no anchor) and 1 (no names either) still read. Each change writes the file anew from the old one, bookmark by bookmark (`BookmarkStore::change`), and replaces it whole through `FileReplace`. While that runs, `bookmarks.bin.pictures` takes what goes behind the last bookmark, when that is more than 128 entries; one a power cut left is written over by the next. The anchors stay out of `global_bookmarks.bin`. Of a file that is damaged, what stands before the damage counts: the book's next idle moment writes it anew with those, and a copy of the damaged one is kept as `bookmarks.bin.unread` (then `.unread2` and `.unread3`; with all three there, none). The screen says "Some bookmarks could not be read". Without room for the copy the damaged file stays as it is |
| `overrides.bin` | EPUB, TXT, Markdown | `kFormatVersion` (1) in `src/BookReaderOverrides.cpp` | The settings chosen for this book alone (`BookReaderOverridesFile`): `BO`, `u8` format version, `u8` font-size numbering (`FONT_SIZE_ORDER_VERSION`), `u8` line-spacing numbering (`LINE_SPACING_ORDER_VERSION`), `u8` count, then `count` `i8` values in `BookReaderOverrides::Field` order (-1 follows the global setting), `u8` length and the SD font family's name. The 18th value, `Field::Profile`, is the reading profile picked for the book: -1 nothing picked (the profile that is the default for the book, if there is one), 0 "None", 1 to 126 the profile's id; an id no profile has counts as -1. The 19th, `Field::FontWeight`, is a `CrossPointSettings::FONT_WEIGHT` step; the 20th and 21st, `Field::WordSpacing` and `Field::CharacterSpacing`, are steps of `lib/Epub/Epub/TextSpacing.h`. Fields are only appended: a reader takes the ones it knows. No file while the book follows every setting and has picked no profile ("None" keeps it). Replaced whole through `FileReplace`; a left-over `overrides.bin.old` is read when the file is missing |
| `details.bin` | all | `BookDetailsCache` `VERSION` (3) | What the Library's lists show: [below](#detailsbin) |
| `thumb_*.bmp` | all | in the name | Cover thumbnails: [below](#cover-thumbnails) |
| `cover.bmp` | all | none | The sleep screen's cover (`cover_crop.bmp` for an EPUB's cropped one) |
| `.cover.bmp.t<n>.rows`, `.cover.bmp.t0m.rows` | all | `BRC` and a version byte (`1`) | The sleep cover's 2-bit rows as `Bitmap::readNextRow()` makes them, one file per tone mapping `<n>` and one for the 1-bit filters' black-and-white rows (`.cover_crop.bmp.t<n>.rows` beside the cropped one): [below](#sleep-picture-row-caches-rows) |
| `book.bin` | EPUB, TXT, Markdown | `BOOK_CACHE_VERSION` (24) | Metadata, spine and TOC: [below](#bookbin) |
| `fingerprint.bin`, `toc.retry` | EPUB; TXT and Markdown `fingerprint.bin` only | none | [below](#fingerprintbin-and-tocretry) |
| `pagelist.bin` | EPUB | none | The printed-page list: [below](#pagelistbin) |
| `css_rules.cache`, `css_bg.bin`, `css_fonts.bin` | EPUB | `CSS_CACHE_VERSION` (43), `BACKGROUND_IMAGES_FILE_VERSION` (1) | [below](#css_rulescache-css_bgbin-and-css_fontsbin) |
| `spines/<n>/<spine>_<hash>.bin` | EPUB, TXT, Markdown | `SECTION_FILE_VERSION` | Laid-out pages: [`section.bin`](#sectionbin) |
| `spines/<n>/html_<spine>.bin` | EPUB, TXT, Markdown | none | The spine item's inflated XHTML, banked by its build for the footnote pass and later builds, and by the next item's build for a heading file it carries (below); checked against the inflated size. A TXT's or a Markdown file's is the HTML written from the chapter's bytes, whole when it ends with `</body></html>` |
| `pages.bin` | EPUB, TXT, Markdown | `kFormatVersion` (1) in `SpinePageIndex.cpp`, plus the section version and property hash | Each spine item's page count and size under one render variant (`SpinePageIndex`), to count pages across a chapter split over several files. A carried heading file (below) is 0 pages and 0xFFFFFFFF bytes (`SpinePageIndex::kCarriedBytes`): a file of no pages to this firmware, "not recorded" to older firmware, which reads every 0-page entry so |
| `footnotes.bin` | EPUB | `CACHE_VERSION` (6) | Inline footnote previews: [below](#footnotesbin) |
| `images.bin`, `images.pending` | EPUB | `EpubImageManifest::VERSION` (5) | Image sizes, 12 B per image (FNV-1a 64 of its path in the EPUB, width, height), and the queue of images whose size is still to be read |
| `img_<hash><ext>`, `<image>.1bit.pxc`, `<image>.bw.pxc`, `<image>.bayer.pxc` | EPUB | `PixelCache::PXC_MAGIC` | Images extracted from the book (`<hash>` is FNV-1a 64 of the entry), and their dithered pixel caches: `u16` magic, `u16` width, `u16` height, 2-bit pixels. The B/W pass draws `.1bit.pxc`, the gray passes `.bayer.pxc` over it; the first holds that one's blacks and whites. With Images set to Black & White no gray pass follows, and the B/W pass draws `.bw.pxc` instead, a cache of its own (`OneBitRule`). A GIF's `.1bit.pxc` is `.mono.pxc`: up to 2.60 the old name held its four-level dither |
| `cover.img` | EPUB | none | The cover image's bytes, extracted once (or copied from a cover sidecar). Written as `cover.img.part` and renamed when it is whole |
| `linkstack.bin` | EPUB, TXT, Markdown | `EpubLinkBackStack::kVersion` (2) | The link Back stack: [below](#linkstackbin) |
| `fonts.bin`, `fonts/<style>.ttf`, `fonts/accent<n>/<style>.ttf` | EPUB | `BookFonts::kVersion` (8) | The book's embedded body and accent fonts (Publisher Fonts): [below](#fontsbin) |
| `bodysize.bin` | EPUB, TXT, Markdown | `BodySize::kVersion` (1) | The size of the book's running text, for Normalize Font Size (`lib/Epub/Epub/BodySize.h`): `u8` version, `u8` body size in percent of the reader's size (0: an older firmware's measurement failed), `u8` its failed attempts. Written by the first chapter build with 8,000 characters of running text (`BodySize::kDecideChars`) while the book has none, removed when the CSS is compiled again |
| `kosync_push.bin` | EPUB | `LastPush::kVersion` (2) | Our last KOReader push: [below](#kosync_pushbin) |
| `koreader_docid.txt` | all | none | The KOReader document id, after the file size and fingerprint it was computed for. For a book that is not an EPUB only where a plugin takes `reader.session` |
| `koreader_syncmethod.txt` | EPUB | none | The match method learned for the book |
| `index.bin` | TXT, Markdown | `TXT_VERSION` (2, magic `TXTI`), `MD_VERSION` (12, `MKDI`), `LineIndexHeader.h` | The page offsets of the reader these files had before the EPUB reader took them. The first open finds the old progress and a TXT's old bookmarks by it and removes it (`TxtStateMigration`) |
| `page_<n>.bw1`, `page_<n>.gr2` | XTC | none | Up to four pages' planes, transposed for drawing (`Xtc::kPageCacheMax`) |

Builds also write scratch files that they remove when done: `toc.txt.tmp` (a TXT's or a Markdown file's headings, `TextBook::index`), `spine.bin.tmp`, `toc.bin.tmp` and
`toc.spine.tmp` (each TOC entry's spine item, `s16` in TOC order) (`BookMetadataCache`), `.items.bin` (`ContentOpfParser`), `.tmp.css` and `css_rules.compile.tmp` (the
CSS pass), `spines/<n>/marks_<spine>.tmp` (a section's ids and printed pages), `spines/<n>/preview_<spine>.tmp` (a page laid out
alone for a change on the Layout sheet, `Section::setPagePreview()`), `footnotes.bin.idx`, `images.bin.tmp`, `images.pending.tmp`, and an XTC's `*.t2bit` and `page_preview.*`.

### Elsewhere on the card

| File | Written by | Contents |
|---|---|---|
| `/fonts_families.bin` | Font Manager, web UI | The hosted families, while they are listed or installed: [below](#fonts_familiesbin) |
| `/fonts_manifest.tmp` | Font Manager, Check for updates, web UI | The downloaded font manifest; removed once read |
| `/sleep.bmp` | `BmpViewerActivity` | An image set as the sleep screen. A rendered one goes through `/sleep.bmp.tmp`, the old file kept as `/.sleep.bmp.old` until the swap is done; a power cut can leave it there, and the next sleep puts it back |
| `/sleep/weather.bmp` | `WeatherActivity` | The last fetched forecast as a custom sleep image, the panel's pixels in portrait as `ScreenshotUtil` writes them. Goes through `/sleep/weather.bmp.tmp` and `FileReplace` |
| `.<image>.png.f<filter>.pxc` beside a sleep PNG | `SleepActivity` | The PNG's dithered pixels under one sleep filter: the `.pxc` layout of the book caches above, then a 12-byte stamp of the PNG it was decoded from (`SPS3`, `u32` size, `u16` FAT modify date, `u16` time; `SleepPixelCacheStamp.h`). A cache with no stamp, with another file's, or with an earlier version's is deleted and the PNG decoded again |
| `/sleep/.<image>.t<n>.rows`, `/.sleep/.<image>.t<n>.rows`, `/.sleep.bmp.t<n>.rows` | `SleepActivity` | A BMP sleep picture's 2-bit rows, beside it, for tone mapping `<n>` (`BitmapToneMapping`: 0 none, 1 adaptive, 2 equalize), and `t0m` for the 1-bit filters' black-and-white rows: [below](#sleep-picture-row-caches-rows). Removed when the picture is gone from `/sleep` or `/.sleep` |
| `/crash_report.txt` | `HalSystem::checkPanic` | The last panic, written at the first boot after it: the firmware version, the panic reason, the last log lines and the stack. A watchdog reset writes one only when the panic handler ran first (`PanicReboot::isFromPanic()`). The Library's Books tab and All Files list it; New and Authors, Recent books and the next-book suggestion leave it out (`FirmwareFiles`) |
| `/screenshots/*.bmp` | `ScreenshotUtil` | Screenshots, 1-bit, upright in the orientation the reader was held in |
| `<dictionary>.qidx`, `.sidx` | `Dictionary` | Lookup indexes beside a dictionary's `.idx` and `.syn`, `SIDECAR_VERSION` (2): [dictionary.md](dictionary.md) |

### In flash: the font area

Not on the card: the `spiffs` partition below the language slot holds one of two things, whichever the reader's
fonts need.

| Magic | Written by | Version | Contents |
|---|---|---|---|
| `CPFC` | `FlashFontPartition` | none | A `.cpfont` family copied from the card, mapped in place. See [contributing/font-cache-structures.md](contributing/font-cache-structures.md) |
| `CPTT` | `FlashGlyphStore` | `glyphstore::kFormatVersion` (5) | The TTF glyph store: [below](#the-ttf-glyph-store-cptt) |

On the X3 and X4 the 384 KB below the language slot (`FlashFontPartition::HYPH_RESERVED_BYTES`) are taken from the font
area for the hyphenation store, `WHHS`: [below](#hyphenation-packs-cphy-and-the-store-whhs). The S3 boards keep the
whole area for fonts and read a book's pack into PSRAM. A C3 whose area has no room for the store reads the book's trie
from its pack on the card, a page at a time.

## Enciphered cache folders (`cipher.bin`)

The derived files of a protected book (its extracted chapters, laid-out pages, footnotes, search snippets, pictures
and their pixel caches, and its own fonts) would be the book in the clear beside the encrypted one. Its cache
directory is enciphered instead (`lib/CacheCipher/CacheCipherFile.h`, `lib/BookProtection/CacheAtRest.h`, and the
design record [design/cache-cipher.md](design/cache-cipher.md)):

- `cipher.bin`, the marker: `WCF1`, then a 12-byte random salt. Not enciphered itself. The directory's key is
  lib/CacheCipher's derivation over the salt and `sha256("cache-key:" || the device secret)`, so another reader (or a
  computer) cannot read the files.
- Every other file: a 512-byte header (`WCC1`, a 12-byte random nonce, zeros), then its content XORed with the
  ChaCha20 keystream of (the directory's key, the nonce) at the content's own offset. One sector, so the content
  starts on a sector as a plain file's does and SdFat reads and writes it in runs of whole sectors. A new nonce
  whenever a file is written from empty. The header is not part of the file to the firmware: `HalFile` gives the
  content's size and positions, so every format on this page, its offsets and its patches in place are unchanged. A
  rename keeps the file readable.
- `HalStorage` recognises the directory by its path (`.../epub_<n>/`) and its marker, for whatever opens a file in it:
  the reader, Home, the library, the sleep screen. Without the key (a marker another reader made, a damaged one)
  nothing in it opens, for reading or writing. A file in it without a valid header (copied in, damaged, an older
  layout) is damaged cache: removed when it is opened, and made again like a missing one. An open the heap or the card
  refuses (no memory for the file's cipher, a header read that fails) fails and leaves the file as it is.
- A clear that keeps some of the directory's files (the reading state, the covers: `BookCache::clear`) keeps
  `cipher.bin` with them, since they are enciphered under its salt. With nothing else kept it goes with the directory.
- What hands a file to the outside (the web server's download, the serial transfers) reads it raw
  (`HalStorage::openRaw`), enciphered as on the card. A directory listing's entries are raw handles too: their size
  includes the header.
- A protected book's directory made before (by an older firmware) is emptied on the book's next open or the next look
  at it (Home, the library): the reading state and `protect.bin` are written back enciphered, everything else is made
  again. Freed sectors keep what they held until written over.
- `plain/`, a folder in the directory only while that is done: copies of those files in the clear, and `whole`, an empty
  file that says all of them are there. A power cut can leave it. With `whole` the copies are the reading state, beside a
  marker or not; without it the files in the directory itself are. The next open goes on from there and removes it.

## `book.bin`

Written by `BookMetadataCache`. The version byte is `BOOK_CACHE_VERSION` in `lib/Epub/Epub/BookMetadataCache.cpp`; it is bumped when the layout or what it resolves changes, and an older cache is rebuilt on the next open. The pattern below matches version 24 (whose layout is version 18's).

A TXT's spine items are ranges of the file, and `href` says which: `txt/<begin>-<end>.html`, byte offsets in decimal, `end` not included, or `txt/<begin>-<end>h.html` where the first line with text is the chapter's heading (`txt_source::hrefOf()`, `lib/Epub/Epub/TxtRange.h`). Its TOC entries have the same hrefs, no anchor. `zipUncompressedSize` is the range's length and the other `zip*` fields are 0. A Markdown file's are `md/<begin>-<end>.html`, or `md/<begin>-<end>s<number>.html` where the range starts inside a code block; the number is its fence (`MdFence::state()`). Only a `#` heading, or the size cap, starts a spine item, so the TOC entry of any other heading has an anchor: `h<offset>`, the heading's place in the file, which is the `id` it gets in the HTML.

ImHex Pattern:

```c++
import std.mem;
import std.string;
import std.core;

// === Configuration ===
#define EXPECTED_VERSION 20
#define MAX_STRING_LENGTH 65535

// === String Structure ===

struct String {
    u32 length [[hidden, comment("String byte length")]];
    if (length > MAX_STRING_LENGTH) {
        std::warning(std::format("Unusually large string length: {} bytes", length));
    }
    char data[length] [[comment("UTF-8 string data")]];
} [[sealed, format("format_string"), comment("Length-prefixed UTF-8 string")]];

fn format_string(String s) {
    return s.data;
};

// === Metadata Structure ===

struct Metadata {
    String title [[comment("Book title")]];
    String author [[comment("Book author")]];
    String language [[comment("BCP47 language tag: the first dc:language that is not empty, trimmed")]];
    String coverItemHref [[comment("Path to cover image")]];
    String textReferenceHref [[comment("Path to guided first text reference")]];
    String series [[comment("Series name")]];
    String seriesIndex [[comment("Series index/position")]];
    String description [[comment("Book description / blurb as plain text: up to 1,000 letters, then an ellipsis")]];
    u8 pageProgression [[comment("Spine page-progression-direction: 0 default, 1 ltr, 2 rtl (v18)")]];
} [[comment("Book metadata information")]];

// === Spine Entry Structure ===

struct SpineEntry {
    String href [[comment("Resource path")]];
    u32 cumulativeSize [[comment("Cumulative size in bytes"), color("FF6B6B")]];
    s16 tocIndex [[comment("Index into TOC (-1 if none)"), color("4ECDC4")]];
    // The item's ZIP central-directory stat (v17), so its chapter opens without a lookup
    u16 zipMethod [[comment("0 stored, 8 deflated")]];
    u32 zipCompressedSize;
    u32 zipUncompressedSize;
    u32 zipLocalHeaderOffset [[comment("0 if the build did not find the entry")]];
} [[comment("Spine entry defining reading order")]];

// === TOC Entry Structure ===

struct TocEntry {
    String title [[comment("Chapter/section title, without soft hyphens (U+00AD)")]];
    String href [[comment("Resource path")]];
    String anchor [[comment("Fragment identifier")]];
    u8 level [[comment("Nesting level (0-255)"), color("95E1D3")]];
    s16 spineIndex [[comment("Index into spine (-1 if none)"), color("F38181")]];
} [[comment("Table of contents entry")]];

// === Book Bin Structure ===

struct BookBin {
    // Header
    u8 version [[comment("Format version"), color("FFD93D")]];
    
    // Version validation
    if (version != EXPECTED_VERSION) {
        std::error(std::format("Unsupported version: {} (expected {})", version, EXPECTED_VERSION));
    }
    
    u32 lutOffset [[comment("Offset to lookup tables"), color("6BCB77")]];
    u16 spineCount [[comment("Number of spine entries"), color("4D96FF")]];
    u16 tocCount [[comment("Number of TOC entries"), color("FF6B9D")]];
    u8 tocReliable [[comment("1 if TOC has >=25% spine coverage, 0 otherwise"), color("F4A261")]];

    // Metadata section
    Metadata metadata [[comment("Book metadata")]];
    
    // Validate LUT offset alignment
    u32 currentOffset = $;
    if (currentOffset != lutOffset) {
        std::warning(std::format("LUT offset mismatch: expected 0x{:X}, got 0x{:X}", lutOffset, currentOffset));
    }
    
    // Lookup Tables
    u32 spineLut[spineCount] [[comment("Spine entry offsets"), color("4D96FF")]];
    u32 tocLut[tocCount] [[comment("TOC entry offsets"), color("FF6B9D")]];
    
    // Data Entries
    SpineEntry spines[spineCount] [[comment("Spine entries (reading order)")]];
    TocEntry toc[tocCount] [[comment("Table of contents entries")]];
};

// === File Parsing ===

BookBin book @ 0x00;

// Validate we've consumed the entire file
u32 fileSize = std::mem::size();
u32 parsedSize = $;

if (parsedSize != fileSize) {
    std::warning(std::format("Unparsed data detected: {} bytes remaining at offset 0x{:X}", fileSize - parsedSize, parsedSize));
}
```

## `section.bin`

One file per spine item and per set of render settings: `spines/<spine / 32>/<spine>_<hash>.bin` in the book's cache directory, `<hash>` being the render settings' property hash in eight hex digits (`Section::getSectionFilePath`, `Epub::spineCacheDir`; 32 is `Epub::SPINE_CACHE_BUCKET_SIZE`). Up to five variants per spine item are kept; past that the oldest by modification date go at the next build, unless that one is of a layout the spine item has a file of (`Section::evictOldVariants`). Such a build writes to `<spine>_<hash>.bin.new` until it takes the file's place (`Section::keepBuild`); that, and the `.old` of a replace, are left only by a power cut, and the spine item's next build clears them up. Written and read by `lib/Epub/Epub/Section.cpp`.

A spine item that holds only its chapter's heading (or nothing), which a converter cut off from the chapter's text (calibre's `<stem>_split_000`), is *carried* (`HeadingCarry`, `Epub::isCarriedSpine`): it has no section file and no page, and the next item's file lays its body out at the top of its first page. That file's `<hash>` is the property hash mixed with `HEADING_CARRY_LAYOUT_VERSION` (`carryingHash` in `Section.cpp`), so it never shares a name with the layout without the heading, which older firmware writes and reads; the format is the same. The carried blocks count no visible text, paragraph or list item, and record no anchor (`ChapterHtmlSlimParser::beginCarried`): the paragraph LUT below counts the item's own document. The rules for "carried" are in `lib/Epub/Epub/HeadingCarry.h`. None under a vertical request. `SECTION_FILE_VERSION` at the top of that file is bumped on every layout change, so read it there; a number quoted here would go stale within weeks. A file with another version is rejected and rebuilt.

The property hash (`Section::calculatePropertyHash` in `lib/Epub/Epub/Section.cpp`) is the FNV-1a of the header's layout record below, which holds everything the layout depends on besides the book: a file's name says what its header says. Until v169 the name was made of some settings always and others only when they were not at their default, and the header held twelve of them.

A file of another version is removed when the chapter is laid out the next time (`Section::evictOldVariants`), whatever its name.

The file is, in order:

```text
header                  fixed size, offsets patched in when the build ends
pages                   page after page, each serialized by Page::serialize (lib/Epub/Epub/Page.h)
page LUT                u32 file offset per page
anchor map              u16 count, then (String id, u16 pageNumber) per entry
page break label map    u16 count, then (u16 pageIndex, String label) per entry
paragraph LUT           u16 count, then one 8-byte entry per page
```

`String` is a `u32` byte length followed by the UTF-8 bytes. All integers are little-endian.

A `pageNumber` in the anchor map can be past the last page: an id behind the chapter's last text, recorded for a page on which nothing came. It stands for the last page (`Section::pageOfId`). In a chapter cut short it says that the text at the id is on none of the file's pages.

### Header

68 bytes. The layout record is `LayoutKey` in `Section.cpp`, written, compared and hashed as a whole; the places of the other fields are the `header::*` constants. A load whose own record differs in any byte refuses the file. A value that changes nothing under the others is stored as if it were not set (`LayoutKey::of`).

| Field                  | Type    | Meaning                                                                 |
| ---------------------- | ------- | ----------------------------------------------------------------------- |
| `version`              | u8      | `SECTION_FILE_VERSION`                                                  |
| `fontId`               | s32     | The layout record starts here: 48 bytes                                 |
| `lineCompression`      | u32     | `TextScale`, 2^-20ths of 1 (a float before v131)                        |
| `bookLineHeightFloor`  | u32     | The same; 0: the book's line height is not used                         |
| `hyphenationKey`       | u32     | `Hyphenator::layoutKey`: 0 for the patterns of before packs, or hyphenation off |
| `fontFamilies`         | u32     | FNV-1a of the book's other families (`body`, then each one's `key`, `bodyFontId` and `ladder.nativeBase`); 0 without any, or without the book's style |
| `backupFonts`          | u32     | FNV-1a of how many backup fonts there are and the font ID of each, in order; 0 without any |
| `viewportWidth`        | u16     |                                                                         |
| `viewportHeight`       | u16     |                                                                         |
| `lineHeightEmPx`       | u16     | 0 without `bookLineHeightFloor`                                         |
| `wordSpacingPct`       | u16     | Word Spacing: the gap between two words in percent of the font's space (since v173) |
| `letterSpacingCents`   | s16     | Character Spacing, in hundredths of an em (since v173)                  |
| `paragraphAlignment`   | u8      |                                                                         |
| `paragraphIndent`      | u8      | `ParagraphIndent`: 0 None, 1 to 4 half an em to two ems, 5 Book's Style |
| `bodySizePct`          | u8      | 100 unless the book's sizes are taken relative to its running text      |
| `imageRendering`       | u8      |                                                                         |
| `verticalText`         | u8      | The request (`VerticalText`: 0 Automatic, 1 On, 2 Off)                  |
| `footnotePreviews`     | u8      | `INLINE_FOOTNOTE_PREVIEW_LAYOUT_VERSION` (3) when previews are on, so a change in how they expand rebuilds only the chapters that show them; else 0 |
| `extraParagraphSpacing`| u8      | 0 or 1, as the next seven                                               |
| `hyphenation`          | u8      |                                                                         |
| `widowOrphanControl`   | u8      |                                                                         |
| `fontSizeNormalization`| u8      |                                                                         |
| `embeddedStyle`        | u8      |                                                                         |
| `bionicReading`        | u8      |                                                                         |
| `codeStyle`            | u8      | Code is set apart: a bar beside a `<pre>`, its wrapped lines hung in, a frame around an inline `<code>` |
| `pageFill`             | u8      |                                                                         |
| status                 | u8      | Bit flags: parse complete, and the "degraded" flags for a build that ran short of heap (image, table row, CSS) or hit a fixed capacity (simplified), bit 5, `kStatusVertical`: the build set the section vertical-rl, which under Automatic depends on the chapter, not on the request alone, and bit 6, `kStatusShapingDegraded`: a shaped-script run was laid out as code points (no memory for it, or the font could not shape it), or for want of memory a word was not split at a line's end or the words were left without Bionic Reading's bold starts, or the texts of its notes could not be read (inline footnote previews), so the reader rebuilds the section once per spine per session, and bit 7, `kStatusCutForHeap`: the parse is not complete because the heap ran out, so the reader rebuilds it once and sets bit 0 in the file as well before it does: with both the chapter is cut short and has been tried again (a parse that broken markup or the page limit ended has neither bit 0 nor bit 7, and stays as it is). The `kStatus*` constants in `Section.cpp` name them. Written as a bool by early builds, so a flag-less file still reads correctly |
| `pageCount`            | u16     |                                                                         |
| page LUT offset        | u32     |                                                                         |
| anchor map offset      | u32     |                                                                         |
| page break map offset  | u32     |                                                                         |
| paragraph LUT offset   | u32     |                                                                         |

### Page record

`Page::serialize` writes a `u16` element count, a `u16` `verticalBlockExtent`, a `u8` `startsAtBreak` (since v161), the elements (a `u8` tag, then the element), and the footnotes (a `u16` count, then the entries).

- `verticalBlockExtent` is 0 on a horizontal page. On a page of a vertical-rl section it is how far from the text area's left edge the page's first line starts: the reader's viewport width, less the page's half of what its columns leave of it (since v169; before, the width), and a non-zero value is what marks the page vertical (`Page::isVertical`): the page draws in the turned frame, and its elements are positioned in that frame.
- `startsAtBreak` is 1 where the book ended the page before: a page break of its CSS, or a chapter of the contents list that starts here. The page then keeps the space above its first block, and a page laid out alone (`PagePreview`) has to know.
- A line (`TextBlock::serialize`) starts with a `u16` word count, whose top bit (0x8000; a line holds at most 10,000 words) says the line has a bidi region and whose bit 14 (0x4000) says its marks follow Mainland Chinese practice (a vertical line built under a Simplified Chinese profile: ：； are drawn upright in the right half of their cell, as 、。 sit in its top-right corner). A flags byte follows: bit 0 the word sizes are stored, bit 1 the line has annotations (ruby, emphasis, combined words or framed code), bit 2 the line is vertical (its words run down a column), bit 3 its marks are centred (a vertical line built under the Traditional Chinese punctuation profile: 、。，．：； are drawn upright and centred in their cell), bits 4-7 the number of word fonts. A line with neither marks bit is drawn as Japanese is (`ColumnMarks::Standard`: ：； lie on their side); a line with both is refused (v142). Then the `u16` text size, the `u16` annotation size when bit 1 is set, and the `u16` bidi size when the word count's top bit is.
- A scale on a line, the font-size multiplier after its word arena (`u8` alignment, `u32` multiplier, `i32` heading font ID) and each word font's in the arena (`i32` font ID, `u32` scale), is a `TextScale`: 2^-20ths of 1, so 0x100000 is 1.0. Before v130 both were floats.
- A line ends with an `i8` after its heading font ID: the space between its letters in hundredths of an em (Character Spacing, since v173), which its words were measured with. It is 0 down a column and in text that keeps its spaces.
- A line with annotations writes a `u16` byte count after its text size, and its word arena ends with the annotation region: a `u16` record count, then 10-byte records (`u16 firstWord`, `u16 wordCount`, `s16 x`, `u16 width`, `u8 kind`, `u8 len`) in `firstWord` order, then the ruby texts back to back (`TextBlock.h`). Kind 1 is Ruby (`len` bytes of ruby text over the words, `x`/`width` its box), kind 2 Emphasis (`len` is the mark, no text). Kind 3 is Combine, on a vertical line only: one word set upright as one block (tate-chu-yoko, from `text-combine-upright`), `x` and `width` its one-em cell along the column, `len` 0 and no text. Kind 4 is Frame, on a horizontal line only (v144, `BuildParams::codeStyle`): the words of a run of inline code with a rounded box around them, `x` and `width` the box, which is 4 px wider than the words at either end, `len` 0 and no text; on a right-to-left line `firstWord` counts the stored words, which are in visual order. Ruby and Emphasis reserve the annotation band beside the column (above a horizontal line); Combine and Frame reserve no band, so a line with no other record is as wide as one without annotations. A record of any other kind fails the line's read (`TextBlock::annotationsValid`).
- A line with a bidi region (a right-to-left line, one with right-to-left words, or one with shaped words) ends its word arena with it, after the annotation region: a `u8 parts` byte (bit 0 display forms, bit 1 logical order, bit 2 glyph forms; bits 3-7 reserved and rejected), then, with bit 0 or bit 2, a `u16` offset per word into the texts that follow (0xFFFF: the word has none) and the forms; then, with bit 1, a `u8` per word, its place in reading order. A word has one form at most, and its text stays its logical text. A display form is UTF-8, NUL-terminated: what the word is drawn as (its characters in visual order), kept only where it differs from the word's text. A glyph form is what a shaped word is drawn as, by glyph ID (writing modes step 2, decision 4): 0xFF (which no UTF-8 form starts with), a `u16` glyph count (little-endian), the glyph records, then 0x00. A record is `u16 glyph`, then a `u16` whose bit 15 says an offset follows and whose bits 0-14 are the advance in 12.4 pixels (two's complement), then `i8 dx`, `i8 dy` (whole pixels, y down) when it does: 4 bytes, or 6 with an offset (`GlyphRun.h`), in the pixels the word is drawn at. The order is kept only when it is not the stored order, and only on a line of at most 255 words. The words stay in visual order, drawn at their x. The line's read fails (`TextBlock::bidiValid`) on a region whose parts are 0 or set a bit past bit 2, whose sizes do not add up, with an offset outside the texts, texts that do not end with a NUL, a forms bit with none of its forms set, a 0xFF form without bit 2 or another without bit 0, a glyph form that is not at least one glyph's whole records followed by its 0x00 inside the texts, a glyph form on a vertical line, or an order that is not a permutation. A line without a region writes the bytes it did before v108, and one without glyph forms the bytes it did before them.
- A table fragment (`PageTableFragment::serialize`) holds the rows of a grid on one page: its place (`s16 x`, `s16 y`), `u8` column count (at most 8), `u16` width and height, since v153 the `u16` pixels from a cell's line to the next (the reader's line spacing, which the rows' heights are made of; since v156 a line with larger or smaller words takes its share of it, by its largest word), a flags byte (bit 0 the grid has lines, bit 1 since v165 the table runs right to left: its rows store their cells from left to right and are read from the right), then since v147 a `u16` width per column, from the left, which add up to the table's; a `u16` row count, and per row its `u16` height without the line above it (each row of a bordered table stands under one), a header byte, a `u8` cell count and the cells (`u8` header, `u8` columns spanned, `u8` line count, the lines, a `u8` count of images, at most `MAX_CELL_IMAGES` (32) since v161 and 0 or 1 before, and the images, drawn one below the other, each since v165 after the `u32` hash of the link it is inside, 0 for none). A fragment whose columns do not add up is rejected.
- An image (`ImageBlock::serialize`) ends with a flags byte whose bit 0 says the image is turned, as on a vertical page. A turned image stores the size it is decoded and drawn at, upright in the reader's frame; the box it takes on the page is that size with width and height swapped (`ImageBlock::getWidth`, `getHeight`).

### Paragraph LUT entry

One entry per page: `u32 visibleTextOffset + u16 paragraphIndex + u16 listItemIndex`.

- `visibleTextOffset` is the number of visible bytes (`lib/Epub/Epub/VisibleText.h`) of the chapter's source text before the page's first element. KOReader sync pushes it and resolves pulled positions to a page with it. Two consecutive pages may share one offset (an image or rule page followed by the text at that offset); a lookup answers the last of them, the one with that text.
- `paragraphIndex` is the 1-based `<p>` sibling index, matching KOReader's XPath `p[N]`.
- `listItemIndex` is the running `<li>` count, likewise for `li[N]`.

### Page break label map

Printed-page labels, from inline `doc-pagebreak` markers and from the per-book `pagelist.bin` below. While the chapter is laid out the marks wait with those of the chapter's other ids in `spines/<n>/marks_<spine>.tmp`, each with its number, its id and the place of what follows it (`PlaceMark`); the finished chapter's page starts turn that into the pages here, and the ids go into the anchor map. In a chapter cut short a label whose text is on none of the file's pages has the page behind the last. See [epub-toc-navigation.md](epub-toc-navigation.md) for the source-format selection rules.

## `content.bin`

`content.bin` (magic `WBC1`) is the settings-independent product of the Stage-1 compile: parsed, CSS-resolved blocks keyed by the book's ZIP fingerprint. The layout is defined by the structs and the reader/writer in `lib/Epub/Epub/content/CompiledContent.h` and `CompiledContent.cpp`; read them for the fields. It is not part of the default section-cache path in this tree.

## `pagelist.bin`

Per-book cache file produced at index time from one of the EPUB printed-page sources (NCX `<pageList>`, EPUB 3 nav `<nav epub:type="page-list">`, or EPUB 2.01 `page-map.xml`). Read by each section build (`ChapterPageList`) and by "Go to printed page". Absent for books that have no printed-page data.

```text
u16 entryCount
struct PageListEntry {
    String href;    // normalised spine href, e.g. "OEBPS/c9_split_000.xhtml"
    String anchor;  // fragment id; empty means "start of file"
    String label;   // printed-page label, e.g. "42" or "iv"
}
PageListEntry entries[entryCount];
```

Selection rules (see `docs/epub-toc-navigation.md`):

- The EPUB 3 nav page-list parser runs first.
- The NCX `<pageList>` writer runs only if the nav writer produced nothing.
- The EPUB 2.01 `page-map.xml` writer runs only if `pagelist.bin` doesn't already exist on disk.
- Inline `doc-pagebreak` markers in XHTML are matched at chapter parse time and don't need the cache file; they coexist with whichever source above won.

## `fingerprint.bin` and `toc.retry`

Two small files beside `book.bin` (`lib/Epub/Epub.cpp`).

- `fingerprint.bin`: `u32` magic `XFP2`, then the `u64` ZIP content fingerprint the cache was built from (a walk of the whole central directory), then the archive's facts: `u32` file size, `u32` central-directory offset, `u32` central-directory size, `u16` entry count (the last three from the EOCD record), `u32` FAT modify stamp (`date << 16 | time`, 0 when unreadable), and a `u8` of flags (bit 0: `META-INF/encryption.xml` present; bit 1: the walk came to the directory's end). The cache directory is named after the book's path, so a different book copied over the same name shows up as a fingerprint mismatch, and the whole cache directory is removed. An open whose archive matches all five facts takes the recorded fingerprint and flag without the walk; any difference, or a record without bit 1, sends it to the walk, and a walk that finds the same content writes the new facts. Before 2.60 a walk that a card error cut short was taken for the whole one, and its record has no bit 1. Such a walk now gives no fingerprint. The stamp catches an edit that leaves every size as it was, for a book copied from a computer; files the firmware wrote while the clock was unsynced all carry 1980-01-01. A cache without the file adopts the current fingerprint. Before 2026-12 the file was `XFP1` and the fingerprint alone: such a record is walked once and rewritten as `XFP2`, and firmware that knows only `XFP1` takes an `XFP2` record for none and writes `XFP1` over it.
  A TXT's or a Markdown file's holds `u32` `TXF1`, a `u64` hash of the file's size, its FAT modify stamp and the format's `version` in `TextFormat.cpp`, and a `u8`: 0 when each line is a paragraph, 1 when the lines are wrapped (always 0 for Markdown). Without the file, or with another hash, the book is indexed again.
- `toc.retry`: one byte, the number of index builds that ended without the TOC the book declares (its nav or NCX did not parse, e.g. for want of heap), or without something that a card error kept back from the archive's directory: a chapter's size, or the cover's name. Written before `book.bin` for the TOC, right after it for the rest. While it holds 1 or 2, the reader's open rebuilds the cache instead of reusing `book.bin`, counting the retry before it starts; at 3 (`MAX_TOC_LOSSES`) it stops trying. A build that gets everything removes the file, and a retry that recovers it also drops the section caches and `pages.bin`, whose pages were laid out without the TOC's anchors.

## `css_rules.cache`, `css_bg.bin` and `css_fonts.bin`

The book's compiled stylesheets, written by `CssParser` (`lib/Epub/Epub/css/`). `css_rules.cache` starts with a 28-byte header (`u8` version, `u16` rule count, `u32` selector candidates, `u32` unsupported-selector skips, `u8` flags, `u16` complex-table bytes, and since version 43 `u16` late rules, `u64` late sheets and `u32` offset of the first late record), then the complex-rule table (compound, descendant and child selectors, which the hashed index cannot key; its layout is described at `CssParser::complexTable`), then the `{hash, offset}` index, sorted by hash, then the rule records (`u16` selector length, selector, `u16` source order, style payload), then the sheet table (since version 36). A length in a style payload is 16.16 fixed point (`i32`, value / 65536) and its unit byte (`CssUnit`; vw, vh, vmin and vmax since version 38, read as pixels before); the font-size multiplier and the line-height are `TextScale` (`u32`, 2^-20ths of 1); all three were floats before version 37. A selector declared again after other rules, or at the start of the next stylesheet, has a record per declaration, so rules of equal specificity can apply in stylesheet order. A selector's element names are stored folded to lowercase and its class and id names as written (since version 33, #676): XHTML class and id names are case-sensitive, as Kindle, ADE and Readest match them, and a survey of 109 books found three where folding made two rules collide (`Dial`/`dial`, `TOC`/`toc`) and none that matched a rule only through the folding. `text-transform` is persisted since version 39, `list-style-type` since version 40 (before it, only whether it was `none`). The version byte is `CssParser::CSS_CACHE_VERSION` (40); the comment above it lists what each version changed. A file with another version is deleted and the CSS compiled again, and the book's section caches go with it. It is compiled into `css_rules.compile.tmp` first.

The source order runs on across the book's stylesheets in the order they are compiled (the manifest's, then those found only in the archive), so each sheet owns one contiguous range of orders. A sheet over 128 KB is compiled after the others, so that they have their rules first (`CssParser::MAX_RULES`, 1,500 a book), but in the place it stands: 4,096 orders are kept there for it (`CssParser::keepPlaceForStylesheet`, since version 43; left out before), so there can be a gap behind its rules. The rules of the sheets read last (the late rules; the header has a bit for each such sheet, by its place in the sheet table) are the last records, and the index has a sorted run of its own for them behind the others', so that a chapter that links none of these sheets leaves them on the card. Flag 8 says that such a sheet is not there whole, for want of memory, and flag 16 that it was compiled a second time for that; the others are 1 (a rule matches on an id), 2 (rules past the limit were left out) and 4 (a `::first-letter` rule). The sheet table records each sheet's range and the sheets its `@import` rules name (`CssParser::sheetRanges`, `CssParser::sheetImports`), so that a chapter resolves against only the sheets its head links and what those import (`CssParser::scopeToSheets`; why, and when every sheet still applies: [design/stylesheet-scope.md](design/stylesheet-scope.md)). It is written last, after the index is patched, so a file that ends in a valid table is complete; one that does not is deleted when it is loaded, and the CSS compiled again. It is read with the index, onto the heap (8 B a sheet and an import). A path is hashed (`CssParser::sheetPathHash`, FNV-1a) as the book compiles it: unescaped and normalised, an import's url joined to its sheet's folder. A reader finds the table from the file's last two bytes:

```text
u8  sheetCount          at most MAX_SHEETS (64); 0: every stylesheet applies to every chapter
u8  importCount         at most MAX_SHEET_IMPORTS (128)
sheetCount x {
    u32 pathHash        CssParser::sheetPathHash of the sheet's path; 0 (kFoldedSheets) for the last range of a book
                        with more sheets, which takes in its 64th sheet and every later one and applies to every chapter
    u16 firstOrder      its rules' orders: firstOrder <= order < endOrder; each range starts where the one before ends
                        (a sheet over 128 KB: 4,096 orders, however many of them its rules take)
    u16 endOrder
}
importCount x {
    u8  importer        the importing sheet's index above
    u32 importedHash    sheetPathHash of the path its @import names
}
u16 tableBytes          2 + 8 x sheetCount + 5 x importCount
```

Only the `@import` rules before a sheet's first rule, block or other at-rule (`@charset` and `@layer` statements aside) count, and only those that name a file in the book. Past 128 imports, when the source orders run out or when the compile has no heap for the table, it is written empty.

`css_bg.bin` sits beside it and holds the CSS background pictures (`CssParser::backgroundImageFor`): the `no-repeat` `background-image` of each rule that sets one. Absent when the book has none.

```text
u8  version             BACKGROUND_IMAGES_FILE_VERSION (1)
u16 count               at most MAX_BACKGROUND_IMAGE_RULES (32) are read
count x {
    u16 selectorLen, selector bytes
    u16 pathLen, path bytes       the picture's path inside the EPUB, relative to its sheet's folder
}
```

`css_fonts.bin` holds the book's `@font-face` rules (`CssParser::loadFontFaces`, read one at a time by `CssParser::nextFontFace`), in source order, for its embedded fonts: at most `MAX_FONT_FACES` (32). Absent when the book declares none.

```text
u8  version             CSS_CACHE_VERSION (43)
then, to the end of the file, one record per face {
    u16 weight          font-weight, 100-900 (normal 400, bold 700)
    u8  italic          1 when font-style is not normal
    u8  nameLen, name bytes       the declared family name, unquoted; CssParser::fontFamilyHash of it is
                                  what a style's font-family is compared with
    u8  hrefLen, href bytes       the src url() chosen (TrueType or OpenType, else another format;
                                  never WOFF2, SVG, EOT or data:), joined to its sheet's folder
}
```

`CssParser::deleteCache` removes all three files.

## `footnotes.bin`

The book's inline footnote previews (`lib/Epub/Epub/FootnotePreviews.*`), filled one spine item at a time by its section build. Little-endian:

```text
u32 magic               'FNP1'
u16 version             CACHE_VERSION in FootnotePreviews.cpp (6)
u16 count               at most FootnotePreviews::MAX_ENTRIES (2048)
u32 indexOffset
u8  resolved[64]        one bit per spine item whose links are scanned and whose notes are all stored
blob                    count x { u16 textLen, text }, at most 240 bytes of text each
index (at indexOffset)  count x { u32 keyHash, u32 blobOffset }, sorted by keyHash
```

The key is FNV-1a (32-bit) of `"<targetSpineIndex>#<fragment>"`. Each pass writes its notes over the old index and a merged index after them; while it runs, the old index is parked in `footnotes.bin.idx`. While that file is there and holds `count` rows, it is the index: a lookup during a pass reads it, and the pass after a power cut puts it back into the store first. A store with another magic or version, or whose index does not end the file, is deleted and started again. Version 3 trims Unicode spaces at a note's edges and stores no note made of nothing else; version 4 resolves a caller's href against its chapter's folder; version 5 does not end at an entity in the text.

## `progress.bin`

Where the book was left, in its cache directory. The layout depends on the format.

**EPUB** (`EpubProgressRecord` in `src/activities/reader/EpubProgressRecord.h`):

```text
u16 spine
u16 page
u16 pageCount           0: unknown (written mid-build or by a sync restore); 10000: no count, `page` is the place in
                        ten-thousandths of the chapter (left before the chapter jumped to was laid out)
                        2.58 and older take it for a page of 10000: a chapter they have to lay out
                        anew opens at the next one
u8  percent
u16 paragraph           the page's paragraph LUT entry; 0: none. Beside a share of the chapter: a synced record's, taken
                        before the share where the chapter counts paragraphs
u16 chapterPage         1-based page within the TOC chapter, as the status bar showed it
u16 chapterTotal        0: unknown
u8  printedPageLength   0 when the label is longer than 15 bytes
    printedPage         the status bar's printed-page label, e.g. "(42)"
u32 visibleOffset       where the page starts in the chapter's text (VisibleText.h), under any layout
u16 picture             a page with nothing but pictures starts at the offset of the text after it: which of the pages
                        like it before that text this is, from 0; 0xFFFF: none, the page has the text
u16 pictures            how many there are (0: unknown)
```

Everything after `percent` is optional. The reader writes the first 7 bytes as pages turn, and the paragraph and the status-bar tail when it closes the book (`EpubReaderActivity::onExit`); the tail is for the sleep screen, which cannot lay the book out to count pages itself. `EpubProgressRecord::decode` accepts 4, 6, 7, 9 and 14 or more bytes (2.60.0-rc.2 and older stop at `visibleOffset`: the page of the record's number is taken while it starts at that offset, else the one with the text): a 5-byte file is a torn write and is rejected, and a record torn inside the tail keeps what came before it. Ten bytes are a CrossPoint record (`u16 spine`, `u16 page`, `u16 pageCount`, `u32` text offset), from a card that was in a reader with CrossPoint 1.5 to 2.0: only its page is taken. Every format's record is written over the old one (`RecordFile`, `lib/FsHelpers/RecordFile.h`), so a save cut short leaves one of the two, never an empty file. The progress badge in book lists reads only the percent byte (`BookProgressPresentation`).

A record that is there and cannot be read (`RecordFile::read()`) is not taken for a missing one: the book opens at its start, but that place is neither saved nor synced. Each save asks for the old record again and goes to its place once it can be read; after ten, or once the reader has gone to a bookmark, a chapter, a percentage or a search hit, it is moved to `progress.bin.unread` and the place shown is saved (`UnreadPlace`). A text file's old record (below) that can be read again is turned into the new one first.

**TXT and Markdown**: the EPUB record, always 9 bytes or more: the paragraph is written as 0 where there is none. A shorter one is that of the reader these files had before, or the file browser's **Mark as read**: `u16 page`, `u32` byte offset of the page, `u8 percent`, or in older ones the page alone. The next open turns it into the EPUB record (`TxtStateMigration`), at the text the offset names; without an offset, or with one past the end of the file, at the one `index.bin` has for the page.

**XTC**: `u32 page`, `u8 percent`.

## `linkstack.bin`

The EPUB reader's Back stack of followed links (footnotes and others), beside `progress.bin`, so Back still returns to the link's origin after sleep or a reopen (`EpubLinkBackStack` in `src/activities/reader/EpubLinkBackStack.h`):

```text
u8 version              EpubLinkBackStack::kVersion (2)
u8 depth                1..3 (kMaxDepth); a full stack drops its oldest entry
depth x {               oldest first
  u16 spine, u16 page
  u16 pageCount, u16 paragraph    0 = unknown / none
  u32 visibleOffset               where the page starts in the chapter's text; 0xFFFFFFFF = unknown
  u16 picture, u16 pictures       as in progress.bin; picture 0xFFFE = unknown
}
```

An empty stack is stored as no file. The file is written when the reader closes the book (and before a heap-recovery restart), and removed as soon as the stack changes while a copy is on the card, to be written again on the next close. Version 1 (up to 2.60.0-rc.2) ends an entry at the paragraph and is still read. A file of another version, of a size that does not match its depth, or naming a spine item the book no longer has is ignored and deleted. An entry is restored like a saved position: by its text, else by its paragraph, else by its page rescaled to the page count, so it survives a layout change.

## `font_names.bin`

The names of the card's font families, for the lists that offer them (`FontFamilyNames`, `lib/EpdFont/FontFamilyNames.h`).
The reader holds one page of names, 504 bytes of them, which is every name up to about 40 families; only a card with more
has this file. It is written when the names are first asked for after a start and again after an install or a removal,
and read by the reader that wrote it alone: one left by a restart is written over, or stays unread where the names fit in
memory by then. It is safe to delete. Nothing guards it against an older layout for the same reason.

Pages of 512 bytes. The first ones are runs, the names as their folders came, each run sorted in itself. The pages of
the sorted list follow them; the reader keeps their place in memory.

```
u16 first          index of the page's first name in the list (0 in a run)
u16 firstOutline   how many TrueType and OpenType families the pages before it have (0 in a run)
u16 used           bytes of names in the page
u8  count          names in the page
u8  outlines       how many of them are TrueType or OpenType families
u8  names[504]     per name: u8 flags (bit 0: TrueType or OpenType; from bit 1: the fonts root, 0 /.crosspoint/fonts,
                   1 /.fonts, 2 /fonts), then the name and its NUL
```

## `fonts.bin`

What `BookFonts::prepare` (`lib/Epub/Epub/BookFonts.*`) found when the Publisher Fonts setting first met the book: the family its body text is set in, whether it embeds it, and up to three accent families (the embedded families other text is set in, inline text included, the one with the most text first; a family with negligible text gets none), with where the copies are. A sample of the whole spine decides it: the head of every item, of 64 spread over a longer spine, each weighted to the item and the spine. Written once per book, last, after the font files; the next open trusts it.

```text
u8  version             BookFonts::kVersion (8)
u8  code                0 none: the book's body keeps the reader's font
                        1 family: its body family is in fonts/
                        2 + n: n failed attempts (a read failed); examined again at the next open, given up at 3
u32 body                the body text's font-family, as CssStyle::fontFamily keeps it (CssFontFamily: the family's
                        identity, its generic serif or sans-serif in the low two bits); 0 for the reader's font
u32 accents[3]          the accent families' identities (BookFonts::kMaxAccents), the most used first, accent n's
                        files in fonts/accent<n>/; 0 past the last
    names               the body family's name as the book declares it (empty unless code is 1), then, for each
                        accent family, '\0' and its name; to the end of the file
```

The body family's files sit in `fonts/`, accent family n's in `fonts/accent<n>/` (`accent0` to `accent2`), one per style whose text warrants a face (`BookFonts::keptStyles`; the engine draws the other styles from these), named `<style>.ttf` (0 regular, 1 bold, 2 italic, 3 bold italic): plain TrueType or CFF (`OTTO`) files under the same `.ttf` names, any IDPF or Adobe font obfuscation undone; font discovery reads the content, not the name. An accent family whose faces are refused (WOFF, WOFF2, a collection, encrypted) gives its place to the next. The reader loads each directory as it loads a `.ttf` family directory on the card. A file of another version, or none, means the book has not been examined; `prepare` then removes the whole `fonts/` directory first.

## `kosync_push.bin`

Our own last successful KOReader push of the book (`LastPush` in `lib/KOReaderSync/LastPushCache.h`, written through `LastPushFile` by the sync screen and by the silent pushes). A server record with the same document id and XPath is this push: the sync screen takes its position from here instead of mapping the XPath back through the chapter, and it never moves the reader on (`keptPlace`).

```text
u8  version             LastPush::kVersion (2); 1 (up to 2.60.0-rc.1) ends before the percentage
    documentId          32 ASCII hex characters, no terminator
u8  xpathLen            1..191
    xpath               no terminator
s32 spine
s32 page
u32 visibleOffset       the page's visible-text offset (see the paragraph LUT above)
u8  hasVisibleOffset
u32 percentage          of the whole book, in billionths; 0xFFFFFFFF: none sent
```

The file is exactly `51 + xpathLen` bytes (version 1: `47 + xpathLen`); anything else is no record. It is then not known whose the server's record is, as after a card error, and a further one is not applied without a question. The file is written over in place (`RecordFile`). A push without the page's visible-text offset is recorded with `hasVisibleOffset` 0 (the silent pushes) and is no position for the sync screen; one whose XPath does not fit removes the file, so it always holds the last push or nothing. So does opening the book without a readable `progress.bin`: its start must not win over the server's record as a place gone back to. An XPath that names only the chapter (`/body/DocFragment[N]/body`, sent for a chapter without text, as a page of a comic, and for one that could not be read) is the same for every place in it: such a record is this push only when its percentage is the same too, to 0.001 %, and it carries no offset.

## `details.bin`

What the Library's book lists show for a book (`BookDetailsCache` in `src/activities/home/BookDetailsCache.cpp`, `BookDetails.h`), in the book's cache directory whatever its format:

```text
u8  version             BookDetailsCache VERSION (3)
u32 bookSize            the book's size when recorded
u32 sidecarStamp        SidecarFiles::metadataStamp of its .opf sidecar; 0: none
String title
String author           every author credited, for display
String series
String seriesIndex
String primaryAuthor    the first creator credited as author: what the Authors tab groups by
String authorSort       its opf:file-as; empty when the book gives none
String isbn             the first dc:identifier that is an ISBN, without its prefix; may be empty
String asin             the first that is an Amazon ASIN; may be empty
```

A file of another version, or recorded for another book size or sidecar stamp, is ignored and the book read again (`BookDetailsLookup::parse`): an EPUB's OPF (never `book.bin`, which keeps no primary author), an XTC's header, and for every format the `.opf` sidecar over it. An EPUB whose parse failed is not recorded. Version 2 added `primaryAuthor` and `authorSort`; version 3 `isbn` and `asin`, which KOReader sync sends with **Send Document Metadata** (`KOReaderSyncMetadata::forBook`).

## Cover thumbnails

1-bit BMPs in the book's cache directory, made from the cover sidecar or the embedded cover (`ReaderActivity::ensureCoverThumb`, `CoverThumbLoader`):

- `thumb_<W>x<H>.bmp`: the cover drawn into a `W` x `H` box. The Library's Covers view and the finished-book screen fit the cover inside the box, whole (`CoverGridLayout::kThumbCrop` false); the Home carousel crops it to fill its own boxes. The grid's box is the size its cells come out at, at most 196 x 240 (`CoverGridLayout::kThumbWidth`, `kThumbHeight`), which the X3 and X4 use; where the cells come out smaller the box does too (e.g. 154 x 214 on the T5S3; `CoverGridLayout::compute`). The name carries the box, so a new box makes new files.
- `thumb_<H>.bmp`: the single-height form the other Home themes draw, `H` x 0.6 wide.

A book with no cover at all gets a 1 x 1 placeholder BMP at each size (`ReaderActivity::writeCoverPlaceholderBmp`), so no screen tries it again, and the theme draws its no-cover tile. `recent-books.bin` stores a book's cover as `<cache dir>/thumb_[HEIGHT].bmp` (`ReaderActivity::coverThumbPlaceholder`); `UITheme::getCoverThumbPath` puts in `<H>` or `<W>x<H>` when drawing.

## `library.bin`

`/.crosspoint/library/library.bin`: the book index the Library's New and Authors tabs read, built by
`LibraryBuilder` and read by `LibraryIndexReader` (`lib/LibraryIndex/`). The structs are in
`LibraryFormat.h`; the design is in [design/library-index.md](design/library-index.md). Written under a
temporary name and renamed into place. Little-endian, packed. A wrong magic or version, or sections
that do not fit the file, make it invalid, and a build replaces it.

| Section | Layout |
|---|---|
| Header, 52 B | magic `WLIB`; `u8` version (3); `u8` flags (bit 0: partial, the card held more than 2,000 books; bit 1: unfinished, published while the build still had books to look up); `u8` acceptRules (bit 0: the *Show Hidden Files* setting the walk used; bits 1-7: the revision of what the walk always leaves out, now 2: 1 added `holdsNoBooks` at any depth, 2 the firmware's own files at the root); `u8` authorKeys, the revision of how the author hashes were made (`library::AUTHOR_KEYS_REVISION`, now 1; 0, the byte's value before it was used, hashed the name as written); `u32` buildGen; `u16` bookCount, authorCount, newCount; `u16` searchText, the revision of how the search texts were made (`library::SEARCH_TEXT_REVISION`, 1; 0: there are none); `u32` offsets of the first five sections below; `u32` blob length; `u32` newestDate, the newest date among the books and the folders the walk listed (0 for none); `u32` length of the search texts |
| Records | bookCount × 24 B, **in identity order**: `u32` identity, authorHash, date (FAT `date << 16 \| time`), pathOff, sidecarSig, firstSeen |
| New | newCount (≤ 10) × `u16` record index, newest first |
| Authors | authorCount × 12 B, **in sort-key order**: `u32` hash, nameOff; `u16` firstBook, count |
| Author books | bookCount × `u16` record index; an author's books are the slots `[firstBook, firstBook + count)` |
| Blob | Strings, each a `u16` length then that many bytes: book paths; for each author its name as the books spell it, then its filing name ("Pratchett, Terry") |
| Search texts | Right behind the blob, one a book **in the records' order**: `u32` pathOff; `u16` length, `0xFFFF` for a book not looked up yet; then the text (≤ 512 B): title, authors and series, a line each |

`pathOff` and `nameOff` count from the start of the blob. A book's identity is FNV-1a of its file
name, lower-cased, and its size (`LibraryKeys::bookIdentity`), so a book moved to another folder keeps
its record and its `firstSeen`. Its sidecar signature is FNV-1a of its `.opf` sidecar's size and date;
when it changes, the next build looks the author up again.

An author's hash is FNV-1a of the primary author's name folded (`LibraryKeys::fold`), read surname first
when it holds one comma, with only its letters and digits and its other scripts' characters kept
(`LibraryKeys::authorHash`): "Abel,Barbara" and "Barbara Abel" are one author. The next visit to New or
Authors rebuilds an index of another `authorKeys`, and that build makes each author's hash again from
the name the index stores.

Reserved author hashes: `0`, no author ("Unknown author"); `0xFFFFFFFF`, not known yet ("Not yet
indexed"). Reserved sidecar signatures: `0`, no sidecar; `0xFFFFFFFF`, a sidecar the walk could not
pair with its book (its folder held more than `LibraryBuilder::MAX_SIDECARS` sidecars). Version 1 stored
an author's folded sort key where version 2 stores its filing name; version 3 adds `newestDate`. The search texts
came later, without a new version: an index from before them has searchText 0 and a 48-byte header, is read as it is,
and its books are looked up for their texts by the next build.

A build publishes the index as soon as the walk is joined, with the authors it does not know yet as
`0xFFFFFFFF`, then looks them and the search texts up one book per step and publishes again every 100 (`Config::republishEvery`)
and at the end. Its working files sit beside the index and are removed when the build finishes:
`stage.bin` (16 B per book: identity, date, sidecarSig, pathOff), `paths.bin` (the paths),
`records.bin` (the joined records), `names.bin` (per author: `u32` hash, `u8` flags with bit 0 set
when the filing name came from a file-as, then the name and filing name as blob strings), `texts.bin` (the search texts
as blob strings) and `textindex.bin` (per book: `u32` pathOff, and `u32` where its text starts in `texts.bin`,
`0xFFFFFFFF` for none yet). A publish
also writes `library.bin.names`, the author strings, and removes it when done.

## `content-changed`

`/.crosspoint/content-changed`: an empty marker file that says the card changed since the last
finished library build, across reboots. `HalStorage::noteContentChange` leaves it on the first change
after a build: anything the firmware creates, removes, renames or opens for writing outside
`/.crosspoint`, the start and end of a USB Drive session, and what the Books tab lists and `library.bin`
does not know: a book or folder with a date later than its `newestDate`, or a book whose identity none of
its records has (`LibraryFreshness`, `HalStorage::noteFoundChange`). `HalStorage::markContentSeen` removes it when a build finishes, unless
another change came while the build ran. While it is there, the next visit to New or Authors rebuilds
the index (`LibraryStaleness::rebuildNeeded`). Being inside `/.crosspoint`, writing it is not itself a
change.

## The font manifests (`fonts.json`, `fonts-v3.json`)

`assets/sd-fonts/fonts.json` and `fonts-v3.json`, both written by `scripts/generate-font-manifest.py --config` from
one scan of `sd-fonts.yaml`, and fetched from `master` by the Font Manager and the web font API
(`FONT_MANIFEST_URL`, `src/util/FontManifestReader.h`). `FontManifestReader` streams them through
`FontManifestParser` and hands each family over in a `FontCatalog` of its own.

Version 2 (`fonts.json`):

```json
{ "version": 2, "baseUrl": "https://.../assets/sd-fonts/",
  "families": [ { "name": "Alegreya", "description": "...", "styles": ["regular", "bold"],
                  "files": [ { "name": "Alegreya/Alegreya_10.cpfont", "size": 269830, "crc32": 3998528417 } ] } ] }
```

Version 3 (`fonts-v3.json`) adds two keys to a family:

- `format`: `cpfont` (the default when it is left out), `ttf` or `otf`. A `.cpfont` family has one file per size; a
  `ttf` or `otf` family has one file per style, and the reader draws every size from it.
- `inDownloadAll`: a boolean, `true` when left out. The CJK families say `false`: "Download all" does not take them.

A family of format `uipack` is a UI script pack (`.cpfont` files the interface draws from), one of format `language`
a UI language pack: a folder `Language-<Language>/` holding one `<code>.cplang`, which the Font Manager installs into
`/.crosspoint/lang/`, and one of format `hyphenation` a hyphenation pack: a folder `Hyphenation-<Language>/` holding one
`hyph-<code>.cphyph`, installed into `/.crosspoint/hyphenation/`. The packs come after the fonts, the language packs
first, with `"styles": []` and `"inDownloadAll": false`. Firmware from before 2.41 leaves the language packs out as a
format it does not know.

Who reads which: `fonts.json` lists the `.cpfont` families alone, for firmware from before version 3, which rejects a
manifest of a version it does not know. Firmware with this format reads `fonts-v3.json`, and versions 1 to 3 alike.
A family of an unknown format is left out, and so is one whose files are not of its format (judged when the family
closes, since `format` may follow `files`: a `.ttf` in an `otf` family, an `.otf` in a `cpfont` one, any other
extension).

## `fonts_families.bin`

`/fonts_families.bin`, at the card's root (`FontCatalogFile`, `src/util/FontCatalogFile.h`): the hosted families, one
record each, so that the list is never held in memory. The Font Manager writes it as it reads the manifest, reads the
rows on screen and the family it downloads from it, and removes it when it is left; a "Download all" from the web UI
keeps the families it installs in it for the length of the request. Only the instance that wrote the file reads it, so
it has no header, and one that a restart left behind is written over.

Record `i` starts at `i * stride`. The stride is the row and the largest family's block, rounded up to a multiple of 4,
and what a record does not fill is zeros:

| Part | Layout |
|---|---|
| Row, 136 B | What the list shows: `u32` totalSize; `u16` bytes of the block; `u8` state (bit 0 installed, bit 1 update available, bit 2 resumable download); `u8` 0; name, 32 B; description, 96 B; both NUL-terminated, a longer one cut between two characters |
| Block | The family as a `FontCatalog` (`src/util/FontCatalog.h`) |

A state that changes, after a download or a delete, is written over the row's byte. The block's own flags for it are
those of the time the file was written; `FontCatalogFile::read()` puts the row's on the family.

A `FontCatalog` block, in the device's byte order. The format takes more than one family; here each block holds one:

| Part | Layout |
|---|---|
| Header, 16 B | `u32` magic `CPFC`; `u16` version (4); `u16` families, files, stringBytes; `u32` blockBytes, the whole block |
| Families | 12 B each: `u32` totalSize; `u16` name, description, firstFile; `u8` flags (bit 0 installed, bit 1 update available, bit 2 resumable download, bit 3 an outline family, bit 4 not in "Download all", bit 5 a hyphenation pack, bit 6 a UI language pack); `u8` 0 |
| Files | 12 B each: `u32` size, crc32; `u16` name; `u8` hasCrc32; `u8` 0 |
| Strings | NUL-terminated; `name` and `description` are offsets into them |

A family's files run from its `firstFile` to the next family's. `FontCatalog::readFrom` rejects a block
of another magic, version or size, or one that does not hold together (an offset past the strings,
files out of order, a total that does not add up). The manifest the list is made from is downloaded to
`/fonts_manifest.tmp` and removed once read.

## Hyphenation packs (`CPHY`) and the store (`WHHS`)

A pack, `hyph-<code>.cphyph`, is one language's Liang trie in the layout of crosspoint-reader PR #3706 (CPHY v1),
kept byte for byte so packs move between CrossPoint, CrossInk and this firmware. `lib/Epub/Epub/hyphenation/HyphenationPack.h`
holds the layout: a 24-byte little-endian header (magic `CPHY`, version 1, the two-letter code, the minima, the root
offset, the payload size and its CRC32), then the payload, the Typst hypher trie without its 4-byte root prefix
([hyphenation-trie-format.md](hyphenation-trie-format.md)). A pack carries data only: how the language's letters are
told and lowered, its minima and whether its breaks show a hyphen stay in `LanguageRegistry.cpp`, and a pack whose code
or minima disagree with it is refused. `scripts/build_hyphenation_packs.py` writes the packs the repository hosts.

The store, on the X3 and X4, is the 384 KB region of the font area that caches the packs the reader has used, read in
place through a mapping (`HyphenationStore.h`). Payloads start at the region's first sector, each on a sector of its
own; the last two sectors are two header copies, the valid one with the higher generation live. A header copy is 16
entries of 24 bytes (code, minima, payload offset and size, root offset, CRC32, the generation it was copied in), then
a 16-byte trailer at byte 384: magic `WHHS`, version 1, the entry count, the generation and a CRC32 of all of it. A
payload is written and read back before a header names it; room is made by dropping the oldest entries in a header of
their own first. A region that holds no valid header copy is an empty store: anything it lost is copied again from
the card.

Without the region (a partition table whose flash area is missing or 512 KB or less) the X3 and X4 read the book's
trie in place from the pack file, through eight 512-byte pages aligned to the file's sectors (`PagedTrieReader.h`).
The pack is not copied or changed; its payload CRC is not checked then, the Font Manager having checked the file at
install.

## The TTF glyph store (`CPTT`)

`FlashGlyphStore` (`lib/EpdFont/ttf`) keeps the reader's TrueType and CFF families in the font area: their files, and
every glyph drawn from them, so a glyph is rendered once and then read from flash. It holds a family set: one
family, or several drawn together (the body's, and a book's accent families under Publisher Fonts), installed
together. The layout is
`glyphstore::Layout` (`GlyphStoreFormat.h`); the design and its reasons are in the TTF spec, sections 4 and 11.1.
Every byte is programmed at most once between erases, so each marker below is one that only a complete write
produces; a power cut leaves at worst bytes nothing references.

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 KB sector | `Header`, written last at install: `u32` magic `CPTT`, `u16` version, `u16` header bytes, the set's 16-byte identity, the `Geometry` (style count, flags, the regions' offsets and sizes, `segmentBytes`; flag 0x01, `kFlagGdefKerning`: installed with GDEF-aware kerning, its byte reserved and zero before, so a store without it is installed again when a family's kerning depends on GDEF; flag 0x02, `kFlagScriptKerning`: installed with the primary script's kern lookups first, so a store without it is installed again when a family's kerning the script tiers change), 8 `StyleInfo` (a style block's offset, size, mode and file size; in SD mode also its file's stamp and its outlines, below), then `u32` FNV-1a over all of it. The sector's last word, erased at install, is programmed `GDEF` once a store without flag 0x01 was found to hold no family whose kerning depends on GDEF, the word before it `SCRP` once one without flag 0x02 was found to hold none the script tiers change: later opens skip those checks |
| 4 KB | 4 KB sector | The state: 32 face entries `{u32 face, u32 claimed}`, then the `u32` wipe word, then the rebuild journal: 479 entries `{u32 base, u32 done}` |
| 64 KB | 64 KB pages | The style blocks, each family's styles in the set's order, each on its own page so one maps alone; an install puts the SD-mode blocks after every flash-mode one |
| `indexOffset` | whole pages | Glyph index: 8-byte slots `{u32 key, u32 value}`, open addressing, at most 128 probes |
| `pairOffset` | 64 KB | Kerning pairs: `{u32 left << 16 \| right, u32 pairStyle << 16 \| i16 font units}` |
| `logOffset` | whole pages | The log, a ring of equal segments (`segmentBytes` each, a whole number of 4 KB sectors; 4 to 64 of them): each opens with a 16-byte `SegmentHeader`, then glyph records, append only: `u32 key`, the 16-byte `EpdGlyph`, the 2-bit bitmap, padded to 4 bytes |

- **A style block's mode.** Flash mode: the style's whole TTF file, `StyleInfo::fileSize` bytes, then, for a font
  that shapes, from `align4(fileSize)` to the block's end its `CPac` ([below](#cpac-in-a-style-block)); a block the
  file's size has none, as every other font's. SD mode (a family too large for flash mode, or beside others that fill the font area): a font of its own made
  of the file's tables but `glyf` (`cmap`, `head`, `hhea`, `hmtx`, `loca`, `maxp`, `OS/2`, `GPOS`, `GSUB`, `kern`,
  the first 32 bytes of `post`, and `GDEF`, whichever it has), each 4-byte aligned behind a table directory whose
  `glyf` record points past the block (`SdOutlines::fontOffset`); the outlines are read from the file on the card
  there (`SdOutlines::fileOffset`, `length`). A shaping font's `CPac` is a made table of that directory (checksum 0),
  after every copied table and before the outline table (an OpenType CFF file's rebuilt `CFF ` table ends the block). An SD-mode
  `StyleInfo` also holds the file's stamp (`FileSource::stamp`: FNV-1a over its path and modification time); a file
  that no longer matches its stamp and size installs the set again. The blocks map one at a time
  in either mode, each in as many pages as the largest takes.
- **A face** is a family at one size and Font Weight step: `face = family << 24 | weight << 16 | ppem` (26.6 pixels per
  em, below 1024; the family is its index in the set; the weight is 0 to 3, and always 0 before there were any). An entry is in use once `claimed` reads 0. A glyph key is `codepoint | style << 21 | faceIndex << 23`,
  bits 28-31 zero, so a key never reads as erased. The 32 entries are every family's; taking the last one, or asking
  for a 33rd, makes the wipe pending. A synthetic style (spec 7.1, 7.4), drawn emboldened or slanted from another
  style's file, keys its glyphs under its own style bits and the face index of its size, like a style with a file;
  its kerning pairs are those of the style it is drawn from.
- **A slot's value** is 0 (the font has no glyph for that key), or the record's `dataOffset` (its log offset + 20) in
  4-byte units in the low 20 bits (so a log is under 4 MiB), under the low 12 bits of the epoch of the segment that
  holds the record. A reused segment gets a new epoch, so a slot still naming its old contents no longer matches and
  reads as stale.
- **A segment** opens with `SegmentHeader {u32 magic "SGMT", u32 epoch, u32 epochCheck = ~epoch, u32 retired}`. The
  epoch is written with its complement, so a torn write fails the check. `retired` reads erased while the segment is
  live and is programmed 0 before the segment is erased, so a cut during the erase never leaves a half-erased
  segment reading as live. A record never crosses its segment's end; what does not fit starts the next segment.
  Segments are used in ring order, each with the next epoch, and two are kept erased and ready, so a batch of new
  glyphs never waits for an erase.
- **A pair's style** is `family << 2 | style`; the value is the kerning in font units, the same at every size.
- **The wipe word** reads erased unless a wipe is pending. A wipe erases the index, the pairs and the log (only
  sectors that hold data), and the state sector last, at the next chapter or book open (idle time leaves it).
- **The rebuild journal** fills the rest of the state sector after the wipe word, one `{u32 base, u32 done}` entry per
  index rebuild, used in order and each programmed once. `base` is the epoch of the oldest live segment when the
  rebuild began: no slot written since names an older one. `done` is programmed 0 after the last slot is in, so an
  entry with `base` and an erased `done` is a rebuild a power cut interrupted, and is done again at the next chapter
  or book open. With all 479 entries used, the next rebuild wipes the store instead, which erases the journal with the
  state sector; like any wipe, only at a chapter or book open (idle time leaves it).
- **Making room** keeps the log from filling, a segment at a time, in idle time (one step per tick) and at a chapter
  or book open (until there is enough, behind the "Loading font" popup).
  - *A reclaim* takes the oldest segment while two or more are live. It writes, in this order: each glyph it keeps
    (one with a use count above 0, at most half a segment's payload, the most used first) copied to the head as the
    record and then its slot (the count halved); then `retired` = 0 in the segment's header; then the erase of the
    segment. A cut after a copy's record but before its slot leaves a record nothing names; a cut after the retire
    and before the erase leaves a segment that no longer reads as live. The glyphs it did not keep are dropped: their
    slots go stale.
  - *A rebuild* of the index writes: the journal entry's `base`; the erase of the index; the slots again, one for
    each live record that a slot named, with the segment's epoch (use counts kept; the "no glyph" marks are
    forgotten); last the entry's `done`. It runs when the index stops writes (past its load limit, a probe chain
    full, or the epochs used up), in idle time too. At a chapter or book open only, it also runs when 12 % of the
    index's slots are stale (the "no glyph" marks do not count: they call for a rebuild only once they fill the
    index), when a power cut stopped the last one, or 2,048 epochs after the last one's `base`.
  - *The epoch limits.* The epochs a slot can name must stay distinct in 12 bits. A rebuild is due 2,048 epochs after
    the last one's `base`, and waits for an open; the hard bound is 3,968 (4,096 less two rings of 64 segments): no
    segment gets an epoch that far past the base until the index is rebuilt, in idle time if need be.
- **The identity** is FNV-1a over the families' identities in the set's order followed by the stem-fitter version
  (`ttf::kStemFitVersion`, 3; `ttf::setIdentity`), so stem-fitter updates rebuild the glyph store without invalidating
  laid-out sections; a family's identity is
  FNV-1a over each style file's name, then its size, FAT date and time and table directory digest (`u32`, `u16`,
  `u16`, `u32`, little-endian), and the engine's render version (`ttf::kRenderVersion`, 4; `ttf::familyIdentity`).
  The digest is FNV-1a over the sfnt version and each directory record's tag, checksum, offset and length, all `u32`
  little-endian (`ttf::tableDirectoryHash`): a file replaced by another of the same name, size and time (the device
  stamps what it writes 1980-01-01 00:00 while its clock is not set) changes it. A store of another identity, or one
  whose header fails its check, is installed again, and the family's font IDs, which seed from the identity, change
  with it, so its laid-out sections are built again.

Version 1 held one family: four style blocks, and a size table of bare ppems with pairs keyed by style alone.
Version 2 had the mode in the `Geometry`, the store's, and a table map in each `StyleInfo` (1,240 B headers).
Version 3 moved the mode into each `StyleInfo`, with the SD-mode outlines. Its log was one append-only run, emptied
by a wipe when full, and a slot's value was the bare `dataOffset`; version 4 has the ring of segments, the packed
slot value and the journal. Version 5 ends the style block of a font that shapes with its `CPac` (writing modes step
2), keeps `GDEF` in an SD-mode block, and sets `StyleInfo::fileSize` in both modes.
An older header reads as not installed, so the first load installs the set over it.

### `CPac` in a style block

`CPac` holds the lookup filters `lib/OtShaper` reads (`ot::Face`), so a face shaping from a style block skips the
lookups and subtables that cannot match without computing them on the device. The format is crosspoint-reader
#3787's (`docs/file-formats.md` there, at `dd45ba61`). Every field is big-endian except the digest records:

| Field | Type | Meaning |
|---|---|---|
| version | `u16` | 1 |
| reserved | `u16` | 0 |
| gsubLookups, gposLookups | `u16` each | lookups in GSUB and GPOS |
| gsubSubtables, gposSubtables | `u32` each | subtables across those lookups |

Then, for GSUB and then GPOS:

1. one digest record per lookup: the glyphs any of its subtables can start at;
2. one `u32` per lookup: the index of its first subtable record;
3. one digest record per subtable.

A digest record is HarfBuzz's set digest: three 64-bit masks (bit `(glyph >> shift) & 63`, shifts 4, 0 and 6), stored
as little-endian `u64`s so the device can copy them into memory as they are. A table is 16 + 28 a lookup + 24 a
subtable bytes. A face uses it only when every count and first-subtable index matches its own lookups.

- **Which fonts carry one.** Only a font that can shape: one whose GSUB or GPOS `ScriptList` names a script the
  shaper handles (`ot::isShapedScriptTag` in `lib/OtShaper/OtPlan.cpp`): any of the 10 Indic scripts (the old, new and
  v3 tags of Devanagari through Malayalam, such as `deva`, `dev2` and `dev3`, plus Sinhala's `sinh`), Arabic (`arab`),
  or Myanmar (`mym2`, `mymr`) — all three shapers are implemented. Every other font (Latin,
  CJK, Hebrew) reserves no room and has no `CPac`: its flash-mode block is the file alone, its SD-mode block has no
  `CPac` record. The probe reads each layout table's first 128 bytes, its header and (as fonts lay it out) its
  `ScriptList` with it, and at most 8 more reads of a longer or a distant list; one past them names no script.
- **The room.** For such a font, the probe (`ttf::filterTableBytes`) counts each file's GSUB and GPOS lookups and the
  subtables they declare, and reserves that much; none past 4,096 lookups or 16,384 subtables in a table, or past its
  read budget.
- **Writing it.** The install copies a block's bytes before the room, maps them, and makes an `ot::Face` over their
  tables (flash mode: the file's; SD mode: the block's directory, whose `CPac` record lies past them).
  `ot::FilterTableWriter` then writes the table into the room a piece at a time; SD mode's rebuilt `CFF ` table is
  copied after it. A table larger than its room (a crafted font: an Extension lookup mixing types, a second GSUB or
  GPOS record) is not written: the room stays erased, its version reads 0xFFFF, and the face computes its filters.
- **Checking it.** A block already in place is kept only when its bytes outside the room match the file's (in SD mode,
  the block's made from it), and its room holds what the install would write there: the table is made again from the
  flash's copy of the tables and compared a half buffer at a time. A `CPac` torn by a power cut (the header is written
  after every block) does not match, and the block is erased and written again.

## Sleep picture row caches (`.rows`)

A sleep picture on a four-level panel is drawn once per plane, and each draw decoded and dithered the whole BMP. The
first draw now records the rows `Bitmap::readNextRow()` makes into a file beside the BMP (`BitmapRowCache`,
`lib/GfxRenderer/BitmapRowCache.h`), and every later draw, on this sleep and the next ones, reads them back. A
1-bit picture (its own fast path reads no rows) and the panels that take more than four levels (they read 8-bit samples)
do not use one.

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | `BRC` and the layout's version (`1`) |
| 4 | 4 | `u32` rendition fingerprint, `Bitmap::renditionFingerprint()`: CRC-32 over `RENDITION_VERSION`; the BMP's first cluster, size and modification time; which ditherer works, and for the 1-bit filters' rows that they take two levels; what the tone curve, `adjustPixel()` and the undithered quantiser make of each luminance; the panel's gray-4 table; the BMP's headers and palette and one 512-byte sector from each 32nd of its pixels |
| 8 | 6 | `u16` width, height and bytes per row (`(width + 3) / 4`) |
| 14 | 2 | 0 |
| 16 | height x bytes per row | the rows in file order (bottom-up for an ordinary BMP), 2 bits a pixel, MSB first |

A file whose header or size does not match is removed and recorded again. A recording goes to `<name>.part` and is
renamed when every row is in it; a pass that stopped early (rows past the screen's edge) has the rest decoded first,
and a read error while recording drops it. Bump `RENDITION_VERSION` in `Bitmap.cpp` when a ditherer makes other rows
of the same inputs. The file is named after what the sleep filter changes in the rows, the tone mapping and the levels
(`.t<n>.rows`, `.t0m.rows`), so the two 1-bit filters share one. `SleepPictures::pick()` removes the caches in `/sleep`
and `/.sleep` whose picture is gone, a few at each sleep; a book's cover caches go with its cache folder.
