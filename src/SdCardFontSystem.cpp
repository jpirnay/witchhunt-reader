#include "SdCardFontSystem.h"

#include <ArabicScripts.h>
#include <BuildArena.h>
#include <Epub/BookFonts.h>
#include <Epub/LanguageTag.h>
#include <Epub/css/CssStyle.h>
#include <FlashArea.h>
#include <FlashAreaRegion.h>
#include <GfxRenderer.h>
#include <GlyphProvider.h>
#include <I18n.h>
#include <IndicScripts.h>
#include <Logging.h>
#include <Memory.h>
#include <MyanmarScript.h>
#include <SdCardFont.h>
#include <ttf/TtfFace.h>
#include <ttf/TtfFamily.h>
#include <ttf/TtfFont.h>

#include <climits>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "BookReaderSettings.h"
#include "CjkUiFonts.h"
#include "CrossPointSettings.h"
#include "HyphenationPacks.h"
#include "SdCardFontGlobals.h"
#include "SerialTestApi.h"
#include "activities/RenderLock.h"

static_assert(CrossPointSettings::FONT_SIZE_RUNGS[CrossPointSettings::FONT_SIZE_RUNG_COUNT - 1].points <=
                  TtfFont::kMaxPointSize,
              "TtfFont plans its scratch block for the largest reader size");

namespace {

// Between glyphs and install chunks: a hostile glyph can take most of a second, and an install
// several seconds, all under RenderLock. A tick's sleep every 200 ms lets the idle task run.
void ttfYield() {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (now - last < 200) return;
  last = now;
  vTaskDelay(1);
}

// What a TrueType miss may have when the heap cannot hold its memory (the built-in fonts' page caches, rebuilt by the
// next prewarm), and the set whose misses' memory goes back with RenderLock. Set in begin().
GfxRenderer* ttfRenderer = nullptr;
SdCardFontSystem* ttfSystem = nullptr;

bool ttfReclaim() {
  if (!ttfRenderer) return false;
  if (ttfRenderer->releaseFontCaches()) return true;
  // On C3, a standing lend (BLE remote) holds the secondary framebuffer and ~20 KB of heap;
  // reclaiming it frees the heap needed for TTF rasterizer scratch. BLE restarts once the page settles.
  return !ttfRenderer->hasSecondaryBuffer() && ttfRenderer->reclaimSecondaryBuffer();
}

uint32_t ttfNowMs() { return millis(); }
// A page's glyph uses count once: in its black-and-white pass, the first of its passes.
bool ttfCountsDraw() { return ttfRenderer && ttfRenderer->getRenderMode() == GfxRenderer::BW; }
// The glyph store leaves the pages of the largest stored hyphenation trie free beside it: on the C3 a book's trie is
// mapped from the same flash while the store is open.
uint32_t ttfReservedMapPages() { return HyphenationPacks::triePagesToKeep(); }

// A render pass's glyph misses outside the reader draw in the secondary framebuffer, lent on the first one that needs
// a scratch block (glyph_miss::LendScope, ActivityManager) and given back as the frame is about to be pushed
// (GfxRenderer's before-push hook), or as the pass releases the RenderLock when it pushes nothing. The lend is the
// screens' black-and-white one (HomeActivity, the font selector): RED is seeded with the displayed frame while the
// secondary still holds it. The return seeds the secondary from the finished frame and arms the next FAST to diff
// against RED: the push runs with both buffers (held through it, the X3's HALF was a 2.5 s full refresh), and fast
// refresh survives. Nothing of the heap is taken.
std::optional<BuildArena> glyphLend;

void returnGlyphLend() {
  if (!glyphLend || !ttfRenderer) return;
  glyph_miss::regionReturned(&*glyphLend);
  glyphLend.reset();
  ttfRenderer->returnSecondaryBuffer();  // cannot fail: the region never entered the heap
  ttfRenderer->setSingleBufferFastDiff(false);
}

// A section build's end: every shaping face, and the plans each keeps, go back to the heap (ShapingFace).
void ttfReleaseShapingFaces() {
  if (ttfSystem && ttfSystem->ttfSet()) ttfSystem->ttfSet()->releaseShapingFaces();
}

void ttfPassEnded() {
  // What shaped UI text kept for the pass first: the string it shaped last, and a shaping face it made (with its
  // plans).
  GfxRenderer::endUiTextPass();
  if (ttfSystem) ttfSystem->releaseTtfMissMemory();
  returnGlyphLend();
}

// Lists a TTF family only when the glyph store can install it, in flash mode or, larger, in SD mode.
bool ttfFamilyFits(const uint32_t* fileBytes, const uint32_t* sdBytes, const uint8_t count) {
  // While the store is open its mappings hide the budget an install would get: the load decides then.
  if (FlashAreaRegion::liveFontAreaMappings() != 0) return true;
  // No area (emergency mode): no family fits. The boot log said so once ([FLA]); FlashAreaRegion::begin() would log
  // an error for every TTF family on the card, at every boot.
  if (!FlashArea::get()) return false;
  FlashAreaRegion flash;
  return flash.begin() && ttf::fitsStore(fileBytes, sdBytes, count, flash.size(), flash.freeMapPages());
}

}  // namespace

