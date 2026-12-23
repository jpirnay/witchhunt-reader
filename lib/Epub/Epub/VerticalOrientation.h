#pragma once

#include <cstddef>
#include <cstdint>

// How a character is set in a vertical column: UAX #50's Vertical_Orientation (Unicode 16.0), a property of the
// character. R sideways, U upright, Tu and Tr upright or sideways with a vertical form of their own where the font
// has one.
enum class VerticalOrientation : uint8_t { R = 0, U = 1, Tu = 2, Tr = 3 };

VerticalOrientation verticalOrientationOf(uint32_t cp);

// How a book's punctuation is set down a column; the book's language decides (TypographyProfile::columnMarks).
// Standard: UAX #50 as it stands (Japanese, Korean, any other language): ：； sideways, as a Japanese font's vertical
// forms turn them, and 、。，． in the top-right corner of their cell. Mainland (CLREQ, Chinese Mainland): ：； upright
// as well, in the right half of their cell. Centred (CLREQ, Taiwan and Hong Kong): ：； upright, and every placed mark
// centred in its cell. CLREQ sets none of its pause or stop marks sideways.
enum class ColumnMarks : uint8_t { Standard, Mainland, Centred };

// ：and ；, the two marks whose orientation in a column depends on the book's language (UAX #50 Tr).
constexpr bool isColonOrSemicolon(const uint32_t cp) { return cp == 0xFF1A || cp == 0xFF1B; }

// The one place a class becomes a drawing: U and Tu upright in the reader's frame, R and Tr sideways through the
// turned frame, except ：； in a Chinese column, which stand upright. No vertical forms; uprightPlacementOf (below)
// says which upright marks the draw moves in their cell: 、。，．, ：；, ！？ in a Chinese column, the small kana.
bool drawsUpright(uint32_t cp, ColumnMarks marks);

// How an upright character is placed inside its cell from its glyph's ink box. Reflect: the comma and full stop,
// which sit at the lower left of a horizontal cell and go to the upper right of a vertical one; and in a Chinese
// column ！？, which a Simplified Chinese font draws in the left of a horizontal cell and its vertical forms in the
// right half of a vertical one (Noto Sans CJK SC: ！ from x 186-314 to 660-788 of 1000; reflected, 686-814), while a
// Traditional Chinese or Japanese font centres them, which reflecting keeps. Colon: ：；, mirrored across the column as
// Reflect does, and moved along it by the shift that reflects ：, so the two stay level as a Simplified Chinese font's
// vertical forms keep them (Noto Sans CJK SC: the same shift for both). SmallKana: the small kana, which move up and
// right. None: set as step 3 does. Where marks are centred, Reflect and Colon move halfway: the ink is centred.
enum class UprightPlacement : uint8_t { None, Reflect, Colon, SmallKana };

UprightPlacement uprightPlacementOf(uint32_t cp, ColumnMarks marks);

// The next piece the vertical draw path sets as one unit: a single upright character, or the longest run of sideways
// ones up to kMaxColumnRunBytes; either keeps the combining marks (utf8IsCombiningMark, U+3099, U+309A) and variation
// selectors (U+FE00-FE0F, U+E0100-E01EF) that follow a character, and a run never ends inside such a cluster. Returns
// the piece's length in bytes (0 at the end of `text`), and whether it is upright (drawsUpright with `marks`).
constexpr size_t kMaxColumnRunBytes = 64;
size_t nextColumnPiece(const char* text, ColumnMarks marks, bool& upright);

// The first code point of a UTF-8 string; 0 for an empty one.
uint32_t firstCodepointOf(const char* utf8);
