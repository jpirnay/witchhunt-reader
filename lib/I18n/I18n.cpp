#include "I18n.h"

#include <FailedSaves.h>
#include <FileReplace.h>
#include <FlashLangPartition.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <I18nStrings.h>
#include <Logging.h>
#include <Memory.h>
#include <NorFlash.h>
#include <Serialization.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "CardStringsFile.h"
#include "LangCardStrings.h"
#include "LangPack.h"
#include "LangPackConvert.h"

using namespace i18n_strings;

// Settings file path
static constexpr const char* SETTINGS_FILE = "/.crosspoint/language.bin";
static constexpr uint8_t SETTINGS_VERSION = 2;

static constexpr auto KEY_COUNT = static_cast<uint16_t>(StrId::_COUNT);
static_assert(langpack::WINDOW_BYTES == FlashLangPartition::INFLATE_RING_BYTES, "the packs' window is the slot's ring");
static_assert(langpack::WINDOW_BYTES + langpack::IO_BYTES <= FlashLangPartition::SCRATCH_BYTES,
              "a pack inflates in the scratch the slot builder lends");
// The flash font cache maps its glyphs through the pages the slot leaves it (the C3 has 128 for everything). A
// language without CJK UI faces takes one, with as much text as gen_i18n.py lets it have.
static_assert(FlashLangPartition::HEADER_BYTES + 2 * (KEY_COUNT + 1) + MAX_TEXT_BYTES <= NorFlash::kMapPageBytes,
              "a language's texts no longer fit one flash map page: lower MAX_TEXT_BYTES in gen_i18n.py");

// Card mode's file: the active language's strings unpacked, beside the packs (a small folder, so an open of it does not
// scan /.crosspoint's cache folders for long).
static constexpr const char* CARD_STRINGS_FILE = "/.crosspoint/lang/strings.bin";

// Card mode takes a 1 KB chunk for its strings only while the heap keeps a block this large beside it. Measured on the
// X3 (2026-11-13): 47 KB is the largest block at Home and with the reader's Layout sheet open, and a section build
// takes it down to ~21-25 KB (Pride and Prejudice's front matter: ~21 KB, where a 4.6 KB hold tipped the build into an
// abort). So the arena grows in the menus and over a page at rest, and not while a build needs the heap: a key asked
// for then reads as English, and is read again a second later.
static constexpr size_t CARD_STRINGS_HEAP_FLOOR = 32 * 1024;

struct I18n::CardMode {
  CardStringsFile file{CARD_STRINGS_FILE};
  langcard::CardStrings strings{file,
                                [](const size_t bytes) { return heapHasBlockFor(bytes + CARD_STRINGS_HEAP_FLOOR); }};
};

I18n& I18n::getInstance() {
  static I18n instance;
  return instance;
}

const char* I18n::english(const StrId id) {
  const auto index = static_cast<size_t>(id);
  return index < static_cast<size_t>(StrId::_COUNT) ? STRINGS_EN_DATA + OFFSETS_EN[index] : "???";
}

const char* I18n::get(StrId id) const {
  const auto index = static_cast<size_t>(id);
  if (index >= static_cast<size_t>(StrId::_COUNT)) {
    return "???";
  }

  // Card mode: the string read from the card the first time a key is asked for; English until it can be.
  if (_card) {
    if (const char* s = _card->strings.get(static_cast<uint16_t>(index))) return s;
    return english(id);
  }

  // FALLBACK: the language pack has no string for this key, so it reads as English. English itself
  // has an offset for every key.
  const uint16_t off = _active.offsets[index];
  if (off == FlashLangPartition::FALLBACK) return english(id);
  return _active.data + off;
}

