#pragma once

#include <Epub/BookFonts.h>
#include <SdCardFamilyLookups.h>
#include <SdCardFontManager.h>
#include <SdCardFontRegistry.h>

#include <functional>
#include <string>

#include "LanguageFontChoice.h"
#include "ReaderFontSizes.h"

namespace indic {
struct ScriptInfo;
}

class GfxRenderer;

/// Facade that owns the SD card font registry, manager, and resolver logic.
/// Hides implementation details behind a single begin() + ensureLoaded() API.
class SdCardFontSystem {
 public:
  SdCardFontSystem() = default;
  SdCardFontSystem(const SdCardFontSystem&) = delete;
  SdCardFontSystem& operator=(const SdCardFontSystem&) = delete;
  /// begin() has run: the SD families can be read from the card. The boot straight into USB Transfer skips it.
  bool ready() const { return ready_; }
  /// Installs the hooks the fonts need. Call once during setup. It reads nothing from the card: the families' names are
  /// read when first asked for (registry()), and a book reads only the families it draws (findFamily()).
  ///
  /// SD font payloads are loaded lazily on reader entry (ensureLoaded*) and
  /// should be unloaded when leaving reader activities.
  void begin(GfxRenderer& renderer);
  /// At an activity change, under its exclusive render lock: drops the families read by name when an install has
  /// changed the card since or there are more than a book asks for (SdCardFamilyLookups::release()), and what a card
  /// error left unread, to be asked for again.
  void releaseFamilies();
  /// A family of that name is on the card, or the open book's (see findFamily()).
  bool hasFamily(const char* name) const { return findFamily(name) != nullptr; }
  /// A .cpfont family of that name is on the card: it has the font area to itself, so no other is loaded beside it.
  bool drawsAlone(const char* name) const {
    const SdCardFontFamilyInfo* family = findFamily(name);
    return family && !family->ttf();
  }

  /// Set the EPUB language used to select a matching regional Noto CJK sibling, or the Noto family of an Indic script.
  /// It never changes the persisted font setting. It is the language of the book whose fonts are loaded: set and
  /// cleared where a book open loads them (ReaderActivity), and kept past the reader's exit, whose last draw
  /// (restoreCurrentPageToBufferIfPreRendered) still resolves the book's family: cleared first, a Chinese book's
  /// page was redrawn in a built-in face, a box per character (X3, 2026-10-27).
  /// `rightToLeft`: the book's spine says its pages run that way. No font asks; it is kept with the language because
  /// the two decide which reading profile is the book's default (bookReaderSettings()), and that has the book's font.
  ///
  /// Nothing here is guarded, so who may call this, clearReaderLanguage() and setReaderLanguagePending() is fixed:
  /// - the loop task, for a book it opens (ReaderActivity::onEnter(), without the RenderLock) or draws once more for
  ///   the sleep screen (EpubReaderActivity::drawCurrentPageToBuffer()), both through setReaderLanguageBeforeLoad()
  ///   (BookReaderSettings.h) first;
  /// - openUiBookFonts() (main.cpp), under the RenderLock and mostly on the render task, but only while a screen
  ///   outside the reader that draws book text is current: syncUiBookFonts() ends that before the next screen's
  ///   onEnter(), under the lock ActivityManager changes screens with.
  /// A caller outside these could change the string while the other task reads it.
  void setReaderLanguage(const std::string& language, bool rightToLeft);
  void clearReaderLanguage();
  /// The main part of the language setReaderLanguage() was given (language_tag::primaryOf()), "" where that is longer
  /// than one can be, and its direction; "" and false after the other two.
  const std::string& readerLanguage() const { return readerLanguage_; }
  bool readerRightToLeft() const { return readerRightToLeft_; }
  /// The open book's language is not known yet: a first open learns it from the load that builds book.bin, and a later
  /// one of a book with a metadata sidecar from the load that reads that, where a reading profile is the default for a
  /// language (setReaderLanguageBeforeLoad). While a Noto CJK, Indic, Arabic, Hebrew or Myanmar family is installed,
  /// which the language may pick (effectiveReaderFamily, selectLanguageFamily), the book's font waits for it
  /// (waitsForReaderLanguage) rather than install one face and then another. It waits too while the language could
  /// decide the book's reading profile (BookReaderSettings::profileAwaitsLanguage).
  void setReaderLanguagePending();
  bool readerLanguagePending() const { return readerScript_.cjkRegion == ReaderCjkRegion::Pending; }
  bool waitsForReaderLanguage() const;

