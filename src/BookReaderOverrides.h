#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// A book's own reader settings. Each value is -1 (the SD family name empty) while the book follows the global
// setting, otherwise the value the book is read with.
//
// The field names keep the "Override" suffix they had as RecentBook members.
struct BookReaderOverrides {
  // Each settable value, in the order a file stores them. APPEND ONLY: a file written by an older firmware holds the
  // leading fields and a newer one more, and both are read by position (BookReaderOverrides::setFromStored).
  enum class Field : uint8_t {
    EmbeddedStyle,
    ImageRendering,
    FontFamily,
    FontSize,
    BionicReading,
    ParagraphAlignment,
    TextAntiAliasing,
    Hyphenation,
    FontSizeNormalization,
    GuideDots,
    InlineFootnotePreviews,
    LineSpacing,
    VerticalText,
    PublisherFonts,
    // Not in recent.json, which carried the fields above before the settings moved to the book's folder: these exist
    // only in overrides.bin.
    MarginHorizontal,
    ExtraParagraphSpacing,
    TextDarkness,
    // The reading profile picked for the book. A choice, not a value the book is read with: no setting is behind it.
    Profile,
    FontWeight,
    WordSpacing,
    CharacterSpacing,
    Count
  };
  static constexpr uint8_t kFieldCount = static_cast<uint8_t>(Field::Count);
  // The fields recent.json carried (JsonSettingsIO's keys), the leading ones.
  static constexpr uint8_t kLegacyFieldCount = static_cast<uint8_t>(Field::MarginHorizontal);

  // The highest id a reading profile can have. Whatever hands out ids takes its bound from here.
  static constexpr int8_t kMaxProfileId = 126;

  // The numbering a stored value is in. Font sizes and line-spacing steps have been renumbered before; every file
  // that stores them stamps the numbering it used, and setFromStored() converts from it.
  struct Numbering {
    uint8_t fontSizeOrder;
    uint8_t lineSpacingOrder;
  };
  // The numbering this firmware writes.
  static Numbering current();

  // 0 = off, 1 = on.
  int8_t embeddedStyleOverride = -1;
  // CrossPointSettings::IMAGE_RENDERING.
  int8_t imageRenderingOverride = -1;
  // CrossPointSettings::FONT_FAMILY. Never set together with sdFontFamilyOverride.
  int8_t fontFamilyOverride = -1;
  // An SD-card font family by name.
  std::string sdFontFamilyOverride;
  // A point size (see CrossPointSettings::fontPointSize).
  int8_t fontSizeOverride = -1;
  // 0 = off, 1 = on.
  int8_t bionicReadingOverride = -1;
  // CrossPointSettings::PARAGRAPH_ALIGNMENT.
  int8_t paragraphAlignmentOverride = -1;
  // CrossPointSettings::TEXT_ANTI_ALIASING.
  int8_t textAntiAliasingOverride = -1;
  // 0 = off, 1 = on.
  int8_t hyphenationOverride = -1;
  // 0 = off, 1 = on.
  int8_t fontSizeNormalizationOverride = -1;
  // 0 = off, 1 = on.
  int8_t guideDotsOverride = -1;
  // 0 = off, 1 = on.
  int8_t inlineFootnotePreviewsOverride = -1;
  // A LineSpacingStep (lib/Epub/Epub/LineSpacing.h), as CrossPointSettings::lineSpacing stores it.
  int8_t lineSpacingOverride = -1;
  // CrossPointSettings::VERTICAL_TEXT.
  int8_t verticalTextOverride = -1;
  // CrossPointSettings::PUBLISHER_FONTS.
  int8_t publisherFontsOverride = -1;
  // The left and right margin in pixels, as CrossPointSettings::screenMarginHorizontal stores it.
  int8_t marginHorizontalOverride = -1;
  // 0 = off, 1 = on.
  int8_t extraParagraphSpacingOverride = -1;
  // CrossPointSettings::TEXT_DARKNESS.
  int8_t textDarknessOverride = -1;
  // -1 nothing picked, 0 "None" picked, 1 to kMaxProfileId that profile's id.
  int8_t profileOverride = -1;
  // CrossPointSettings::FONT_WEIGHT.
  int8_t fontWeightOverride = -1;
  // Steps of lib/Epub/Epub/TextSpacing.h, as CrossPointSettings::wordSpacing and characterSpacing store them.
  int8_t wordSpacingOverride = -1;
  int8_t characterSpacingOverride = -1;

  // The value of `field`, -1 while the book follows the setting.
  int8_t get(Field field) const;
  // Takes `stored`, as a file of `numbering` holds it, when it is a value `field` can have, and -1 (follow the
  // setting) when it is not: absent (pass -1), out of range, or a size or step no numbering knows. A file is never
  // trusted to hold only what this firmware would have written.
  void setFromStored(Field field, int stored, Numbering numbering);
  // Takes an SD family name as a file holds it. A family by name and a built-in family are never both set: the name
  // wins, as the reader resolves it.
  void setSdFontFamilyFromStored(std::string name);

  // Takes each value `after` has otherwise than `before`: a change made to other settings than these.
  void takeChanges(const BookReaderOverrides& before, const BookReaderOverrides& after);

  // True when the book has a setting of its own.
  bool any() const;
  bool operator==(const BookReaderOverrides& other) const = default;
};

// A book's settings as bytes, the same in every file that stores a set of them: the font-size and line-spacing
// numbering they are in, the count of values, the values (int8, in Field order), the SD family name's length and its
// bytes. Fields are only appended, so a newer firmware writes a larger count and an older one a smaller.
namespace BookReaderOverridesCodec {

// Appends `overrides` to `out`, in this firmware's numbering. A caller who appends several sets makes the room first:
// this grows the string without asking the heap.
void append(std::string& out, const BookReaderOverrides& overrides);

// Reads the settings at the start of `bytes` into `out` and returns how many bytes they take, so that what follows
// can be read. 0, leaving `out` as it was, when they are cut short or name a longer family than the settings can hold.
// A value a field cannot have follows the setting (BookReaderOverrides::setFromStored).
size_t read(std::string_view bytes, BookReaderOverrides& out);

// The most bytes append() adds, for a caller to make room by.
inline constexpr size_t kMaxBytes = 3 + BookReaderOverrides::kFieldCount + 1 + 63;

}  // namespace BookReaderOverridesCodec

// A book's own settings on the card: overrides.bin in its cache folder (/.crosspoint/epub_<hash>/), where they stay
// for as long as the book does. Layout in docs/file-formats.md. The folder moves with the book (BookRelocation), and
// a cache clear keeps the file as reading state (BookCache::isReadingState).
namespace BookReaderOverridesFile {

inline constexpr char kName[] = "overrides.bin";

enum class Loaded : uint8_t {
  Yes,
  None,    // no file, or not one this firmware can read (logged): a save may write over it
  Failed,  // the card gave an error, the heap had no room, or a newer firmware wrote it (logged): the book may have
           // settings, and they are not to be written over
};
// Reads the book's settings into `out`, which stays as it was unless the answer is Yes. A value in the file that a
// field cannot have follows the setting (BookReaderOverrides::setFromStored).
Loaded load(const std::string& cacheDir, BookReaderOverrides& out);

// Writes `overrides`, replacing the file whole so a cut write never leaves a torn one, or removes the file when the
// book has no setting of its own. False when that failed, logged, and for a file a newer firmware wrote: after going
// back to this one it stays for the way forward.
bool save(const std::string& cacheDir, const BookReaderOverrides& overrides);

}  // namespace BookReaderOverridesFile