namespace {

// The pack file on the card: its header read, the file left open for the build.
struct CardPack {
  HalFile file;
  langpack::Header header;
};

bool openCardPack(const char* path, const char* code, CardPack& pack) {
  // recover(): an update that a power cut stopped leaves the pack set aside (FontInstaller::installStagedPack()).
  if (!Storage.exists(path) && !FileReplace::recover(path)) return false;
  if (!Storage.openFileForRead("I18N", path, pack.file)) return false;
  uint8_t bytes[langpack::HEADER_BYTES];
  if (pack.file.read(bytes, sizeof(bytes)) != static_cast<int>(sizeof(bytes)) ||
      !langpack::parseHeader(bytes, sizeof(bytes), pack.header)) {
    LOG_ERR("I18N", "%s is not a language pack this firmware reads", path);
    return false;
  }
  // The file's name says which language it is for; its header must say the same.
  if (strcmp(pack.header.code, code) != 0) {
    LOG_ERR("I18N", "%s holds language %s", path, pack.header.code);
    return false;
  }
  if (pack.file.fileSize() != pack.header.extOffset() + pack.header.extLen) {
    LOG_ERR("I18N", "%s is %u B, its header says %u B", path, static_cast<unsigned>(pack.file.fileSize()),
            static_cast<unsigned>(pack.header.extOffset() + pack.header.extLen));
    return false;
  }
  return true;
}

int readCard(void* ctx, uint8_t* buf, const size_t len) { return static_cast<HalFile*>(ctx)->read(buf, len); }

// FlashLangPartition::Strings::produce: the pack's payload, inflated through the slot builder's scratch.
bool producePackStrings(void* ctx, FlashLangPartition::StringsWriter& out) {
  auto& pack = *static_cast<CardPack*>(ctx);
  const langpack::Header& h = pack.header;
  if (!pack.file.seekSet(h.payloadOffset())) return false;
  langpack::StringCounts counts;
  if (!langpack::inflateStrings({&readCard, &pack.file}, h, {KEY_HASHES, KEYS_BY_HASH, KEY_COUNT}, out, &counts)) {
    LOG_ERR("I18N", "language pack %s does not inflate to what its header says", h.code);
    return false;
  }
  LOG_INF("I18N", "language pack %s: %u strings, %u of keys this firmware does not have", h.code,
          static_cast<unsigned>(counts.known), static_cast<unsigned>(counts.unknown));
  return true;
}

// The release whose slot looks like `old`: its format and key count. gen_i18n.py leaves out releases
// that cannot be told apart that way.
const LegacyLayout* layoutOf(const FlashLangPartition::LegacySlot& old) {
  for (uint8_t i = 0; i < LEGACY_LAYOUT_COUNT; ++i) {
    const LegacyLayout& layout = LEGACY_LAYOUTS[i];
    if (layout.ids && layout.slotFormat == old.format && layout.keyCount == old.keyCount) return &layout;
  }
  return nullptr;
}

bool writeToCard(void* ctx, const void* data, const size_t len) {
  return static_cast<HalFile*>(ctx)->write(data, len) == len;
}
bool rewindCard(void* ctx) { return static_cast<HalFile*>(ctx)->seekSet(0); }

// The strings of `old`, a slot of `layout`'s release holding `lang`, as the pack `path` on the card.
// Written beside it and renamed into place, so a cut-off write leaves no pack that looks whole.
bool writeConvertedPack(const FlashLangPartition::LegacySlot& old, const LegacyLayout& layout, const Language lang,
                        const char* code, const char* path) {
  const langpack::OldSlot slot{old.table, old.data, old.dataLen, old.keyCount};
  if (!langpack::oldSlotSound(slot)) {
    LOG_ERR("I18N", "the %s slot does not hold together as one - not converted", layout.release);
    return false;
  }
  char tmp[56];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  Storage.mkdir(I18n::PACK_DIR);
  HalFile file;
  if (!Storage.openFileForWrite("I18N", tmp, file)) return false;
  // One stored block's worth: the pack is written in pieces of this, and is ~4% larger than a block of
  // 64 KB would make it. Transient.
  static constexpr size_t BLOCK_BYTES = 1024;
  const std::unique_ptr<uint8_t[]> block(new (std::nothrow) uint8_t[BLOCK_BYTES]);
  langpack::PackWriter writer({&writeToCard, &rewindCard, &file}, block.get(), BLOCK_BYTES);
  const bool written = block && writer.begin(code, LANGUAGE_NAMES[static_cast<size_t>(lang)]) &&
                       langpack::convertOldSlot(slot, layout.ids, KEY_HASHES, KEY_COUNT, writer) && writer.finish();
  file.close();
  if (!written || !Storage.rename(tmp, path)) {
    LOG_ERR("I18N", "could not write %s", path);
    Storage.remove(tmp);
    return false;
  }
  LOG_INF("I18N", "language %s: the %s slot converted into %s, %u strings", code, layout.release, path,
          static_cast<unsigned>(writer.header().entries));
  return true;
}

}  // namespace

