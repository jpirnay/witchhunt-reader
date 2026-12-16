#include "SdCardFontSystem.h"

#include <ArabicScripts.h>
#include <BuildArena.h>
#include <Epub/BookFonts.h>
#include <Epub/LanguageTag.h>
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

bool ttfReclaim() { return ttfRenderer && ttfRenderer->releaseFontCaches(); }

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
// The font-family SettingInfo lives in a namespace-static SettingsList that is
// initialized at global-static phase, well before sdFontSystem.begin() runs.
// We therefore cannot bake the SD family list into the SettingInfo at
// construction; instead the SettingInfo holds these stateless trampolines that
// consult sdFontSystem at every call. enumLabels is enriched lazily by the
// consumers (SettingsActivity, CrossPointWebServer) before each iteration.

// The options are counted and labelled by the families' names alone (SdCardFontRegistry::name()), which outlast the
// family list: the reader menu and the reader bars build their font rows at every open.
namespace {
// The option of the SD family called `name`, or -1 when there is none of that name on the card (removed?).
int sdFamilyOption(const char* name) {
  if (!name || name[0] == '\0') return -1;
  const int index = sdFontSystem.registry().nameIndex(name);
  return index < 0 ? -1 : CrossPointSettings::BUILTIN_FONT_COUNT + index;
}
}  // namespace

uint8_t fontFamilyDynamicGetter(const void* /*ctx*/) {
  const int sd = sdFamilyOption(SETTINGS.sdFontFamilyName);
  if (sd >= 0) return static_cast<uint8_t>(sd);
  return SETTINGS.fontFamily < CrossPointSettings::BUILTIN_FONT_COUNT ? SETTINGS.fontFamily : CrossPointSettings::SERIF;
}

int fontFamilyOptionForOverrides(const int8_t builtinOverride, const std::string& sdOverride) {
  if (!sdOverride.empty()) return sdFamilyOption(sdOverride.c_str());
  return builtinOverride >= 0 && builtinOverride < CrossPointSettings::BUILTIN_FONT_COUNT ? builtinOverride : -1;
}

void fontFamilyOverridesForOption(const uint8_t value, int8_t& builtinOverride, std::string& sdOverride) {
  builtinOverride = -1;
  sdOverride.clear();
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) {
    builtinOverride = static_cast<int8_t>(value);
    return;
  }
  sdOverride = sdFontSystem.registry().name(static_cast<uint8_t>(value - CrossPointSettings::BUILTIN_FONT_COUNT));
}

const char* fontFamilyOptionSdName(const uint8_t value) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) return "";
  return sdFontSystem.registry().name(static_cast<uint8_t>(value - CrossPointSettings::BUILTIN_FONT_COUNT));
}

void fontFamilyDynamicSetter(void* /*ctx*/, uint8_t value) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) {
    SETTINGS.fontFamily = value;
    SETTINGS.sdFontFamilyName[0] = '\0';
    return;
  }
  const uint8_t sdIdx = value - CrossPointSettings::BUILTIN_FONT_COUNT;
  if (sdIdx < sdFontSystem.registry().nameCount()) {
    strncpy(SETTINGS.sdFontFamilyName, sdFontSystem.registry().name(sdIdx), sizeof(SETTINGS.sdFontFamilyName) - 1);
    SETTINGS.sdFontFamilyName[sizeof(SETTINGS.sdFontFamilyName) - 1] = '\0';
  }
}

uint8_t txtFontFamilyDynamicGetter(const void* /*ctx*/) {
  const int sd = sdFamilyOption(SETTINGS.txtSdFontFamilyName);
  if (sd >= 0) return static_cast<uint8_t>(sd);
  return SETTINGS.txtFontFamily < CrossPointSettings::BUILTIN_FONT_COUNT ? SETTINGS.txtFontFamily
                                                                         : CrossPointSettings::NOTOSANS;
}

