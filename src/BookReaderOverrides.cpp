#include "BookReaderOverrides.h"

#include <Epub/LineSpacing.h>
#include <Epub/TextSpacing.h>
#include <FailedSaves.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

#include "CrossPointSettings.h"

namespace {

// -1 unless `stored` lies in [-1, maxValue].
int8_t inRange(const int stored, const int maxValue) {
  return stored >= -1 && stored <= maxValue ? static_cast<int8_t>(stored) : -1;
}

constexpr int kOnOff = 1;

// What the codec writes ahead of the values: two numbering stamps and the count.
constexpr size_t kValuesAt = 3;
// Longer than any family name the settings can hold (CrossPointSettings::sdFontFamilyName).
constexpr size_t kMaxNameBytes = 63;
static_assert(BookReaderOverridesCodec::kMaxBytes == kValuesAt + BookReaderOverrides::kFieldCount + 1 + kMaxNameBytes);

// overrides.bin: the magic, the format version, then the settings as BookReaderOverridesCodec has them.
// kFormatVersion changes only for a layout that reading cannot follow.
constexpr char kMagic[2] = {'B', 'O'};
constexpr uint8_t kFormatVersion = 1;
constexpr size_t kHeaderBytes = 3;  // magic, version
constexpr size_t kMaxFileBytes = kHeaderBytes + kValuesAt + 255 + 1 + kMaxNameBytes;

// Its settings come back with that firmware, so this one does not write over them.
bool isOfNewerFirmware(const char* bytes, const size_t size) {
  return size >= kHeaderBytes && bytes[0] == kMagic[0] && bytes[1] == kMagic[1] &&
         static_cast<uint8_t>(bytes[2]) > kFormatVersion;
}

std::string pathIn(const std::string& cacheDir) { return cacheDir + "/" + BookReaderOverridesFile::kName; }

}  // namespace

BookReaderOverrides::Numbering BookReaderOverrides::current() {
  return Numbering{CrossPointSettings::FONT_SIZE_ORDER_VERSION, LINE_SPACING_ORDER_VERSION};
}

int8_t BookReaderOverrides::get(const Field field) const {
  switch (field) {
    case Field::EmbeddedStyle:
      return embeddedStyleOverride;
    case Field::ImageRendering:
      return imageRenderingOverride;
    case Field::FontFamily:
      return fontFamilyOverride;
    case Field::FontSize:
      return fontSizeOverride;
    case Field::BionicReading:
      return bionicReadingOverride;
    case Field::ParagraphAlignment:
      return paragraphAlignmentOverride;
    case Field::TextAntiAliasing:
      return textAntiAliasingOverride;
    case Field::Hyphenation:
      return hyphenationOverride;
    case Field::FontSizeNormalization:
      return fontSizeNormalizationOverride;
    case Field::GuideDots:
      return guideDotsOverride;
    case Field::InlineFootnotePreviews:
      return inlineFootnotePreviewsOverride;
    case Field::LineSpacing:
      return lineSpacingOverride;
    case Field::VerticalText:
      return verticalTextOverride;
    case Field::PublisherFonts:
      return publisherFontsOverride;
    case Field::MarginHorizontal:
      return marginHorizontalOverride;
    case Field::ExtraParagraphSpacing:
      return extraParagraphSpacingOverride;
    case Field::TextDarkness:
      return textDarknessOverride;
    case Field::Profile:
      return profileOverride;
    case Field::FontWeight:
      return fontWeightOverride;
    case Field::WordSpacing:
      return wordSpacingOverride;
    case Field::CharacterSpacing:
      return characterSpacingOverride;
    case Field::Count:
      break;
  }
  return -1;
}

