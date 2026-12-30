#pragma once

#include <string>

#include "SdCardFontSystem.h"

struct BookReaderSettings;

class GfxRenderer;

// Global SD card font system instance (defined in main.cpp).
extern SdCardFontSystem sdFontSystem;

// Ensure the correct SD card font family is loaded for the given book path.
// Defined in main.cpp.
// Publisher Fonts: an EPUB whose embedded fonts have not been examined yet (bookFontsPendingForPath) keeps the
// font that is loaded while waitForBookFonts holds, so the family the setting replaces is not installed first;
// the reader examines them while the book opens and calls again with waitForBookFonts false. The same holds while the
// book's language is pending and could pick a regional Noto CJK or Indic family
// (SdCardFontSystem::waitsForReaderLanguage) or the book's reading profile (BookReaderSettings::profileAwaitsLanguage).
extern void ensureSdFontLoadedForPath(const char* path, bool waitForBookFonts = true);

// Book text outside the reader (Home, the Library, book information, the bookmark and reading-stats lists): while such
// a screen is current (`bookText`), the glyph store's set of the last book opened is open read-only, when it has CJK,
// so its titles draw in that font behind the UI faces (CjkUiFonts::setReaderFont). Never installed or wiped from
// here; closed again on any other screen, and taken over by a reader (`reader`). ActivityManager calls it on every
// change of the current activity. Defined in main.cpp.
extern void syncUiBookFonts(bool bookText, bool reader);

// The glyph_miss lender for book-text screens: lends the secondary framebuffer to the pass's TrueType misses
// (black-and-white, single-buffer fast diff) when the heap could not hold their `bytes` with room to spare, until the
// frame is pushed. Defined in SdCardFontSystem.cpp.
class BuildArena;
BuildArena* lendFramebufferForGlyphs(size_t bytes);

// True when the EPUB at `path` is to be drawn in its embedded body font (Publisher Fonts on, the book's own
// style in use, no font family chosen for it) and BookFonts has not examined it yet. Sets
// `profileAwaitsLanguage` for an EPUB: whether the answer may be another once the book's language is known
// (BookReaderSettings::profileAwaitsLanguage). Defined in main.cpp.
extern bool bookFontsPendingForPath(const char* path, bool* profileAwaitsLanguage = nullptr);

// Unload any loaded SD font payload (heap reclamation). Safe no-op when none
// is loaded. Defined in main.cpp.
extern void unloadSdFontIfLoaded();

// Resolve the SD card font ID for the given family name and stored point size.
// Returns 0 if no SD font with that family name and size is currently loaded.
// Free function (not stored as a callback in CrossPointSettings) so the linker
// can resolve it directly without runtime indirection.
int resolveSdCardFontId(const char* familyName, uint8_t pointSize);

// Trampolines used by the dynamic font-family SettingInfo. They walk
// sdFontSystem's registry on each call to translate between
// (built-in index | built-in count + SD index) and the appropriate
// CrossPointSettings field (fontFamily vs sdFontFamilyName).
// Signatures match SettingInfo::ValueGetterFn / ValueSetterFn so they can
// be wired directly into a DynamicEnum SettingInfo without further indirection.
uint16_t fontFamilyDynamicGetter(const void* ctx);
void fontFamilyDynamicSetter(void* ctx, uint16_t value);

// The same options for one book's own font (BookReaderOverrides): the option its overrides name, -1 when it has none
// and follows the setting (or names an SD family no longer on the card); and the overrides that name an option, a
// built-in family or an SD one, the other cleared. Shared by the reader menu's font row and the reader bars' Layout
// tab.
int fontFamilyOptionForOverrides(int8_t builtinOverride, const std::string& sdOverride);
// The option of the base's font (BookReaderSettings): its card family when that is on the card, else its built-in one.
uint16_t fontFamilyOptionForBase(const BookReaderSettings& settings);
// Leaves the overrides as they are when the card does not give the family's name.
void fontFamilyOverridesForOption(uint16_t value, int8_t& builtinOverride, std::string& sdOverride);
// The SD family an option names, "" for a built-in one: what SdCardFontSystem::sizeListFor takes.
std::string fontFamilyOptionSdName(uint16_t value);

// Returns the total number of font-family options currently available
// (BUILTIN_FONT_COUNT + number of discovered SD families). Used by the
// font-family rows and to bound cycling.
uint16_t fontFamilyOptionCount();
// False until SD-font discovery has run: then only the built-in families are listed, and an index
// or name means something else than it does once the card's families are known. The boot straight
// into USB Transfer skips discovery (that screen uses built-in UI fonts and reboots on exit).
bool fontFamilyOptionsKnown();

// Returns the localized label for option index `i`. For built-in indices
// (< BUILTIN_FONT_COUNT) this returns the I18N string; for SD indices it
// returns the family name from sdFontSystem.registry().
#include <string>
std::string fontFamilyOptionLabel(uint16_t i);

// Trampolines for the reader font-size row. The row stores a point size and the settings UI deals in
// option indices; both directions go through the size list of the selected family
// (SdCardFontSystem::sizeListFor).
uint16_t fontSizeDynamicGetter(const void* ctx);
void fontSizeDynamicSetter(void* ctx, uint16_t index);

// Options for the same row: the sizes the selected family offers, read when asked, so the list
// follows a family chosen while the screen is open.
uint16_t fontSizeOptionCount(const void* ctx);
std::string fontSizeOptionLabel(const void* ctx, uint16_t index);

// The Backup Font row: option 0 is the built-in Noto Sans, the rest the card's .ttf/.otf families
// (SdCardFontRegistry::outlineName()), stored by name (CrossPointSettings::backupFontFamilyName).
uint16_t backupFontDynamicGetter(const void* ctx);
void backupFontDynamicSetter(void* ctx, uint16_t value);
uint16_t backupFontOptionCount(const void* ctx);
std::string backupFontOptionLabel(const void* ctx, uint16_t index);

// The SD family a book is drawn with: "" when it has a built-in family of its own, its own SD family when it has
// one, otherwise the Publisher Fonts body family or the base's (BookReaderSettings). Points into `settings` or
// SETTINGS, so use it before either changes.
const char* bookSdFontFamily(const BookReaderSettings& settings);