void txtFontFamilyDynamicSetter(void* /*ctx*/, uint8_t value) {
  if (value < CrossPointSettings::BUILTIN_FONT_COUNT) {
    SETTINGS.txtFontFamily = value;
    SETTINGS.txtSdFontFamilyName[0] = '\0';
    return;
  }
  const uint8_t sdIdx = value - CrossPointSettings::BUILTIN_FONT_COUNT;
  if (sdIdx < sdFontSystem.registry().nameCount()) {
    strncpy(SETTINGS.txtSdFontFamilyName, sdFontSystem.registry().name(sdIdx),
            sizeof(SETTINGS.txtSdFontFamilyName) - 1);
    SETTINGS.txtSdFontFamilyName[sizeof(SETTINGS.txtSdFontFamilyName) - 1] = '\0';
  }
}

uint8_t fontFamilyOptionCount() {
  return static_cast<uint8_t>(CrossPointSettings::BUILTIN_FONT_COUNT + sdFontSystem.registry().nameCount());
}

bool fontFamilyOptionsKnown() { return sdFontSystem.ready(); }

std::string fontFamilyOptionLabel(uint8_t i) {
  if (i < CrossPointSettings::BUILTIN_FONT_COUNT) {
    static const StrId BUILTIN_LABELS[] = {StrId::STR_SERIF, StrId::STR_NOTO_SANS};
    return I18N.get(BUILTIN_LABELS[i]);
  }
  return sdFontSystem.registry().name(static_cast<uint8_t>(i - CrossPointSettings::BUILTIN_FONT_COUNT));
}

// --- Font-size dynamic SettingInfo trampolines ---
//
// The rows store a point size, but the settings UI deals in option indices, and the options are
// the sizes the selected family offers -- so both directions go through that family's list.

namespace {
uint8_t sizeIndex(const char* family, const uint8_t pointSize) {
  return sdFontSystem.sizeListFor(family).indexOf(pointSize);
}

void setSizeFromIndex(const char* family, uint8_t& pointSize, const uint8_t index) {
  const ReaderSizeList sizes = sdFontSystem.sizeListFor(family);
  if (index < sizes.count) pointSize = sizes.points[index];
}

uint8_t sizeOptionCount(const char* family) { return sdFontSystem.sizeListFor(family).count; }

std::string sizeOptionLabel(const char* family, const uint8_t index) {
  const ReaderSizeList sizes = sdFontSystem.sizeListFor(family);
  return index < sizes.count ? fontPointSizeLabel(sizes.points[index]) : std::string();
}
}  // namespace

uint8_t fontSizeDynamicGetter(const void* /*ctx*/) {
  return sizeIndex(SETTINGS.sdFontFamilyName, SETTINGS.fontPointSize);
}

void fontSizeDynamicSetter(void* /*ctx*/, const uint8_t index) {
  setSizeFromIndex(SETTINGS.sdFontFamilyName, SETTINGS.fontPointSize, index);
}

uint8_t txtFontSizeDynamicGetter(const void* /*ctx*/) {
  return sizeIndex(SETTINGS.txtSdFontFamilyName, SETTINGS.txtFontPointSize);
}

void txtFontSizeDynamicSetter(void* /*ctx*/, const uint8_t index) {
  setSizeFromIndex(SETTINGS.txtSdFontFamilyName, SETTINGS.txtFontPointSize, index);
}

uint8_t fontSizeOptionCount(const void* /*ctx*/) { return sizeOptionCount(SETTINGS.sdFontFamilyName); }

std::string fontSizeOptionLabel(const void* /*ctx*/, const uint8_t index) {
  return sizeOptionLabel(SETTINGS.sdFontFamilyName, index);
}

uint8_t txtFontSizeOptionCount(const void* /*ctx*/) { return sizeOptionCount(SETTINGS.txtSdFontFamilyName); }

std::string txtFontSizeOptionLabel(const void* /*ctx*/, const uint8_t index) {
  return sizeOptionLabel(SETTINGS.txtSdFontFamilyName, index);
}

const char* bookSdFontFamily(const int8_t builtinFamilyOverride, const std::string& sdFamilyOverride) {
  if (builtinFamilyOverride >= 0) return "";
  if (!sdFamilyOverride.empty()) return sdFamilyOverride.c_str();
  if (sdFontSystem.bookFamilyName()[0] != '\0') return sdFontSystem.bookFamilyName();  // Publisher Fonts
  return SETTINGS.sdFontFamilyName;
}