  /// A Chinese, Japanese, Korean, Indic, Arabic-script, Hebrew-script or Myanmar-script book (by its language) whose
  /// reader font has none of its script is drawn in an installed Noto family of the book's region or script instead:
  /// NotoSerif<R> or NotoSans<R> (R: JP, SC, TC, KR, Hebrew, Myanmar, or an Indic script's name; an Arabic-script book:
  /// NotoSansArabic or NotoNaskhArabic), the sans first for a font named Sans. An Indic, Arabic-script or Myanmar
  /// book is drawn in the TrueType one also when the reader's font is a .cpfont family with the letters, which cannot
  /// shape them (LanguageFontChoice). Decided at book open for the font the book takes from the settings (`family`: the
  /// global SD family, "" for a built-in one; nullptr when the book has a font of its own), from that font's file on
  /// the card; languageFamily() is "" when it draws the script, the book is in none of these scripts, or no such family
  /// is installed.
  void selectLanguageFamily(const char* family);
  const char* languageFamily() const { return languageFamily_.c_str(); }
  // Whether selectLanguageFamily(family) would choose one for the open book. Selects nothing; reads that font's file.
  bool languageFamilyStandsInFor(const char* family) const {
    return !languageFamilyFor(family, readerScript_).chosen.empty();
  }
  // The family selectLanguageFamily() would have taken for the open book's script and found no install of: the one it
  // tries first ("NotoSansDevanagari", "NotoNaskhArabic", "NotoSerifSC"), or the other when a download of that one
  // would replace the reader's own files; "" when the book needs none, the reader's font draws its script, a family of
  // it is installed, or the book's own body family (selectBookFamilies) draws it. Of a shaped script the TrueType one,
  // also while a .cpfont family draws the letters.
  // What the book's open offers to download (BookPackOffer). Reads that body family's character map: once a book open.
  const char* missingLanguageFamily() const;
  // The same with no book open, for a book in `language` that the reader's `family` ("" for a built-in font) would
  // draw: the family it lacks, "" for none. Its sans family, the smaller of a script's two, whichever style a book
  // would ask for first. What the interface language's offer takes along (UiLanguagePacks).
  std::string familyMissingFor(const std::string& language, const char* family) const;

  /// The families of a book, loaded read-only for UI screens: only when the glyph store holds them as a set already
  /// (SdCardFontManager::openTtfFamiliesReadOnly). False, nothing loaded, otherwise or when the first is no TrueType.
  bool openReadOnly(GfxRenderer& renderer, const char* const* familyNames, uint8_t count, uint8_t pointSize,
                    uint8_t weight);
  /// The first family loaded: the reader's, or what openReadOnly() opened; "" when none is.
  const std::string& loadedFamily() const { return manager_.currentFamilyName(); }

  /// The family the reader loads and resolves for `configuredFamily`: its regional Noto CJK sibling for the book's
  /// language when that is installed, else the family itself. ensureSdFontLoadedForPath() and resolveSdCardFontId()
  /// both go through it, so the face loaded is the face the layout asks for.
  std::string effectiveReaderFamily(const char* configuredFamily) const;

  /// The family that draws the characters a book's own font lacks (the Backup Font setting), to load beside
  /// `bodyFamily` ("" for a built-in one): "" when none is chosen or it is not a TrueType or OpenType family on the
  /// card, and when it is the body's own. ensureLoaded() leaves it out beside a .cpfont body.
  std::string backupFamilyBeside(const char* bodyFamily) const;

  /// Ensure the correct SD font family is loaded for an explicit family + size.
  /// Used when the reader type determines which settings field to consult.
  /// onColdLoad (if set) fires only when the font has to be written to the flash
  /// partition (genuine first load) — callers use it to show a "loading font" popup.
  void ensureLoaded(GfxRenderer& renderer, const char* familyName, uint8_t pointSize, uint8_t weight,
                    const std::function<void()>& onColdLoad = {}, FlashCachePolicy policy = FlashCachePolicy::ReadWrite,
                    BuildArena* arena = nullptr) {
    ensureLoaded(renderer, &familyName, 1, pointSize, weight, onColdLoad, policy, arena);
  }
  /// The same for families drawn together, the body's first ("" or a name not on the card is left out): TrueType
  /// families share one glyph store (SdCardFontManager::loadTtfFamilies); a .cpfont family first is loaded alone.
  /// Kept as loaded only while they are the same families from the same files.
  /// With no family for the body, a built-in font draws it and the others are loaded at the size that font is drawn at.
  /// `weight`: the Font Weight step TrueType families are drawn at (docs/design/font-weight.md). Bitmap fonts have
  /// none, a built-in body font among them, and the families beside that one are drawn without it too.
  void ensureLoaded(GfxRenderer& renderer, const char* const* familyNames, uint8_t count, uint8_t pointSize,
                    uint8_t weight, const std::function<void()>& onColdLoad = {},
                    FlashCachePolicy policy = FlashCachePolicy::ReadWrite, BuildArena* arena = nullptr);