BuildArena* lendFramebufferForGlyphs(const size_t bytes) {
  if (!ttfRenderer || glyphLend || !ttfRenderer->hasSecondaryBuffer()) return nullptr;
  // Only when the heap needs it: a lend can cost the X3 a slower refresh (a 2.55 s HALF where the chapter list took
  // 1-1.3 s, and a wait for the last refresh to finish). A miss the heap holds with kLendFloor to spare stays there:
  // the chapter list, the Library and Book Info (~50 KB free); the reader menu (~39 KB) lends.
  static constexpr size_t kLendFloor = 24 * 1024;
  const size_t freeBytes = esp_get_free_heap_size();
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  if (freeBytes >= bytes + kLendFloor && largest >= bytes) return nullptr;
  ttfRenderer->syncRedRamFromFrameBuffer();  // the displayed frame, while the secondary still holds it
  size_t size = 0;
  uint8_t* const region = ttfRenderer->borrowSecondaryBuffer(&size);
  if (!region) return nullptr;
  glyphLend.emplace(region, size);
  if (!glyphLend->valid()) {
    glyphLend.reset();
    ttfRenderer->returnSecondaryBuffer();
    return nullptr;
  }
  ttfRenderer->setSingleBufferFastDiff(true);
  LOG_DBG("SDFS", "Lent the secondary framebuffer to the pass's glyph misses (%u bytes, free=%lu)",
          static_cast<unsigned>(size), static_cast<unsigned long>(esp_get_free_heap_size()));
  return &*glyphLend;
}

// Free-function resolver used by CrossPointSettings::getReaderFontId() and the reader.
// Resolved by the linker — no callback indirection stored in settings.
// It resolves the family the book's language asks for, the one ensureSdFontLoadedForPath() loaded; a font preview
// asks SdCardFontSystem::resolveFontId() for the family it shows.
int resolveSdCardFontId(const char* familyName, uint8_t pointSize) {
  return sdFontSystem.resolveFontId(sdFontSystem.effectiveReaderFamily(familyName).c_str(), pointSize);
}

// --- Font-family dynamic SettingInfo trampolines ---
//
// The font-family row (SettingsList.h) is built at every walk over the settings, the one at boot among them, before
// sdFontSystem.begin() runs. It holds none of the card's families, but these stateless trampolines, which consult
// sdFontSystem at every call.

// The options are counted and labelled by the families' names alone (SdCardFontRegistry::name()), which are read once:
// the reader menu and the reader bars build their font rows at every open. A name the card does not give (a read error
// past the page of them that is held) is empty, and an option without one is not stored.
namespace {
// The option of the SD family called `name`, or -1 when there is none of that name on the card (removed?).
int sdFamilyOption(const char* name) {
  if (!name || name[0] == '\0') return -1;
  const int index = sdFontSystem.registry().nameIndex(name);
  return index < 0 ? -1 : CrossPointSettings::BUILTIN_FONT_COUNT + index;
}

// The option a font shows as: the SD family `sdName` when it is on the card, else the built-in `builtin`.
uint16_t familyOption(const char* sdName, const uint8_t builtin) {
  const int sd = sdFamilyOption(sdName);
  if (sd >= 0) return static_cast<uint16_t>(sd);
  return builtin < CrossPointSettings::BUILTIN_FONT_COUNT ? builtin : CrossPointSettings::SERIF;
}
}  // namespace

uint16_t fontFamilyDynamicGetter(const void* /*ctx*/) {
  return familyOption(SETTINGS.sdFontFamilyName, SETTINGS.fontFamily);
}

uint16_t fontFamilyOptionForBase(const BookReaderSettings& settings) {
  return familyOption(settings.baseSdFontFamily(), settings.baseFontFamily());
}

int fontFamilyOptionForOverrides(const int8_t builtinOverride, const std::string& sdOverride) {
  if (!sdOverride.empty()) return sdFamilyOption(sdOverride.c_str());
  return builtinOverride >= 0 && builtinOverride < CrossPointSettings::BUILTIN_FONT_COUNT ? builtinOverride : -1;
}

void fontFamilyOverridesForOption(const uint16_t value, int8_t& builtinOverride, std::string& sdOverride) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) {
    builtinOverride = static_cast<int8_t>(value);
    sdOverride.clear();
    return;
  }
  std::string name = fontFamilyOptionSdName(value);
  if (name.empty()) return;
  builtinOverride = -1;
  sdOverride = std::move(name);
}

std::string fontFamilyOptionSdName(const uint16_t value) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) return "";
  return sdFontSystem.registry().name(static_cast<uint16_t>(value - CrossPointSettings::BUILTIN_FONT_COUNT));
}

void fontFamilyDynamicSetter(void* /*ctx*/, uint16_t value) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) {
    SETTINGS.fontFamily = static_cast<uint8_t>(value);
    SETTINGS.sdFontFamilyName[0] = '\0';
    return;
  }
  const std::string name = fontFamilyOptionSdName(value);
  if (name.empty()) return;
  strncpy(SETTINGS.sdFontFamilyName, name.c_str(), sizeof(SETTINGS.sdFontFamilyName) - 1);
  SETTINGS.sdFontFamilyName[sizeof(SETTINGS.sdFontFamilyName) - 1] = '\0';
}

uint16_t fontFamilyOptionCount() {
  return static_cast<uint16_t>(CrossPointSettings::BUILTIN_FONT_COUNT + sdFontSystem.registry().nameCount());
}

bool fontFamilyOptionsKnown() { return sdFontSystem.ready(); }

std::string fontFamilyOptionLabel(uint16_t i) {
  if (i < CrossPointSettings::BUILTIN_FONT_COUNT) {
    static const StrId BUILTIN_LABELS[] = {StrId::STR_SERIF, StrId::STR_NOTO_SANS};
    return I18N.get(BUILTIN_LABELS[i]);
  }
  return fontFamilyOptionSdName(i);
}

// --- Font-size dynamic SettingInfo trampolines ---
//
// The row stores a point size, but the settings UI deals in option indices, and the options are
// the sizes the selected family offers -- so both directions go through that family's list.

uint16_t fontSizeDynamicGetter(const void* /*ctx*/) {
  return sdFontSystem.sizeListFor(SETTINGS.sdFontFamilyName).indexOf(SETTINGS.fontPointSize);
}

void fontSizeDynamicSetter(void* /*ctx*/, const uint16_t index) {
  const ReaderSizeList sizes = sdFontSystem.sizeListFor(SETTINGS.sdFontFamilyName);
  if (index < sizes.count) SETTINGS.fontPointSize = sizes.points[index];
}