const SdCardFontFamilyInfo* SdCardFontSystem::findFamily(const char* name) const {
  if (!name || name[0] == '\0') return nullptr;
  if (bookBody_.name == name) return &bookBody_;
  for (const SdCardFontFamilyInfo& accent : bookAccents_) {
    if (accent.name == name) return &accent;
  }
  if (!registry_.listed()) return lookUp(name);
  // Names compared in place: the registry's findFamily() takes a std::string, and this runs while pages are
  // laid out, where building one for a long family name would allocate.
  for (const auto& family : registry_.getFamilies()) {
    if (family.name == name) return &family;
  }
  return nullptr;
}

const SdCardFontFamilyInfo* SdCardFontSystem::lookUp(const char* name) const {
  const auto known = [this, name](const uint8_t count, const SdCardFontFamilyInfo*& family) {
    for (uint8_t i = 0; i < count; ++i) {
      if (lookedUp_[i].name != name) continue;
      family = lookedUp_[i].files.empty() ? nullptr : &lookedUp_[i];
      return true;
    }
    return false;
  };
  const SdCardFontFamilyInfo* family = nullptr;
  if (known(lookedUpCount_.load(std::memory_order_acquire), family)) return family;
  const std::lock_guard<std::mutex> guard(lookedUpMutex_);
  const uint8_t count = lookedUpCount_.load(std::memory_order_relaxed);
  if (known(count, family)) return family;  // read meanwhile by the other task
  if (count == kLookedUp) {
    LOG_DBG("SDFS", "%u families read one at a time; the list answers for %s", static_cast<unsigned>(kLookedUp), name);
    return registry_.findFamily(name);
  }
  SdCardFontFamilyInfo& slot = lookedUp_[count];
  const unsigned long startMs = millis();
  const bool found = registry_.findOnCard(name, slot);
  slot.name = name;  // a name not on the card is kept too, with no files: it is not looked for again
  lookedUpCount_.store(static_cast<uint8_t>(count + 1), std::memory_order_release);
  LOG_DBG("SDFS", "Family %s read from the card: %u files, %lu ms", name, static_cast<unsigned>(slot.files.size()),
          millis() - startMs);
  return found ? &slot : nullptr;
}

void SdCardFontSystem::releaseFamilyList() {
  registry_.release();
  const std::lock_guard<std::mutex> guard(lookedUpMutex_);
  const uint8_t count = lookedUpCount_.load(std::memory_order_relaxed);
  // An install since they were read may have changed a family (FontInstaller reads the list again); with all taken,
  // the families of the next book find room.
  if (count < kLookedUp && lookedUpGeneration_ == registry_.generation()) return;
  for (uint8_t i = 0; i < count; ++i) {
    lookedUp_[i].name.clear();
    std::vector<SdCardFontFileInfo>().swap(lookedUp_[i].files);
  }
  lookedUpCount_.store(0, std::memory_order_release);
  lookedUpGeneration_ = registry_.generation();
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
  // The settings an accent limit holds under: the mode and the reader's family, whose glyph store the accents share.
  const char* family = readerFamily ? readerFamily : "";
  const uint32_t settingsKey = glyphstore::fnv1a(family, strlen(family), glyphstore::fnv1a(&mode, 1));
  // Kept across the book's later opens in the same mode; anything else is read again, since the book may have been
  // examined since.
  if ((!bookBody_.name.empty() || !bookAccents_[0].name.empty()) && cachePath == bookCachePath_ && mode == bookMode_ &&
      besideCpfont == bookBesideCpfont_) {
    if (settingsKey != bookSettingsKey_) {
      bookSettingsKey_ = settingsKey;
      accentLimit_ = BookFonts::accentLimit(cachePath, settingsKey);  // another reader font: forgets the limit
    }
    return;
  }
  bookCachePath_ = cachePath;
  bookMode_ = mode;
  bookBesideCpfont_ = besideCpfont;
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
  if (!family) return ReaderSizeList::builtin();       // none, or not on the card: the reader draws a built-in family
  if (family->ttf()) return ReaderSizeList::native();  // drawn natively at every size
  uint8_t sizes[ReaderSizeList::kCapacity];
  size_t n = 0;
  for (const auto& file : family->files) {
    if (n < ReaderSizeList::kCapacity) sizes[n++] = file.pointSize;
  }
  return ReaderSizeList::forFamily(sizes, n);
}