  /// Load a family only to show it on screen. A family already present in the
  /// flash partition is still mmap'd from there; anything else is read straight
  /// from SD and the partition is left untouched. The font selection list uses
  /// this so moving the cursor cannot erase and rewrite the partition per row.
  /// `family` is the caller's: it need not outlast the call, and is not kept.
  void ensureLoadedForPreview(GfxRenderer& renderer, const SdCardFontFamilyInfo& family, uint8_t pointSize,
                              BuildArena* arena = nullptr);

  /// The sizes the reader offers for a family; "" or a name not on the card gives the built-in
  /// ladder, which is what the reader falls back to. Every reader of a stored size snaps it
  /// through this list (see ReaderSizeList).
  ReaderSizeList sizeListFor(const char* familyName) const;
  /// The same for a family that was read already.
  static ReaderSizeList sizeListOf(const SdCardFontFamilyInfo& family);
  /// sizeListFor() for a font only shown as a choice: its family is not kept, so going round all the fonts in the
  /// reader bars holds none of them. A TrueType or OpenType family is not read at all.
  ReaderSizeList sizeListOfChoice(const char* familyName) const;

  /// Resolve an SD card font ID from family name + stored point size: the ID that renders that
  /// family at sizeListFor(familyName).snap(pointSize), whether the face itself or its scaled
  /// alias. Returns 0 if the family is not loaded or that size was not prepared by
  /// ensureLoaded(). Used by CrossPointSettings::getReaderFontId().
  int resolveFontId(const char* familyName, uint8_t pointSize) const;
  /// The same for a family that was read already.
  int resolveFontId(const SdCardFontFamilyInfo& family, uint8_t pointSize) const;
  /// The size a font ID resolveFontId() gave is drawn at; 0 for any other ID.
  uint8_t pointSizeOf(const int fontId) const { return manager_.pointSizeOf(fontId); }

  /// Unload any currently loaded SD font family, freeing its heap (intervals,
  /// kern/ligature tables, glyph cache — typically 24-60KB). The registry is
  /// preserved so the font can be reloaded on next ensureLoaded() call.
  void unload(GfxRenderer& renderer);
  // A TTF body font's native sizes, for the reader's size ladder (FontSizeLadder::setNative).
  std::optional<SdCardFontManager::NativeSizes> ttfNativeSizes(const int bodyFontId) const {
    return manager_.ttfNativeSizes(bodyFontId);
  }

  /// What the loaded TrueType families give up while an image decodes (the reader's memory ladder, see
  /// ImageMemoryLadder): what their misses hold, or all of it until resumeTtf(). SdCardFontManager has the rules.
  bool ttfLoaded() const { return manager_.ttfLoaded(); }
  /// The loaded TrueType set and its families' names, for the serial test API (CMD:TTF). Only under RenderLock.
  TtfFontSet* ttfSet() const { return manager_.ttfSet(); }
  /// Makes room in the loaded set's glyph store (SdCardFontManager::makeTtfRoom). Only under RenderLock.
  bool makeTtfRoom(FlashGlyphStore::Budget budget, const std::function<void()>& onBusy) {
    return manager_.makeTtfRoom(budget, onBusy);
  }
  /// An Idle step of the loaded set's glyph store would do work: room to make, or its use counts to take. Only under
  /// RenderLock.
  bool ttfNeedsIdleRoom() const { return manager_.ttfNeedsIdleRoom(); }
  /// A chapter's build would first make room in the glyph store (makeTtfRoom, Budget::Open). Only under RenderLock.
  bool ttfNeedsOpenRoom() const { return manager_.ttfNeedsOpenRoom(); }
  uint8_t ttfFamilyCount() const { return manager_.ttfFamilyCount(); }
  const std::string& ttfFamilyName(const uint8_t family) const { return manager_.ttfFamilyName(family); }
  uint32_t releaseTtfMissMemory() { return manager_.releaseTtfMissMemory(); }
  bool releaseTtfStyleMapping() { return manager_.releaseTtfStyleMapping(); }
  uint32_t ttfMissMemoryBytes() const { return manager_.ttfMissMemoryBytes(); }
  bool suspendTtf(GfxRenderer& renderer) { return manager_.suspendTtf(renderer); }
  /// The suspended families loaded again, found by name, under the same font IDs. False, none loaded, when they
  /// cannot be.
  bool resumeTtf(GfxRenderer& renderer);