uint16_t fontSizeOptionCount(const void* /*ctx*/) { return sdFontSystem.sizeListFor(SETTINGS.sdFontFamilyName).count; }

std::string fontSizeOptionLabel(const void* /*ctx*/, const uint16_t index) {
  const ReaderSizeList sizes = sdFontSystem.sizeListFor(SETTINGS.sdFontFamilyName);
  return index < sizes.count ? fontPointSizeLabel(sizes.points[index]) : std::string();
}

// --- Backup Font dynamic SettingInfo trampolines ---

uint16_t backupFontDynamicGetter(const void* /*ctx*/) {
  // A family no longer on the card shows as the built-in font, which is what draws in its place.
  const char* const name = SETTINGS.backupFontFamilyName;
  return name[0] == '\0' ? 0 : static_cast<uint16_t>(1 + sdFontSystem.registry().outlineIndex(name));
}

void backupFontDynamicSetter(void* /*ctx*/, const uint16_t value) {
  const std::string name = value == 0 ? "" : sdFontSystem.registry().outlineName(static_cast<uint16_t>(value - 1));
  if (value != 0 && name.empty()) return;
  strncpy(SETTINGS.backupFontFamilyName, name.c_str(), sizeof(SETTINGS.backupFontFamilyName) - 1);
  SETTINGS.backupFontFamilyName[sizeof(SETTINGS.backupFontFamilyName) - 1] = '\0';
}

uint16_t backupFontOptionCount(const void* /*ctx*/) {
  return static_cast<uint16_t>(1 + sdFontSystem.registry().outlineCount());
}

std::string backupFontOptionLabel(const void* /*ctx*/, const uint16_t index) {
  if (index == 0) return tr(STR_NOTO_SANS);
  return sdFontSystem.registry().outlineName(static_cast<uint16_t>(index - 1));
}

const char* bookSdFontFamily(const BookReaderSettings& settings) {
  if (settings.own.fontFamilyOverride >= 0) return "";
  if (!settings.own.sdFontFamilyOverride.empty()) return settings.own.sdFontFamilyOverride.c_str();
  if (sdFontSystem.bookFamilyName()[0] != '\0') return sdFontSystem.bookFamilyName();  // Publisher Fonts
  return settings.baseSdFontFamily();
}

const SdCardFontFamilyInfo* SdCardFontSystem::findFamily(const char* name) const {
  if (!name || name[0] == '\0') return nullptr;
  if (bookBody_.name == name) return &bookBody_;
  for (const SdCardFontFamilyInfo& accent : bookAccents_) {
    if (accent.name == name) return &accent;
  }
  return lookups_.find(name);
}

void SdCardFontSystem::releaseFamilies() {
  registry_.forgetCutNames();
  // What stands in for a font without the book's script was decided without a family that could not be read.
  if (lookups_.unread()) languageFamilyKey_ = 0;
  lookups_.release();
}

void SdCardFontSystem::scanBookFamily(SdCardFontFamilyInfo& family, const std::string& name, const std::string& dir) {
  // The same style probe as a family on the card, and only when the font area can take it.
  if (!name.empty() && registry_.scanFamily(dir.c_str(), family) && family.ttf()) {
    family.name = "book:" + name;
    LOG_INF("SDFS", "Book font %s", family.name.c_str());
    return;
  }
  family.name.clear();
  std::vector<SdCardFontFileInfo>().swap(family.files);
}

void SdCardFontSystem::selectBookFamilies(const std::string& cachePath, const uint8_t mode, const char* readerFamily) {
  const SdCardFontFamilyInfo* reader = findFamily(readerFamily);
  const bool besideCpfont = reader && !reader->ttf();
  // The other style of the reader's font. A .cpfont family has none beside it, nor can be one.
  uint32_t counterpartGeneric = 0;
  std::string counterpart;
  if (reader && !besideCpfont && mode >= CrossPointSettings::PUBLISHER_FONTS_ACCENTS) {
    counterpart = cjkCounterpart(reader->name, counterpartGeneric);
    const SdCardFontFamilyInfo* other = findFamily(counterpart.c_str());
    if (!other || !other->ttf()) counterpart.clear();
  }
  // The settings an accent limit holds under: the mode and the reader's family, whose glyph store the accents share.
  const char* family = readerFamily ? readerFamily : "";
  const uint32_t settingsKey = glyphstore::fnv1a(family, strlen(family), glyphstore::fnv1a(&mode, 1));
  // Kept across the book's later opens in the same mode; anything else is read again, since the book may have been
  // examined since.
  if ((!bookBody_.name.empty() || !bookAccents_[0].name.empty()) && cachePath == bookCachePath_ && mode == bookMode_ &&
      besideCpfont == bookBesideCpfont_ && counterpart == counterpart_) {
    if (settingsKey != bookSettingsKey_) {
      bookSettingsKey_ = settingsKey;
      accentLimit_ = BookFonts::accentLimit(cachePath, settingsKey);  // another reader font: forgets the limit
    }
    return;
  }
  bookCachePath_ = cachePath;
  bookMode_ = mode;
  bookBesideCpfont_ = besideCpfont;
  counterpart_ = std::move(counterpart);
  counterpartAt_ = BookFonts::kMaxAccents;
  bookSettingsKey_ = settingsKey;
  accentLimit_ = cachePath.empty() ? BookFonts::kMaxAccents : BookFonts::accentLimit(cachePath, settingsKey);
  scanBookFamily(bookBody_, {}, {});
  for (SdCardFontFamilyInfo& accent : bookAccents_) scanBookFamily(accent, {}, {});
  bookFonts_ = {};  // what read() leaves alone stays "none"
  if (cachePath.empty()) return;
  std::string name;
  const bool body = mode == CrossPointSettings::PUBLISHER_FONTS_BODY || mode == CrossPointSettings::PUBLISHER_FONTS_ALL;
  if (BookFonts::read(cachePath, &name, &bookFonts_) == BookFonts::State::Family && body) {
    scanBookFamily(bookBody_, name, BookFonts::familyDir(cachePath));
  }
  if (mode < CrossPointSettings::PUBLISHER_FONTS_ACCENTS) return;
  for (uint8_t n = 0; n < BookFonts::kMaxAccents && bookFonts_.accents[n] != 0; ++n) {
    BookFonts::read(cachePath, &name, nullptr, n);
    if (bookBody_.name.empty() && besideCpfont) {
      LOG_INF("SDFS", "Accent font %s left out: the reader's font is a .cpfont family", name.c_str());
      continue;
    }
    scanBookFamily(bookAccents_[n], name, BookFonts::familyDir(cachePath, n));
  }
  // Not where the book's own font draws the body, nor where its body asks for that style: the reader's font stands for
  // it then.
  if (counterpart_.empty() || !bookBody_.name.empty() ||
      (bookFonts_.body & CssFontFamily::kGenericMask) == counterpartGeneric) {
    return;
  }
  for (uint8_t n = 0; n < BookFonts::kMaxAccents; ++n) {
    if (bookFonts_.accents[n] != 0) continue;
    bookFonts_.accents[n] = counterpartGeneric;
    counterpartAt_ = n;
    LOG_INF("SDFS", "%s draws the book's %s text", counterpart_.c_str(),
            counterpartGeneric == CssFontFamily::kSansSerif ? "sans-serif" : "serif");
    return;
  }
}