void SdCardFontSystem::setReaderLanguage(const std::string& language) {
  using language_tag::CjkRegion;
  readerIndicScript_ = nullptr;
  readerArabicScript_ = false;
  readerHebrewScript_ = false;
  readerMyanmarScript_ = false;
  switch (language_tag::cjkRegionOf(language)) {
    case CjkRegion::None:
      readerCjkRegion_ = ReaderCjkRegion::None;
      readerIndicScript_ = language_tag::indicScriptOf(language);
      readerArabicScript_ = language_tag::isArabicScript(language);
      readerHebrewScript_ = language_tag::isHebrewScript(language);
      readerMyanmarScript_ = language_tag::isMyanmarScript(language);
      return;
    case CjkRegion::Japanese:
      readerCjkRegion_ = ReaderCjkRegion::Japanese;
      return;
    case CjkRegion::Korean:
      readerCjkRegion_ = ReaderCjkRegion::Korean;
      return;
    case CjkRegion::SimplifiedChinese:
      readerCjkRegion_ = ReaderCjkRegion::SimplifiedChinese;
      return;
    case CjkRegion::TraditionalChinese:
      readerCjkRegion_ = ReaderCjkRegion::TraditionalChinese;
      return;
    case CjkRegion::ChineseAmbiguous:
      readerCjkRegion_ = ReaderCjkRegion::ChineseAmbiguous;
      return;
  }
}

void SdCardFontSystem::clearReaderLanguage() {
  readerCjkRegion_ = ReaderCjkRegion::None;
  readerIndicScript_ = nullptr;
  readerArabicScript_ = false;
  readerHebrewScript_ = false;
  readerMyanmarScript_ = false;
  languageFamily_.clear();
  missingLanguageFamily_.clear();
  languageFamilyKey_ = 0;
}

void SdCardFontSystem::setReaderLanguagePending() {
  readerCjkRegion_ = ReaderCjkRegion::Pending;
  readerIndicScript_ = nullptr;
  readerArabicScript_ = false;
  readerHebrewScript_ = false;
  readerMyanmarScript_ = false;
}

bool SdCardFontSystem::waitsForReaderLanguage() const {
  if (readerCjkRegion_ != ReaderCjkRegion::Pending) return false;
  // The language may give the book a regional sibling, or a Noto CJK family in place of a font without its script,
  // whenever one is installed. The folders' names tell, with no font file read and no list held: a folder with no font
  // the reader draws in it only makes a first open wait for its language.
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
                                    const uint8_t pointSize) {
  const SdCardFontFamilyInfo* families[SdCardFontManager::kMaxTtfFamilies] = {};
  uint8_t found = 0;
  for (uint8_t i = 0; i < count && found < SdCardFontManager::kMaxTtfFamilies; ++i) {
    const SdCardFontFamilyInfo* family = findFamily(familyNames[i]);
    if (family && family->ttf()) families[found++] = family;
  }
  if (found == 0 || families[0] != findFamily(familyNames[0])) return false;
  return manager_.openTtfFamiliesReadOnly(families, found, renderer, sizeListFor(familyNames[0]).snap(pointSize));
}