void BookReaderOverrides::setFromStored(const Field field, const int stored, const Numbering numbering) {
  switch (field) {
    case Field::EmbeddedStyle:
      embeddedStyleOverride = inRange(stored, kOnOff);
      return;
    case Field::ImageRendering:
      imageRenderingOverride = inRange(stored, CrossPointSettings::IMAGE_RENDERING_COUNT - 1);
      return;
    case Field::FontFamily:
      // A family by name already set wins (setSdFontFamilyFromStored), whichever a file holds first.
      fontFamilyOverride =
          sdFontFamilyOverride.empty() ? inRange(stored, CrossPointSettings::FONT_FAMILY_COUNT - 1) : int8_t{-1};
      return;
    case Field::FontSize: {
      const uint8_t points = CrossPointSettings::fontPointSizeFromStored(stored, numbering.fontSizeOrder);
      fontSizeOverride = points != 0 ? static_cast<int8_t>(points) : int8_t{-1};
      return;
    }
    case Field::BionicReading:
      bionicReadingOverride = inRange(stored, kOnOff);
      return;
    case Field::ParagraphAlignment:
      paragraphAlignmentOverride = inRange(stored, CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT - 1);
      return;
    case Field::TextAntiAliasing:
      // An override from before Fast and Two-Pass stored off or on, 0 or 1: its on reads as Fast.
      textAntiAliasingOverride = inRange(stored, CrossPointSettings::TEXT_AA_COUNT - 1);
      return;
    case Field::Hyphenation:
      hyphenationOverride = inRange(stored, kOnOff);
      return;
    case Field::FontSizeNormalization:
      fontSizeNormalizationOverride = inRange(stored, kOnOff);
      return;
    case Field::GuideDots:
      guideDotsOverride = inRange(stored, kOnOff);
      return;
    case Field::InlineFootnotePreviews:
      inlineFootnotePreviewsOverride = inRange(stored, kOnOff);
      return;
    case Field::LineSpacing: {
      const uint8_t step = lineSpacingStepFromStored(stored, numbering.lineSpacingOrder);
      lineSpacingOverride = step != kNoLineSpacingStep ? static_cast<int8_t>(step) : int8_t{-1};
      return;
    }
    case Field::VerticalText:
      verticalTextOverride = inRange(stored, CrossPointSettings::VERTICAL_TEXT_COUNT - 1);
      return;
    case Field::PublisherFonts:
      publisherFontsOverride = inRange(stored, CrossPointSettings::PUBLISHER_FONTS_COUNT - 1);
      return;
    case Field::MarginHorizontal:
      marginHorizontalOverride =
          stored >= CrossPointSettings::SCREEN_MARGIN_MIN && stored <= CrossPointSettings::SCREEN_MARGIN_MAX
              ? static_cast<int8_t>(stored)
              : int8_t{-1};
      return;
    case Field::ExtraParagraphSpacing:
      extraParagraphSpacingOverride = inRange(stored, kOnOff);
      return;
    case Field::TextDarkness:
      textDarknessOverride = inRange(stored, CrossPointSettings::TEXT_DARKNESS_COUNT - 1);
      return;
    case Field::Profile:
      profileOverride = inRange(stored, kMaxProfileId);
      return;
    case Field::FontWeight:
      fontWeightOverride = inRange(stored, CrossPointSettings::FONT_WEIGHT_COUNT - 1);
      return;
    case Field::WordSpacing:
      wordSpacingOverride = inRange(stored, kWordSpacingSteps - 1);
      return;
    case Field::CharacterSpacing:
      characterSpacingOverride = inRange(stored, kLetterSpacingSteps - 1);
      return;
    case Field::Count:
      return;
  }
}

void BookReaderOverrides::setSdFontFamilyFromStored(std::string name) {
  sdFontFamilyOverride = std::move(name);
  if (!sdFontFamilyOverride.empty()) fontFamilyOverride = -1;
}

void BookReaderOverrides::takeChanges(const BookReaderOverrides& before, const BookReaderOverrides& after) {
  // A family by name and a built-in one are one choice: neither is taken without the other.
  const bool family = before.fontFamilyOverride != after.fontFamilyOverride ||
                      before.sdFontFamilyOverride != after.sdFontFamilyOverride;
  if (family) setSdFontFamilyFromStored(after.sdFontFamilyOverride);
  for (uint8_t i = 0; i < kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    const bool changed = field == Field::FontFamily ? family : before.get(field) != after.get(field);
    if (changed) setFromStored(field, after.get(field), current());
  }
}

bool BookReaderOverrides::any() const {
  if (!sdFontFamilyOverride.empty()) return true;
  for (uint8_t i = 0; i < kFieldCount; ++i) {
    if (get(static_cast<Field>(i)) >= 0) return true;
  }
  return false;
}

namespace BookReaderOverridesCodec {

void append(std::string& out, const BookReaderOverrides& overrides) {
  const BookReaderOverrides::Numbering numbering = BookReaderOverrides::current();
  const size_t nameBytes = std::min(overrides.sdFontFamilyOverride.size(), kMaxNameBytes);
  out.reserve(out.size() + kValuesAt + BookReaderOverrides::kFieldCount + 1 + nameBytes);
  out.push_back(static_cast<char>(numbering.fontSizeOrder));
  out.push_back(static_cast<char>(numbering.lineSpacingOrder));
  out.push_back(static_cast<char>(BookReaderOverrides::kFieldCount));
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    out.push_back(static_cast<char>(overrides.get(static_cast<BookReaderOverrides::Field>(i))));
  }
  out.push_back(static_cast<char>(nameBytes));
  out.append(overrides.sdFontFamilyOverride, 0, nameBytes);
}