uint8_t SdCardFontSystem::bookAccentsLoaded() const {
  uint8_t loaded = 0;
  for (uint8_t n = 0; n < BookFonts::kMaxAccents; ++n) {
    const char* name = accentFamilyName(n);
    if (name[0] != '\0' && manager_.getFontId(name, manager_.currentPointSize()) != 0) ++loaded;
  }
  return loaded;
}

void SdCardFontSystem::limitBookAccents(const uint8_t accents) {
  if (bookCachePath_.empty() || accents >= accentLimit_) return;
  accentLimit_ = accents;
  BookFonts::setAccentLimit(bookCachePath_, bookSettingsKey_, accents);
  LOG_INF("SDFS", "Book keeps %u accent famil%s from now on", accents, accents == 1 ? "y" : "ies");
}

const BookFonts::Families* SdCardFontSystem::bookFontFamiliesFor(const std::string& cachePath) const {
  return !cachePath.empty() && cachePath == bookCachePath_ && bookMode_ >= CrossPointSettings::PUBLISHER_FONTS_ACCENTS
             ? &bookFonts_
             : nullptr;
}

bool SdCardFontSystem::resumeTtf(GfxRenderer& renderer) {
  if (!manager_.ttfSuspended()) return manager_.ttfLoaded();
  if (SerialTestApi::takeReloadRefusal()) {
    // A test build's CMD:HEAP:REFUSE: the set does not come back, as when the heap is too short for it.
    LOG_INF("SDFS", "TTF set reload refused (CMD:HEAP:REFUSE)");
    manager_.unloadAll(renderer);
    return false;
  }
  const SdCardFontFamilyInfo* families[SdCardFontManager::kMaxTtfFamilies] = {};
  for (uint8_t f = 0; f < manager_.ttfFamilyCount(); ++f) {
    families[f] = findFamily(manager_.ttfFamilyName(f).c_str());
    if (!families[f]) {
      manager_.unloadAll(renderer);  // gone since: the reader loads what is there
      return false;
    }
  }
  return manager_.resumeTtf(families, renderer);
}

void SdCardFontSystem::unload(GfxRenderer& renderer) {
  manager_.unloadAll(renderer);
  selectBookFamilies({});  // the reader is closing; its next open selects again
}

ReaderSizeList SdCardFontSystem::sizeListFor(const char* familyName) const {
  const SdCardFontFamilyInfo* family = findFamily(familyName);
  // None, or not on the card: the reader draws a built-in family.
  return family ? sizeListOf(*family) : ReaderSizeList::builtin();
}

ReaderSizeList SdCardFontSystem::sizeListOf(const SdCardFontFamilyInfo& family) {
  if (family.ttf()) return ReaderSizeList::native();  // drawn natively at every size
  uint8_t sizes[ReaderSizeList::kCapacity];
  size_t n = 0;
  for (const auto& file : family.files) {
    if (n < ReaderSizeList::kCapacity) sizes[n++] = file.pointSize;
  }
  return ReaderSizeList::forFamily(sizes, n);
}

ReaderSizeList SdCardFontSystem::sizeListOfChoice(const char* familyName) const {
  const int index = registry_.nameIndex(familyName);
  if (index < 0) return sizeListFor(familyName);  // a built-in font, the book's own, or one that has no name there
  if (registry_.outline(static_cast<uint16_t>(index))) return ReaderSizeList::native();
  SdCardFontFamilyInfo family;
  return registry_.findOnCard(familyName, family) == HalStorage::Found::Yes ? sizeListOf(family)
                                                                            : ReaderSizeList::builtin();
}

SdCardFontSystem::LanguageScript SdCardFontSystem::scriptOf(const std::string& language) {
  using language_tag::CjkRegion;
  LanguageScript script;
  switch (language_tag::cjkRegionOf(language)) {
    case CjkRegion::None:
      script.indic = language_tag::indicScriptOf(language);
      script.arabic = language_tag::isArabicScript(language);
      script.hebrew = language_tag::isHebrewScript(language);
      script.myanmar = language_tag::isMyanmarScript(language);
      break;
    case CjkRegion::Japanese:
      script.cjkRegion = ReaderCjkRegion::Japanese;
      break;
    case CjkRegion::Korean:
      script.cjkRegion = ReaderCjkRegion::Korean;
      break;
    case CjkRegion::SimplifiedChinese:
      script.cjkRegion = ReaderCjkRegion::SimplifiedChinese;
      break;
    case CjkRegion::TraditionalChinese:
      script.cjkRegion = ReaderCjkRegion::TraditionalChinese;
      break;
    case CjkRegion::ChineseAmbiguous:
      script.cjkRegion = ReaderCjkRegion::ChineseAmbiguous;
      break;
  }
  return script;
}