void SdCardFontSystem::selectLanguageFamily(const char* family) {
  const std::string name = family ? family : "";
  const auto region = static_cast<uint8_t>(readerCjkRegion_);
  const uint8_t own = family ? 0 : 1;
  const char* scriptName = readerIndicScript_     ? readerIndicScript_->name
                           : readerArabicScript_  ? "Arabic"
                           : readerHebrewScript_  ? "Hebrew"
                           : readerMyanmarScript_ ? "Myanmar"
                                                  : "";
  const uint32_t key = glyphstore::fnv1a(
      name.data(), name.size(),
      glyphstore::fnv1a(&region, 1, glyphstore::fnv1a(scriptName, strlen(scriptName), glyphstore::fnv1a(&own, 1))));
  if (key == languageFamilyKey_) return;
  languageFamilyKey_ = key;
  languageFamily_.clear();
  missingLanguageFamily_.clear();

  // A character every font of the region's script has.
  uint32_t probe = 0;
  const char* suffix = nullptr;
  switch (readerCjkRegion_) {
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
      if (readerIndicScript_) {
        probe = readerIndicScript_->probe;
        suffix = readerIndicScript_->name;
      } else if (readerArabicScript_) {
        probe = arabic::kProbe;
        suffix = "Arabic";
      } else if (readerHebrewScript_) {
        probe = 0x05D0;  // alef
        suffix = "Hebrew";
      } else if (readerMyanmarScript_) {
        probe = myanmar::kProbe;
        suffix = "Myanmar";
      } else {
        return;
      }
      break;
    case ReaderCjkRegion::Pending:
      return;
  }
  if (!family) return;  // the book's own font
  std::string stem;
  // A CJK book in a Noto CJK family is effectiveReaderFamily()'s; an Indic, Arabic, Hebrew or Myanmar book in one still
  // needs its own family.
  if (readerCjkRegion_ != ReaderCjkRegion::None && familyRegion(name, stem) != ReaderCjkRegion::None) return;
  // A built-in reader face has no CJK: fontconvert.py's default intervals leave it out.
  if (const SdCardFontFamilyInfo* info = name.empty() ? nullptr : findFamily(name.c_str())) {
    if (familyMapsCodepoint(*info, probe)) return;
  }

  const bool sansFirst = name.find("Sans") != std::string::npos;
  // Noto's Arabic serif is Naskh: there is no NotoSerifArabic family. Hebrew and Myanmar are named as the Indic
  // scripts are.
  const bool arabic = readerCjkRegion_ == ReaderCjkRegion::None && readerArabicScript_;
  const char* const sans = arabic ? "NotoSansArabic" : "NotoSans";
  const char* const serif = arabic ? "NotoNaskhArabic" : "NotoSerif";
  for (const char* candidateStem : {sansFirst ? sans : serif, sansFirst ? serif : sans}) {
    const std::string candidate = arabic ? std::string(candidateStem) : std::string(candidateStem) + suffix;
    if (findFamily(candidate.c_str())) {
      LOG_INF("SDFS", "Book language draws %s in %s: '%s' has no U+%04lX",
              name.empty() ? "a built-in font" : name.c_str(), candidate.c_str(), name.c_str(),
              static_cast<unsigned long>(probe));
      languageFamily_ = candidate;
      return;
    }
  }
  // Neither is installed: the book draws its script as boxes, and its open offers the first.
  missingLanguageFamily_ =
      arabic ? std::string(sansFirst ? sans : serif) : std::string(sansFirst ? sans : serif) + suffix;
  missingLanguageProbe_ = probe;
  LOG_INF("SDFS", "Book language needs %s: '%s' has no U+%04lX and no family of it is installed",
          missingLanguageFamily_.c_str(), name.c_str(), static_cast<unsigned long>(probe));
}