size_t read(const std::string_view bytes, BookReaderOverrides& out) {
  const auto byteAt = [bytes](const size_t i) { return static_cast<uint8_t>(bytes[i]); };
  if (bytes.size() < kValuesAt) return 0;
  const BookReaderOverrides::Numbering numbering{byteAt(0), byteAt(1)};
  const size_t count = byteAt(2);
  const size_t nameAt = kValuesAt + count;
  if (bytes.size() < nameAt + 1) return 0;
  const size_t nameBytes = byteAt(nameAt);
  const size_t used = nameAt + 1 + nameBytes;
  if (nameBytes > kMaxNameBytes || bytes.size() < used) return 0;

  BookReaderOverrides parsed;
  parsed.setSdFontFamilyFromStored(std::string(bytes.substr(nameAt + 1, nameBytes)));
  const size_t known = std::min<size_t>(count, BookReaderOverrides::kFieldCount);
  for (size_t i = 0; i < known; ++i) {
    parsed.setFromStored(static_cast<BookReaderOverrides::Field>(i), static_cast<int8_t>(byteAt(kValuesAt + i)),
                         numbering);
  }
  out = std::move(parsed);
  return used;
}

}  // namespace BookReaderOverridesCodec

namespace BookReaderOverridesFile {

Loaded load(const std::string& cacheDir, BookReaderOverrides& out) {
  using Found = HalStorage::Found;
  std::string path = pathIn(cacheDir);
  Found found = Storage.lookUp(path.c_str());
  if (found == Found::No) {
    // A replace cut between setting the old file aside and moving the new one in leaves only the old one
    // (FileReplace::replace); it is the book's settings until the next save.
    path += FileReplace::kAsideSuffix;
    found = Storage.lookUp(path.c_str());
    if (found == Found::No) return Loaded::None;
  }
  char bytes[kMaxFileBytes];
  size_t size = 0;
  bool read = false;
  if (found == Found::Yes) {
    HalFile file;
    if (Storage.openFileForRead("BKO", path, file)) {
      size = file.fileSize();
      if (size > sizeof(bytes)) {
        LOG_ERR("BKO", "%s is not a settings file: %u bytes", path.c_str(), static_cast<unsigned>(size));
        return Loaded::None;
      }
      read = size == 0 || file.read(bytes, size) == static_cast<int>(size);
    }
  }
  if (!read) {
    LOG_ERR("BKO", "Could not read %s", path.c_str());
    return Loaded::Failed;
  }
  if (isOfNewerFirmware(bytes, size)) {
    LOG_ERR("BKO", "%s is of a newer firmware: left as it is", path.c_str());
    return Loaded::Failed;
  }
  if (size < kHeaderBytes || bytes[0] != kMagic[0] || bytes[1] != kMagic[1] ||
      static_cast<uint8_t>(bytes[2]) != kFormatVersion) {
    LOG_ERR("BKO", "%s is not a settings file this firmware reads", path.c_str());
    return Loaded::None;
  }
  if (BookReaderOverridesCodec::read(std::string_view(bytes, size).substr(kHeaderBytes), out) == 0) {
    LOG_ERR("BKO", "%s is cut short or malformed", path.c_str());
    return Loaded::None;
  }
  return Loaded::Yes;
}

bool save(const std::string& cacheDir, const BookReaderOverrides& overrides) {
  const std::string path = pathIn(cacheDir);
  if (Storage.lookUp(path.c_str()) == HalStorage::Found::Yes) {
    HalFile old;
    char header[kHeaderBytes];
    if (Storage.openFileForRead("BKO", path, old) && old.read(header, sizeof(header)) == sizeof(header) &&
        isOfNewerFirmware(header, sizeof(header))) {
      LOG_ERR("BKO", "%s is of a newer firmware: not saved over", path.c_str());
      return false;
    }
  }
  if (!overrides.any()) {
    if (FileReplace::removeOwn(path.c_str())) return true;
    LOG_ERR("BKO", "Could not remove %s", path.c_str());
    FailedSaves::note();
    return false;
  }

  std::string bytes(kMagic, sizeof kMagic);
  bytes.push_back(static_cast<char>(kFormatVersion));
  BookReaderOverridesCodec::append(bytes, overrides);

  const std::string tmp = path + ".tmp";
  bool written = false;
  {
    HalFile file;
    if (Storage.openFileForWrite("BKO", tmp, file)) {
      written = file.write(bytes.data(), bytes.size()) == bytes.size();
      written = file.close() && written;
    }
  }
  if (!written || !FileReplace::replaceOwn(tmp.c_str(), path.c_str())) {
    LOG_ERR("BKO", "Could not save %s", path.c_str());
    FailedSaves::note();
    if (Storage.exists(tmp.c_str())) Storage.remove(tmp.c_str());
    return false;
  }
  return true;
}

}  // namespace BookReaderOverridesFile