void SdCardFontSystem::setReaderLanguage(const std::string& language, const bool rightToLeft) {
  // A book's dc:language is free text of up to 4 KB, and a string keeps the memory it once had. Copied, not moved: what
  // primaryOf() gives has the whole text's.
  const std::string primary = language_tag::primaryOf(language);
  readerLanguage_.clear();
  if (primary.size() <= ReadingProfiles::kMaxLanguageBytes) readerLanguage_ = primary;
  readerRightToLeft_ = rightToLeft;
  readerScript_ = scriptOf(language);
}

void SdCardFontSystem::clearReaderLanguage() {
  readerLanguage_.clear();
  readerRightToLeft_ = false;
  readerScript_ = {};
  languageFamily_.clear();
  missingLanguageFamily_.clear();
  languageFamilyKey_ = 0;
}

void SdCardFontSystem::setReaderLanguagePending() {
  readerLanguage_.clear();
  readerRightToLeft_ = false;
  readerScript_ = {};
  readerScript_.cjkRegion = ReaderCjkRegion::Pending;
}

bool SdCardFontSystem::waitsForReaderLanguage() const {
  if (!readerLanguagePending()) return false;
  // The language may give the book a regional sibling, or a Noto CJK family in place of a font without its script,
  // whenever one is installed. The folders' names tell, with no font file read and no list held: a folder with no font
  // the reader draws in it only makes an open wait for the language it does not know yet.
  bool installed = false;
  registry_.forEachFamilyFolder(
      [](void* ctx, const char* folder) {
        const std::string name(folder);
        std::string stem;
        const bool languageFamily = familyRegion(name, stem) != ReaderCjkRegion::None || isIndicFamily(name) ||
                                    isArabicFamily(name) || isHebrewFamily(name) || isMyanmarFamily(name);
        *static_cast<bool*>(ctx) = languageFamily;
        return !languageFamily;
      },
      &installed);
  return installed;
}

bool SdCardFontSystem::familyMapsCodepoint(const SdCardFontFamilyInfo& family, const uint32_t codepoint) {
  if (family.files.empty()) return true;
  const SdCardFontFileInfo* regular = &family.files.front();
  for (const auto& file : family.files) {
    if (file.style == 0) regular = &file;
  }
  if (!family.ttf()) {
    bool readable = false;
    const bool maps = SdCardFont::fileMapsCodepoint(regular->path.c_str(), codepoint, &readable);
    return maps || !readable;
  }
  HalFile handle;
  if (!Storage.openFileForRead("SDFS", regular->path.c_str(), handle)) return true;
  // The table directory and the cmap, read through a page cache (4 KB, for this call only).
  auto pages = makeUniqueNoThrow<ttf::SdPageCache>();
  if (!pages) {
    handle.close();
    return true;
  }
  ttf::SdRange range;
  range.file = ttf::fileSource(handle, static_cast<uint32_t>(handle.fileSize()));
  range.length = range.file.size;
  range.cache = pages.get();
  FontBytes bytes(nullptr, 0, &range);
  const bool maps = ttf::mapsCodepoint(bytes, codepoint);
  handle.close();
  return maps || bytes.ioError();
}

bool SdCardFontSystem::openReadOnly(GfxRenderer& renderer, const char* const* familyNames, const uint8_t count,
                                    const uint8_t pointSize, const uint8_t weight) {
  const SdCardFontFamilyInfo* families[SdCardFontManager::kMaxTtfFamilies] = {};
  uint8_t found = 0;
  for (uint8_t i = 0; i < count && found < SdCardFontManager::kMaxTtfFamilies; ++i) {
    const SdCardFontFamilyInfo* family = findFamily(familyNames[i]);
    if (family && family->ttf()) families[found++] = family;
  }
  if (found == 0 || families[0] != findFamily(familyNames[0])) return false;
  return manager_.openTtfFamiliesReadOnly(families, found, renderer, sizeListFor(familyNames[0]).snap(pointSize),
                                          weight);
}

void SdCardFontSystem::selectLanguageFamily(const char* family) {
  const std::string name = family ? family : "";
  const auto region = static_cast<uint8_t>(readerScript_.cjkRegion);
  const uint8_t own = family ? 0 : 1;
  const char* scriptName = readerScript_.indic     ? readerScript_.indic->name
                           : readerScript_.arabic  ? "Arabic"
                           : readerScript_.hebrew  ? "Hebrew"
                           : readerScript_.myanmar ? "Myanmar"
                                                   : "";
  // An install or a removal is a reason to choose again: without it, the font a book's open had offered and the reader
  // had downloaded was offered once more on the way back into the book, which stayed in the font without its letters.
  const uint32_t generation = registry_.generation();
  const uint32_t card = glyphstore::fnv1a(&generation, sizeof(generation), glyphstore::fnv1a(&own, 1));
  const uint32_t key = glyphstore::fnv1a(
      name.data(), name.size(), glyphstore::fnv1a(&region, 1, glyphstore::fnv1a(scriptName, strlen(scriptName), card)));
  if (key == languageFamilyKey_) return;
  languageFamilyKey_ = key;
  LanguageFamily found = languageFamilyFor(family, readerScript_);
  languageFamily_ = std::move(found.chosen);
  missingLanguageFamily_ = std::move(found.missing);
  missingLanguageProbe_ = found.probe;
  const char* const drawnIn = name.empty() ? "a built-in font" : name.c_str();
  if (!languageFamily_.empty()) {
    LOG_INF("SDFS", "Book language draws in %s, not in %s (U+%04lX)", languageFamily_.c_str(), drawnIn,
            static_cast<unsigned long>(found.probe));
  }
  if (!missingLanguageFamily_.empty()) {
    LOG_INF("SDFS", "Book language needs %s, which is not installed (U+%04lX, drawn in %s)",
            missingLanguageFamily_.c_str(), static_cast<unsigned long>(found.probe),
            languageFamily_.empty() ? drawnIn : languageFamily_.c_str());
  }
}