bool I18n::convertLegacySlot(const char* code, const char* path) {
  const char* upper = LANGUAGE_CODES[static_cast<size_t>(_language)];
  // Format 2 first: a reader who came through 2.41RC may still have 2.40's older slot in the
  // partition's last 64 KB. A constexpr array: a braced list here costs a copy in .data.
  static constexpr uint8_t FORMATS[] = {2, 1};
  for (const uint8_t format : FORMATS) {
    FlashLangPartition::LegacySlot old{};
    if (!FlashLangPartition::mapLegacy(format, &old)) continue;
    const LegacyLayout* layout = layoutOf(old);
    bool converted = false;
    if (!layout) {
      LOG_INF("I18N", "a format %u slot of %u keys: no release this firmware reads it by", format, old.keyCount);
    } else if (old.langIndex >= strlen(layout->languages) / 2 || strlen(upper) != 2 ||
               strncmp(layout->languages + 2 * old.langIndex, upper, 2) != 0) {
      LOG_INF("I18N", "the %s slot holds another language than %s", layout->release, upper);
    } else if (old.hasExtension) {
      // A CJK language's slot also carries its UI faces, drawn from what that firmware's image held.
      LOG_INF("I18N", "the %s slot of %s carries CJK UI faces - not converted", layout->release, upper);
    } else {
      converted = writeConvertedPack(old, *layout, _language, code, path);
    }
    FlashLangPartition::unmap();
    if (converted) return true;
  }
  return false;
}

bool I18n::packPath(const Language lang, char* out, const size_t outSize) {
  const auto index = static_cast<size_t>(lang);
  if (index == 0 || index >= static_cast<size_t>(Language::_COUNT)) return false;
  char code[8];
  size_t n = 0;
  for (const char* c = LANGUAGE_CODES[index]; *c && n + 1 < sizeof(code); ++c) {
    code[n++] = (*c >= 'A' && *c <= 'Z') ? static_cast<char>(*c - 'A' + 'a') : *c;
  }
  code[n] = '\0';
  return snprintf(out, outSize, "%s/%s.cplang", PACK_DIR, code) < static_cast<int>(outSize);
}

bool I18n::packOnCard(const Language lang) {
  char path[48];
  return !packPath(lang, path, sizeof(path)) || Storage.exists(path);
}