  /// Publisher Fonts in `mode` (CrossPointSettings::PUBLISHER_FONTS) for the book cached at `cachePath`, whose body
  /// is otherwise drawn in `readerFamily` ("" for a built-in font): the families BookFonts copied out of it become
  /// the book's, drawn like families on the card while that book is open. Body Text and All Text take its body family
  /// as the book's font; Accents and All Text add its accent families beside whatever draws the body, a built-in font
  /// or a TrueType family, which then share the glyph store. Beside a .cpfont family, which has the font area to
  /// itself, the accent families are left out. An empty `cachePath` forgets them.
  ///
  /// Where the reader's font is a regional Noto CJK family, the other one of its region (cjkCounterpart()) draws what
  /// the book asks for in the other style, as the built-in Serif and Noto Sans do for each other: Gothic signs and
  /// letters in a Mincho novel. It takes the first accent place the book's own families leave, when it is installed
  /// and the book's body is not in that style.
  void selectBookFamilies(const std::string& cachePath, uint8_t mode = 0, const char* readerFamily = "");
  /// The book's body family's name while it is the reader's font for the book, else "", for ensureLoaded() and
  /// resolveFontId(). A book family's name starts with "book:", which no family directory can, so it never shadows
  /// a family on the card.
  const char* bookFamilyName() const { return bookBody_.name.c_str(); }
  /// The book's accent family `n`'s name (the most used first, then the reader font's counterpart) while it is selected
  /// and not left out (see limitBookAccents()), else "".
  const char* accentFamilyName(const uint8_t n) const {
    if (n >= BookFonts::kMaxAccents || n >= accentLimit_) return "";
    return n == counterpartAt_ ? counterpart_.c_str() : bookAccents_[n].name.c_str();
  }
  /// The book's accent families loaded beside its body.
  uint8_t bookAccentsLoaded() const;
  /// The memory ladder's FewerFamilies step (ImageMemoryLadder): the book keeps its first `accents` accent families,
  /// the most used, from its next load on, and for as long as the font settings it is read with stay as they are
  /// (BookFonts::accentLimit), so a restart does not fail the same way again.
  void limitBookAccents(uint8_t accents);
  /// The book's body family name when it belongs to the book cached at `cachePath`, else "".
  const char* bookFamilyNameFor(const std::string& cachePath) const {
    return cachePath == bookCachePath_ ? bookFamilyName() : "";
  }
  /// The book's accent family `n`'s name, when it belongs to the book cached at `cachePath`, else "".
  const char* accentFamilyNameFor(const std::string& cachePath, const uint8_t n) const {
    return cachePath == bookCachePath_ ? accentFamilyName(n) : "";
  }
  /// The families BookFonts found in the book cached at `cachePath`, while it is selected in a mode that lays its
  /// blocks out in them (Accents, All Text); else nullptr.
  const BookFonts::Families* bookFontFamiliesFor(const std::string& cachePath) const;

  /// Access the registry (e.g. for settings UI to enumerate available fonts). Its names are read from the card when
  /// first asked for.
  SdCardFontRegistry& registry() { return registry_; }
  const SdCardFontRegistry& registry() const { return registry_; }

 private:
  bool ready_ = false;
  // A family on the card, or one of the book's.
  const SdCardFontFamilyInfo* findFamily(const char* name) const;
  // ensureLoaded() for the `count` families found, drawn at `targetPt`.
  void loadFamilies(GfxRenderer& renderer, const SdCardFontFamilyInfo* const* families, uint8_t count, uint8_t targetPt,
                    uint8_t weight, const std::function<void()>& onColdLoad, FlashCachePolicy policy,
                    BuildArena* arena);
  // Reads a book family's directory as a family directory on the card, named "book:<name>"; else empties `family`.
  void scanBookFamily(SdCardFontFamilyInfo& family, const std::string& name, const std::string& dir);