LanguageFontChoice::Held SdCardFontSystem::heldAs(const std::string& name) const {
  using LanguageFontChoice::Held;
  const SdCardFontFamilyInfo* family = findFamily(name.c_str());
  if (family && family->ttf()) return Held::Outline;
  // As FontInstaller::isFamilyOnCard() asks for it. An error is no leave to replace the reader's files.
  const std::string folder = std::string(SdCardFontRegistry::FONTS_DIR) + "/" + name;
  const bool taken = Storage.lookUp(folder.c_str()) != HalStorage::Found::No;
  if (family) return taken ? Held::OwnCpfont : Held::Cpfont;
  if (lookups_.unread()) return Held::Unread;
  return taken ? Held::Refused : Held::Nothing;
}

SdCardFontSystem::LanguageFamily SdCardFontSystem::languageFamilyFor(const char* family, const LanguageScript& script,
                                                                     const bool preferSans) const {
  const std::string name = family ? family : "";
  // A character every font of the region's script has.
  uint32_t probe = 0;
  const char* suffix = nullptr;
  switch (script.cjkRegion) {
    case ReaderCjkRegion::Japanese:
      probe = 0x3042;  // あ
      suffix = "JP";
      break;
    case ReaderCjkRegion::SimplifiedChinese:
    case ReaderCjkRegion::ChineseAmbiguous:  // as effectiveReaderFamily(): Simplified for a bare "zh"
      probe = 0x7684;                        // 的
      suffix = "SC";
      break;
    case ReaderCjkRegion::TraditionalChinese:
      probe = 0x7684;
      suffix = "TC";
      break;
    case ReaderCjkRegion::Korean:
      probe = 0xAC00;  // 가
      suffix = "KR";
      break;
    case ReaderCjkRegion::None:
      if (script.indic) {
        probe = script.indic->probe;
        suffix = script.indic->name;
      } else if (script.arabic) {
        probe = arabic::kProbe;
        suffix = "Arabic";
      } else if (script.hebrew) {
        probe = 0x05D0;  // alef
        suffix = "Hebrew";
      } else if (script.myanmar) {
        probe = myanmar::kProbe;
        suffix = "Myanmar";
      } else {
        return {};
      }
      break;
    case ReaderCjkRegion::Pending:
      return {};
  }
  if (!family) return {};  // the book's own font
  std::string stem;
  // A CJK book in a Noto CJK family is effectiveReaderFamily()'s; an Indic, Arabic, Hebrew or Myanmar book in one still
  // needs its own family.
  if (script.cjkRegion != ReaderCjkRegion::None && familyRegion(name, stem) != ReaderCjkRegion::None) return {};
  using LanguageFontChoice::Family;
  using LanguageFontChoice::ReaderFont;
  // A built-in reader face has no CJK: fontconvert.py's default intervals leave it out.
  ReaderFont reader = ReaderFont::Lacks;
  const SdCardFontFamilyInfo* const info = name.empty() ? nullptr : findFamily(name.c_str());
  if (info && familyMapsCodepoint(*info, probe)) reader = info->ttf() ? ReaderFont::Outline : ReaderFont::Cpfont;

  const bool sansFirst = preferSans || name.find("Sans") != std::string::npos;
  const auto nameOf = [&](const Family candidate) -> std::string {
    if (candidate == Family::None) return {};
    const bool sans = (candidate == Family::First) == sansFirst;
    // Noto's Arabic serif is Naskh: there is no NotoSerifArabic family. Hebrew and Myanmar are named as the Indic
    // scripts are.
    return std::string(sans ? "NotoSans" : script.arabic ? "NotoNaskh" : "NotoSerif") + suffix;
  };
  const bool shapes = script.indic || script.arabic || script.myanmar;
  const LanguageFontChoice::Choice choice =
      LanguageFontChoice::choose(reader, shapes, [&](const Family candidate) { return heldAs(nameOf(candidate)); });
  return {nameOf(choice.drawnIn), nameOf(choice.offer), probe};
}

const char* SdCardFontSystem::missingLanguageFamily() const {
  if (missingLanguageFamily_.empty()) return "";
  // A book with fonts of its own in its script draws it in them (Publisher Fonts).
  if (!bookBody_.name.empty() && familyMapsCodepoint(bookBody_, missingLanguageProbe_)) return "";
  // So does the family the reader chose for missing characters (Backup Font), when it is loaded.
  const std::string backup = effectiveReaderFamily(SETTINGS.backupFontFamilyName);
  const SdCardFontFamilyInfo* family = findFamily(backup.c_str());
  if (family && manager_.getFontId(backup, manager_.currentPointSize()) != 0 &&
      familyMapsCodepoint(*family, missingLanguageProbe_)) {
    return "";
  }
  return missingLanguageFamily_.c_str();
}

std::string SdCardFontSystem::familyMissingFor(const std::string& language, const char* family) const {
  LanguageFamily found = languageFamilyFor(family, scriptOf(language), /*preferSans=*/true);
  if (found.missing.empty()) return {};
  // By its own name, not its sibling's (effectiveReaderFamily()): that goes by the language of the last book.
  const SdCardFontFamilyInfo* backup = findFamily(SETTINGS.backupFontFamilyName);
  const char* const drawnIn = found.chosen.empty() ? family : found.chosen.c_str();
  if (backup && backup->ttf() && !drawsAlone(drawnIn) && familyMapsCodepoint(*backup, found.probe)) return {};
  return std::move(found.missing);
}