void I18n::refreshActiveStrings() {
  // Drop to English FIRST: _active may point into the mapping that build()
  // below is about to tear down, and a stale pointer here is a crash in every
  // drawn row. The extension's reader lets go of it for the same reason.
  _active = englishStrings();
  _packState = PackState::English;
  if (_ext) _ext->attach(_language, nullptr, 0);
  // Card mode's strings go with it, the pointers into its arena included.
  delete _card;
  _card = nullptr;

  char path[48];
  if (!packPath(_language, path, sizeof(path))) return;  // English
  const auto langIndex = static_cast<uint8_t>(_language);
  // The code as the pack's file name and header spell it: "de".
  const char* code = path + strlen(PACK_DIR) + 1;
  char codeBuf[langpack::CODE_BYTES + 1] = {};
  for (size_t i = 0; i < langpack::CODE_BYTES && code[i] != '.'; ++i) codeBuf[i] = code[i];

  CardPack pack;
  if (!openCardPack(path, codeBuf, pack)) {
    // An update from a firmware that kept its languages in the image leaves the reader's language in
    // the slot and none on the card. Written out as a pack, it is read like any other.
    if (Storage.exists(path)) {
      LOG_ERR("I18N", "language %s: the pack on the card does not read (%s) - staying on English", codeBuf, path);
      _packState = PackState::BadPack;
      return;
    }
    if (!convertLegacySlot(codeBuf, path) || !openCardPack(path, codeBuf, pack)) {
      LOG_INF("I18N", "language %s: no pack on the card (%s) - English until one is installed", codeBuf, path);
      _packState = PackState::NoPack;
      return;
    }
  }

  // What the slot must hold for this language: the pack's strings for this firmware's keys, and
  // whatever the extension adds. The extension's stamp is folded in so new font data rebuilds the
  // slot as new strings do.
  const uint32_t extBytes = _ext ? _ext->bytes(_language) : 0;
  uint32_t stamp = langpack::slotStamp(pack.header, KEY_LAYOUT_STAMP);
  if (extBytes) stamp ^= _ext->stamp(_language);

  // Built when the slot does not hold this pack -- a different language, another pack of the same
  // one, a firmware with other keys (the stamp covers all three), or bytes that changed behind its
  // header since, which acquire() finds by the slot's CRCs and rebuilds at once, in this boot.
  // Otherwise the pack's header is all that was read of the card. Rebuilding costs an erase plus
  // ~30 KB of inflate; a CJK language adds its UI faces, ~45-73 KB of inflate more.
  struct Producer {
    LanguagePackExtension* ext;
    Language lang;
  } producer{_ext, _language};
  const FlashLangPartition::Extension extension{extBytes,
                                                [](void* ctx, FlashLangPartition::SlotWriter& out) {
                                                  const auto* p = static_cast<const Producer*>(ctx);
                                                  return p->ext->produce(p->lang, out);
                                                },
                                                &producer};
  // The strings never outgrow the payload they come from: its hashes are dropped on the way.
  const FlashLangPartition::Strings strings{pack.header.rawLen, &producePackStrings, &pack};
  FlashLangPartition::Mapped mapped;
  const bool ok =
      FlashLangPartition::acquire(langIndex, stamp, KEY_COUNT, strings, extBytes ? &extension : nullptr, &mapped);
  if (!ok) {
    const FlashLangPartition::Failure why = FlashLangPartition::lastFailure();
    // No room for the slot in flash at all (a partition table without a usable `spiffs` partition, on a board without
    // PSRAM for the area's image): the pack's strings from the card instead, a key's the first time it is asked for.
    // Without the slot's extension: a CJK language's UI faces decode per glyph (CjkUiFonts), slower and never wrong.
    if ((why == FlashLangPartition::Failure::NoArea || why == FlashLangPartition::Failure::SlotTooSmall) &&
        openCardStrings(langIndex, langpack::slotStamp(pack.header, KEY_LAYOUT_STAMP), strings, codeBuf)) {
      pack.file.close();
      return;
    }
    pack.file.close();
    LOG_ERR("I18N", "language pack %s could not be built or mapped - staying on English", codeBuf);
    _packState = PackState::SlotFailed;
    return;
  }
  pack.file.close();

  _active = {mapped.data, mapped.offsets};
  _packState = PackState::Active;
  LOG_INF("I18N", "language pack %s active", codeBuf);

  // An extension that failed to build, to map or to verify is simply not attached; its reader works
  // without it. One that failed to build or to verify is built again by the next refresh; one the
  // MMU had no page for is not, since a rebuild would not change that.
  if (_ext && mapped.ext && mapped.extLen == extBytes) _ext->attach(_language, mapped.ext, mapped.extLen);
}