  enum class ReaderCjkRegion {
    None,
    Pending,  // an open, before the load that reads the language (setReaderLanguagePending)
    Japanese,
    SimplifiedChinese,
    TraditionalChinese,
    Korean,
    ChineseAmbiguous,
  };

  // The region of a regional Noto CJK family ("NotoSans" or "NotoSerif" + JP/SC/TC/KR) and its stem; None otherwise.
  static ReaderCjkRegion familyRegion(const std::string& family, std::string& stem);
  // The other of a region's two Noto CJK families ("NotoSansJP" for "NotoSerifJP"), and in `generic` the CSS family it
  // stands for (CssFontFamily::kSerif, kSansSerif); "" for any other family.
  static std::string cjkCounterpart(const std::string& family, uint32_t& generic);
  // Whether `family` is "NotoSans" or "NotoSerif" + the name of an Indic script.
  static bool isIndicFamily(const std::string& family);
  // Whether `family` is "NotoSansArabic" or "NotoNaskhArabic".
  static bool isArabicFamily(const std::string& family);
  // Whether `family` is "NotoSansHebrew" or "NotoSerifHebrew".
  static bool isHebrewFamily(const std::string& family);
  // Whether `family` is "NotoSansMyanmar" or "NotoSerifMyanmar".
  static bool isMyanmarFamily(const std::string& family);
  struct LanguageFamily {
    std::string chosen;   // languageFamily()
    std::string missing;  // missingLanguageFamily(), before what else may draw the script; can come beside `chosen`
    uint32_t probe = 0;   // a character of the script
  };
  // The script a language is written in, of those a Noto family is picked for: a CJK region, or one of the others.
  struct LanguageScript {
    ReaderCjkRegion cjkRegion = ReaderCjkRegion::None;
    const indic::ScriptInfo* indic = nullptr;
    bool arabic = false;
    bool hebrew = false;
    bool myanmar = false;
  };
  static LanguageScript scriptOf(const std::string& language);
  // selectLanguageFamily()'s choice, for a book in `script` (LanguageFontChoice). Of the script's two families it
  // prefers the style of `family`, by its name; with `preferSans` always the sans one.
  LanguageFamily languageFamilyFor(const char* family, const LanguageScript& script, bool preferSans = false) const;
  // What the card holds under the name of a Noto family.
  LanguageFontChoice::Held heldAs(const std::string& name) const;
  // Whether `family`'s regular file maps `codepoint`; true too when the file cannot be read, which keeps the font.
  static bool familyMapsCodepoint(const SdCardFontFamilyInfo& family, uint32_t codepoint);

  std::string readerLanguage_;
  bool readerRightToLeft_ = false;
  LanguageScript readerScript_;        // the open book's
  std::string languageFamily_;         // selectLanguageFamily()
  std::string missingLanguageFamily_;  // selectLanguageFamily(): none installed that draws the script as it should
  uint32_t missingLanguageProbe_ = 0;  // a character of its script
  uint32_t languageFamilyKey_ = 0;     // what it was decided for: the reader's font, the region or script and the fonts
                                       // on the card (SdCardFontRegistry::generation()); 0: nothing
  SdCardFontRegistry registry_;
  SdCardFamilyLookups lookups_{registry_};
  SdCardFontManager manager_;
  SdCardFontFamilyInfo bookBody_;                             // the book's body family; empty name: none
  SdCardFontFamilyInfo bookAccents_[BookFonts::kMaxAccents];  // the book's accent families; empty name: none
  std::string bookCachePath_;                                 // the book they were selected for
  BookFonts::Families bookFonts_;                             // what that book holds
  uint8_t bookMode_ = 0;                                      // the mode they were selected in
  bool bookBesideCpfont_ = false;                             // the reader's font was a .cpfont family then
  uint32_t bookSettingsKey_ = 0;                              // the mode and the reader's family, hashed
  uint8_t accentLimit_ = BookFonts::kMaxAccents;              // the accent families the book keeps
  // The reader font's other style on the card (selectBookFamilies()), "" for none, and the accent place it has among
  // the book's families, kMaxAccents for none.
  std::string counterpart_;
  uint8_t counterpartAt_ = BookFonts::kMaxAccents;
};