bool SdCardFontSystem::isIndicFamily(const std::string& family) {
  size_t stemLength = 0;
  if (family.rfind("NotoSans", 0) == 0) {
    stemLength = strlen("NotoSans");
  } else if (family.rfind("NotoSerif", 0) == 0) {
    stemLength = strlen("NotoSerif");
  } else {
    return false;
  }
  for (const auto& script : indic::SCRIPTS) {
    if (family.compare(stemLength, std::string::npos, script.name) == 0) return true;
  }
  return false;
}

bool SdCardFontSystem::isArabicFamily(const std::string& family) {
  return family == "NotoSansArabic" || family == "NotoNaskhArabic";
}

bool SdCardFontSystem::isHebrewFamily(const std::string& family) {
  return family == "NotoSansHebrew" || family == "NotoSerifHebrew";
}

bool SdCardFontSystem::isMyanmarFamily(const std::string& family) {
  return family == "NotoSansMyanmar" || family == "NotoSerifMyanmar";
}

SdCardFontSystem::ReaderCjkRegion SdCardFontSystem::familyRegion(const std::string& family, std::string& stem) {
  if (family.rfind("NotoSans", 0) == 0) {
    stem = "NotoSans";
  } else if (family.rfind("NotoSerif", 0) == 0) {
    stem = "NotoSerif";
  } else {
    return ReaderCjkRegion::None;
  }

  const std::string suffix = family.substr(stem.size());
  if (suffix == "JP") return ReaderCjkRegion::Japanese;
  if (suffix == "SC") return ReaderCjkRegion::SimplifiedChinese;
  if (suffix == "TC") return ReaderCjkRegion::TraditionalChinese;
  if (suffix == "KR") return ReaderCjkRegion::Korean;
  return ReaderCjkRegion::None;
}

std::string SdCardFontSystem::cjkCounterpart(const std::string& family, uint32_t& generic) {
  std::string stem;
  if (familyRegion(family, stem) == ReaderCjkRegion::None) return {};
  const bool serif = stem == "NotoSerif";
  generic = serif ? CssFontFamily::kSansSerif : CssFontFamily::kSerif;
  return (serif ? "NotoSans" : "NotoSerif") + family.substr(stem.size());
}

std::string SdCardFontSystem::backupFamilyBeside(const char* bodyFamily) const {
  // The sibling of a regional Noto CJK family the book's language asks for, as the reader's own font has it, and what
  // resolveSdCardFontId() then looks for.
  std::string backup = effectiveReaderFamily(SETTINGS.backupFontFamilyName);
  const SdCardFontFamilyInfo* family = findFamily(backup.c_str());
  if (!family || !family->ttf() || backup == bodyFamily) backup.clear();
  return backup;
}

std::string SdCardFontSystem::effectiveReaderFamily(const char* configuredFamily) const {
  const std::string configured = configuredFamily ? configuredFamily : "";
  if (configured.empty() || readerScript_.cjkRegion == ReaderCjkRegion::None ||
      readerScript_.cjkRegion == ReaderCjkRegion::Pending) {
    return configured;
  }

  std::string stem;
  const ReaderCjkRegion configuredRegion = familyRegion(configured, stem);
  if (configuredRegion == ReaderCjkRegion::None) return configured;

  ReaderCjkRegion targetRegion = readerScript_.cjkRegion;
  if (targetRegion == ReaderCjkRegion::ChineseAmbiguous) {
    // Bare "zh" has no script/region. Preserve an explicit Chinese choice;
    // otherwise prefer Simplified Chinese, which is the safest default for the corpus.
    targetRegion = (configuredRegion == ReaderCjkRegion::SimplifiedChinese ||
                    configuredRegion == ReaderCjkRegion::TraditionalChinese)
                       ? configuredRegion
                       : ReaderCjkRegion::SimplifiedChinese;
  }

  if (targetRegion == configuredRegion) return configured;

  const char* targetSuffix = nullptr;
  switch (targetRegion) {
    case ReaderCjkRegion::Japanese:
      targetSuffix = "JP";
      break;
    case ReaderCjkRegion::SimplifiedChinese:
      targetSuffix = "SC";
      break;
    case ReaderCjkRegion::TraditionalChinese:
      targetSuffix = "TC";
      break;
    case ReaderCjkRegion::Korean:
      targetSuffix = "KR";
      break;
    case ReaderCjkRegion::None:
    case ReaderCjkRegion::Pending:
    case ReaderCjkRegion::ChineseAmbiguous:
      return configured;
  }

  const std::string candidate = stem + targetSuffix;
  if (!findFamily(candidate.c_str())) {
    LOG_DBG("SDFS", "Regional CJK sibling %s not installed; keeping %s", candidate.c_str(), configured.c_str());
    return configured;
  }

  return candidate;
}

void SdCardFontSystem::begin(GfxRenderer& renderer) {
  ttfRenderer = &renderer;
  ttfSystem = this;
  manager_.setUiFontHook(&CjkUiFonts::setReaderFont);
  GfxRenderer::setBeforePushHook(&returnGlyphLend);
  GfxRenderer::setShapingFaceRelease(&ttfReleaseShapingFaces);
  TtfFont::setHooks(
      {&RenderLock::heldByCurrentTask, &ttfYield, &ttfReclaim, &ttfNowMs, &ttfCountsDraw, &ttfReservedMapPages});
  // A miss's memory on the heap lasts as long as the pass that drew it: whichever task rendered gives it back with
  // RenderLock, and a page drawn from the glyph store needs none of it (TtfFontSet::releaseMissMemory).
  RenderLock::setReleaseHook(&ttfPassEnded);
  registry_.setTtfFits(&ttfFamilyFits);
  ready_ = true;

  // Nothing is read here: the families' names when a font list is shown, a book's families at its open. SD font
  // payloads are loaded lazily on reader entry via ensureLoaded/ensureLoadedForPath and unloaded on reader exit.
  LOG_DBG("SDFS", "SD font system ready (families read when first asked for)");
}