bool I18n::openCardStrings(const uint8_t langIndex, const uint32_t stamp, const FlashLangPartition::Strings& strings,
                           const char* code) {
  auto card = makeUniqueNoThrow<CardMode>();
  if (!card) {
    LOG_ERR("I18N", "language pack %s: no memory to read it from the card", code);
    return false;
  }
  if (!card->strings.open(langIndex, stamp, KEY_COUNT, strings)) {
    LOG_ERR("I18N", "language pack %s cannot be read from the card either", code);
    return false;
  }
  _card = card.release();
  _packState = PackState::Card;
  LOG_INF("I18N", "language pack %s active, read from the card a string at a time (%s): the flash area has no slot",
          code, _card->strings.built() ? "unpacked now" : "unpacked before");
  return true;
}

void I18n::setLanguage(Language lang) {
  if (lang >= Language::_COUNT) {
    return;
  }
  _language = lang;
  refreshActiveStrings();
  saveSettings();
}

const char* I18n::getLanguageName(Language lang) const {
  const auto index = static_cast<size_t>(lang);
  if (index >= static_cast<size_t>(Language::_COUNT)) {
    return "???";
  }
  return LANGUAGE_NAMES[index];
}

const char* I18n::getLanguageCode(Language lang) const {
  const auto index = static_cast<size_t>(lang);
  if (index >= static_cast<size_t>(Language::_COUNT)) {
    return LANGUAGE_CODES[0];
  }
  return LANGUAGE_CODES[index];
}

void I18n::saveSettings() {
  Storage.mkdir("/.crosspoint");

  FsFile file;
  if (!Storage.openFileForWrite("I18N", SETTINGS_FILE, file)) {
    LOG_ERR("I18N", "Failed to save settings");
    FailedSaves::note();
    return;
  }

  serialization::writePod(file, SETTINGS_VERSION);
  serialization::writeString(file, getLanguageCode(_language));

  if (!file.close()) FailedSaves::note();
  LOG_INF("I18N", "Settings saved: language=%d code=%s", static_cast<int>(_language), getLanguageCode(_language));
}

void I18n::loadSettings() {
  loadLanguageSetting();
  // Separate step because loadLanguageSetting() has several early exits and the
  // pack has to be resolved on every one of them, including the "no settings
  // file" path that leaves the language at English.
  refreshActiveStrings();
}

void I18n::loadLanguageSetting() {
  FsFile file;
  if (!Storage.openFileForRead("I18N", SETTINGS_FILE, file)) {
    LOG_INF("I18N", "No settings file, using default (English)");
    return;
  }

  uint8_t version;
  serialization::readPod(file, version);

  if (version == SETTINGS_VERSION) {
    std::string code;
    serialization::readString(file, code);
    bool found = false;

    for (uint8_t i = 0; i < getLanguageCount(); i++) {
      if (code == LANGUAGE_CODES[i]) {
        _language = static_cast<Language>(i);
        found = true;
        break;
      }
    }

    if (found) {
      LOG_INF("I18N", "Loaded language code: %s (%d)", code.c_str(), static_cast<int>(_language));
    } else {
      LOG_ERR("I18N", "Unknown language code in settings: %s", code.c_str());
    }
    file.close();
    return;
  }

  // Legacy migration path: version 1 stored language enum index directly.
  if (version == 1) {
    uint8_t lang;
    serialization::readPod(file, lang);
    if (lang < static_cast<size_t>(Language::_COUNT)) {
      _language = static_cast<Language>(lang);
      LOG_INF("I18N", "Migrating v1 language index: %d -> %s", static_cast<int>(_language), getLanguageCode(_language));
      file.close();
      saveSettings();
      return;
    }
    file.close();
    LOG_ERR("I18N", "Invalid v1 language index: %d", static_cast<int>(lang));
    return;
  }

  LOG_ERR("I18N", "Settings version mismatch: %d\n", static_cast<int>(version));

  file.close();
}