const char* SdCardFontSystem::missingLanguageFamily() const {
  if (missingLanguageFamily_.empty()) return "";
  // A book with fonts of its own in its script draws it in them (Publisher Fonts).
  if (!bookBody_.name.empty() && familyMapsCodepoint(bookBody_, missingLanguageProbe_)) return "";
  return missingLanguageFamily_.c_str();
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

std::string SdCardFontSystem::effectiveReaderFamily(const char* configuredFamily) const {
  const std::string configured = configuredFamily ? configuredFamily : "";
  if (configured.empty() || readerCjkRegion_ == ReaderCjkRegion::None || readerCjkRegion_ == ReaderCjkRegion::Pending) {
    return configured;
  }

  std::string stem;
  const ReaderCjkRegion configuredRegion = familyRegion(configured, stem);
  if (configuredRegion == ReaderCjkRegion::None) return configured;

  ReaderCjkRegion targetRegion = readerCjkRegion_;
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
  // 23 families took 297 B of names on the X3's card (2026-11-16).
  registry_.reserveNames(512, 64);
  ready_ = true;

  // Nothing is read here: the family list when a font list is shown, a book's families at its open. SD font payloads
  // are loaded lazily on reader entry via ensureLoaded/ensureLoadedForPath and unloaded on reader exit.
  LOG_DBG("SDFS", "SD font system ready (families read when first asked for)");
}

void SdCardFontSystem::ensureLoaded(GfxRenderer& renderer) {
  const std::string wantedFamilyName = effectiveReaderFamily(SETTINGS.sdFontFamilyName);
  const char* wantedFamily = wantedFamilyName.c_str();
  if (wantedFamilyName != SETTINGS.sdFontFamilyName) {
    LOG_DBG("SDFS", "Book language selects regional CJK family: %s -> %s", SETTINGS.sdFontFamilyName, wantedFamily);
  }
  const std::string& currentFamily = manager_.currentFamilyName();
  const uint8_t targetPt = sizeListFor(wantedFamily).snap(SETTINGS.fontPointSize);

  if (wantedFamily[0] == '\0') {
    if (!currentFamily.empty()) {
      manager_.unloadAll(renderer);
    }
    return;
  }

  // Reload if family changed OR if the user-selected size changed and the
  // family has a closer file than what's currently loaded.
  bool familyMatches = (currentFamily == wantedFamily);
  if (familyMatches) {
    const auto* family = findFamily(wantedFamily);
    if (!family) {
      LOG_DBG("SDFS", "SD font family disappeared: %s (clearing)", wantedFamily);
      manager_.unloadAll(renderer);
      SETTINGS.sdFontFamilyName[0] = '\0';
      return;
    }
    if (family->ttf() && manager_.ttfFamiliesLoaded(&family, 1)) {
      manager_.setTtfBodySize(renderer, targetPt);  // drawn natively: a new size, never a reload
      return;
    }
    const auto* best = family->pickClosestSize(targetPt);
    const uint8_t bestPt = best ? best->pointSize : 0;
    if (bestPt == manager_.currentPointSize()) {
      // Right face already loaded; only the target size may have moved (a size change from
      // the reader menu lands here), and that is an alias, not a reload.
      manager_.ensureSizeAlias(renderer, targetPt);
      return;
    }
    LOG_DBG("SDFS", "Reloading %s: size %u -> %u (target %u)", wantedFamily, manager_.currentPointSize(), bestPt,
            targetPt);
  }

  if (!currentFamily.empty()) {
    manager_.unloadAll(renderer);
  }

  const auto* family = findFamily(wantedFamily);
  if (family) {
    if (manager_.loadFamily(*family, renderer, targetPt)) {
      LOG_DBG("SDFS", "Loaded SD font family: %s", wantedFamily);
    } else {
      LOG_ERR("SDFS", "Failed to load SD font family: %s (clearing)", wantedFamily);
      SETTINGS.sdFontFamilyName[0] = '\0';
    }
  } else {
    LOG_DBG("SDFS", "SD font family not found: %s (clearing)", wantedFamily);
    SETTINGS.sdFontFamilyName[0] = '\0';
  }
}

void SdCardFontSystem::ensureLoaded(GfxRenderer& renderer, const char* const* wantedFamilies, const uint8_t count,
                                    const uint8_t pointSize, const std::function<void()>& onColdLoad,
                                    const FlashCachePolicy policy, BuildArena* const arena) {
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
  const SdCardFontFamilyInfo* family = families[0];
  // No family for the body: a built-in font draws it, at the nearest size it has, and the book's accent families go by
  // that size, not by the stored one (11 pt beside Serif's 10). The reader asks for them at it (buildBookFontFamilies).
  const bool builtinBody = findFamily(wantedFamilies[0]) == nullptr;
  const uint8_t bodyPt = builtinBody ? ReaderSizeList::builtin().snap(pointSize) : pointSize;
  const uint8_t targetPt = sizeListFor(family->name.c_str()).snap(bodyPt);

  if (family->ttf() && manager_.ttfFamiliesLoaded(families, found)) {
    // The same families from the same files (a book's family of the same name as the last book's is another):
    // book open, so no glyph record or face of theirs is in use, the store can make room here (a pending wipe, a
    // reclaim, a rebuild), and the last book's sizes go.
    manager_.dropTtfNativeSizes(renderer);
    manager_.makeTtfRoom(FlashGlyphStore::Budget::Open, onColdLoad);
    manager_.setTtfBodySize(renderer, targetPt);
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
  const bool loaded = found > 1 ? manager_.loadTtfFamilies(families, found, renderer, targetPt, onColdLoad)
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