void SdCardFontSystem::ensureLoaded(GfxRenderer& renderer, const char* const* wantedFamilies, const uint8_t count,
                                    const uint8_t pointSize, const uint8_t weight,
                                    const std::function<void()>& onColdLoad, const FlashCachePolicy policy,
                                    BuildArena* const arena) {
  // The families found, in the order asked; one beside the first only when both are TrueType (a .cpfont family has
  // the font area to itself).
  const SdCardFontFamilyInfo* families[SdCardFontManager::kMaxTtfFamilies] = {};
  uint8_t found = 0;
  for (uint8_t i = 0; i < count && found < SdCardFontManager::kMaxTtfFamilies; ++i) {
    const SdCardFontFamilyInfo* family = findFamily(wantedFamilies[i]);
    if (family && (found == 0 || (family->ttf() && families[0]->ttf()))) families[found++] = family;
  }
  if (found == 0) {
    if (!manager_.currentFamilyName().empty()) manager_.unloadAll(renderer);
    return;
  }
  // No family for the body: a built-in font draws it, at the nearest size it has, and the book's accent families go by
  // that size, not by the stored one (11 pt beside Serif's 10). The reader asks for them at it (buildBookFontFamilies).
  const bool builtinBody = findFamily(wantedFamilies[0]) == nullptr;
  const uint8_t bodyPt = builtinBody ? ReaderSizeList::builtin().snap(pointSize) : pointSize;
  // Nor at a weight that font cannot take: they would stand out of its text.
  loadFamilies(renderer, families, found, sizeListOf(*families[0]).snap(bodyPt), builtinBody ? 0 : weight, onColdLoad,
               policy, arena);
}

void SdCardFontSystem::ensureLoadedForPreview(GfxRenderer& renderer, const SdCardFontFamilyInfo& family,
                                              const uint8_t pointSize, BuildArena* const arena) {
  const SdCardFontFamilyInfo* const one = &family;
  loadFamilies(renderer, &one, 1, sizeListOf(family).snap(pointSize), 0, {}, FlashCachePolicy::ReadOnly, arena);
}

void SdCardFontSystem::loadFamilies(GfxRenderer& renderer, const SdCardFontFamilyInfo* const* families,
                                    const uint8_t found, const uint8_t targetPt, const uint8_t weight,
                                    const std::function<void()>& onColdLoad, const FlashCachePolicy policy,
                                    BuildArena* const arena) {
  const SdCardFontFamilyInfo* family = families[0];
  if (family->ttf() && manager_.ttfFamiliesLoaded(families, found)) {
    // The same families from the same files (a book's family of the same name as the last book's is another):
    // book open, so no glyph record or face of theirs is in use, the store can make room here (a pending wipe, a
    // reclaim, a rebuild), and the last book's sizes go.
    manager_.dropTtfNativeSizes(renderer);
    manager_.makeTtfRoom(FlashGlyphStore::Budget::Open, onColdLoad);
    manager_.setTtfBodySize(renderer, targetPt, weight);
    return;
  }
  if (!family->ttf() && family->name == manager_.currentFamilyName()) {
    const auto* best = family->pickClosestSize(targetPt);
    if (best && best->pointSize == manager_.currentPointSize()) {
      manager_.ensureSizeAlias(renderer, targetPt);  // same face, possibly a new target size
      return;
    }
  }

  if (!manager_.currentFamilyName().empty()) manager_.unloadAll(renderer);

  // The loader and the resolver used to disagree, and the loader lost. loadFamily() takes the
  // CLOSEST size the family ships, but resolveFontId() only handed the font out on an EXACT
  // point-size match -- so a family without the requested size was loaded into RAM and then never
  // used, and the reader rendered a built-in face instead. It became reachable when the ladder
  // grew past 18 pt, because no existing .cpfont ships anything larger.
  //
  // Both now agree: the closest face is loaded and the requested size is served from it, scaled,
  // under an alias ID (SdCardFontManager::ensureSizeAlias). The chosen typeface AND the chosen
  // size, which is what the setting promised.
  // A preview of a TrueType family is loadFamily()'s to refuse.
  const bool outlines = found > 1 || (family->ttf() && policy == FlashCachePolicy::ReadWrite);
  const bool loaded = outlines ? manager_.loadTtfFamilies(families, found, renderer, targetPt, onColdLoad, weight)
                               : manager_.loadFamily(*family, renderer, targetPt, onColdLoad, policy, arena);
  if (!loaded) LOG_ERR("SDFS", "Failed to load SD font family: %s", family->name.c_str());
}

int SdCardFontSystem::resolveFontId(const char* familyName, const uint8_t pointSize) const {
  // The manager loads exactly one face for the active SD family and serves ONE target size from
  // it: the face's own, or a scaled alias made by ensureLoaded(). That target is the stored size
  // snapped to the family's list, exactly as ensureLoaded() snapped it. The settings row shows the
  // same snapped size, so a nearby size is never handed out without the reader seeing which.
  // Anything not prepared returns 0, and the caller falls back to a built-in family.
  if (!familyName || familyName[0] == '\0') return 0;
  return manager_.getFontId(familyName, sizeListFor(familyName).snap(pointSize));
}

int SdCardFontSystem::resolveFontId(const SdCardFontFamilyInfo& family, const uint8_t pointSize) const {
  return manager_.getFontId(family.name, sizeListOf(family).snap(pointSize));
}
