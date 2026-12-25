# Backup font for missing characters: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** a character that a reader font on the card lacks is drawn from the built-in Noto Sans, at the text's size, instead of vanishing or becoming a lookalike.

**Architecture:** the choice is made at layout time. `ParsedText::addWord` cuts a word where its font has to change and puts the missing characters in a word font slot of their own, the mechanism Publisher Fonts already uses for a word in another family (`TextBlock::WordFont`). Drawing, page prewarm, the dictionary and the section file format need no change. The question "does this font have this character" gets a path that loads and renders nothing.

**Tech stack:** C++20 without exceptions, host GoogleTest under CMake.

**Spec:** GitHub discussion #1248 and the "Behaviour" section below.

## Behaviour

- The reader's font stays the font of the text. Only characters it lacks are drawn in the backup.
- The backup is the built-in Noto Sans at the reading size. No setting. It serves reader fonts from the card (`.cpfont`, `.ttf`, `.otf`), also in the publisher's families; a built-in reading font has none.
- For each character outside ASCII, with the marks that follow it, the first that applies:
  1. the word's own font has all of it: own font;
  2. the backup has all of it: backup;
  3. the own font has the character, a blank stand-in or a lookalike (`GlyphFallback.h`): own font, as before;
  4. the own font has U+FFFD (a TrueType or OpenType font always has something to draw for it): own font, as before;
  5. otherwise: the backup, which draws its U+FFFD (a question mark in a black diamond). Text is never dropped without a trace.
- A cut made for the font is glued: no gap, no line break, no hyphen there. Cuts that exist for another reason (CJK, dashes) keep their own rule.
- Characters no font here has (Greek beyond a few letters, Hebrew, Arabic, CJK) become U+FFFD. Drawing them needs a second font from the card: `docs/future_work/backup-font.md`.

## Global constraints

- Heap: no allocation for a word its own font covers. One object per section build (`makeUniqueNoThrow`, null-checked, logged; without it the chapter is laid out as before).
- Slots: `TextBlock::kMaxWordFonts` is 8; slots 0 to 5 are the body and `BlockFontFamilies::kMaxFamilies` families, so the backup is slot 6.
- The section file format does not change, so `SECTION_FILE_VERSION` stays. The property hash takes the backup's font ID only when there is one: books in a built-in font keep their caches.
- No new user-facing text.

## Review focus

- A word whose font tables are not in memory just now: must not be taken for a word the font lacks (Task 1 and 2 tests).
- A decomposed accent (`e` + U+0301): the letter and its mark must end up in one font (Task 2).
- A long paragraph laid out in parts, a table cell, a heading at another size: the backup must have the block's size there too (Task 3).
- KOSync positions and footnote anchors in a cut word: the visible offset of each piece (Task 2).
- A publisher subset font without a character of its own text (Task 3).

---

### Task 1: ask a font for coverage without loading a glyph

**Files:** modify `lib/EpdFont/GlyphProvider.h`, `lib/EpdFont/EpdFont.{h,cpp}`, `lib/EpdFont/EpdFontFamily.cpp`, `lib/EpdFont/SdCardFont.{h,cpp}`, `lib/EpdFont/ttf/TtfFont.{h,cpp}`. Tests: `test/glyph_provider/GlyphProviderTest.cpp`, `test/sd_font_intervals/SdFontIntervalsTest.cpp`, `test/ttf_font/TtfFontTest.cpp`.

**Produces:** `virtual bool GlyphProvider::hasGlyph(uint32_t cp)` (default: `missGlyph(cp) != nullptr`), `bool EpdFont::hasGlyph(uint32_t cp) const`; `EpdFontFamily::hasGlyph` and with it `GfxRenderer::hasGlyph` use them.

- [ ] Tests: an interval hit does not ask the provider; a miss asks `hasGlyph`, never `missGlyph`; a `.cpfont` answers without opening its file, and says yes while its interval table is out of memory; a TrueType font answers for a character it has, one it lacks and U+FFFD with `renders()` unchanged, and agrees with `glyph()`.
- [ ] Run them, see them fail, implement, run `GlyphProviderTest`, `SdFontIntervalsTest`, `SdFontArenaTest`, `TtfFontTest`.
- [ ] Commit: `perf(fonts): tell whether a font has a character without loading it`

### Task 2: the backup's rule, and words cut by it

**Files:** create `lib/Epub/Epub/BackupFont.{h,cpp}`; modify `lib/Epub/Epub/ParsedText.{h,cpp}` and the CMake lists that compile `ParsedText.cpp` (`word_size_layout`, `epub_pipeline`, `cjk_layout`). Test: `test/word_size_layout/BackupFontTest.cpp`; the shim `GfxRenderer.h` there gets a font that lacks chosen characters.

**Produces:**
- `class BackupFont { BackupFont(const GfxRenderer&, int bodyFontId, const BlockFontFamilies*, int32_t backupFontId, const FontSizeLadder&); static constexpr uint8_t kSlot; std::span<const Run> runsOf(const std::string& word, EpdFontFamily::Style, uint8_t fontSlot); TextBlock::WordFont at(TextScale size) const; }` with `struct Run { size_t at; bool backup; }`. `runsOf()` is empty when the word stays whole in its own font, and allocates nothing for an ASCII word.
- `ParsedText::setBackupFont(BackupFont*)`, which survives `reset()`.

- [ ] Tests: each of the five rules above; a covered word is one token in its own slot; `na` `ï` `ve` are three glued tokens with rising visible offsets, and no line ends between them; a decomposed accent stays with its letter; a missing dash keeps its break opportunity; ASCII is never asked about; an unloaded own font keeps the word; a missing character in a family slot is judged by that family's font.
- [ ] Run them, see them fail, implement, run `WordSizeLayoutTest`, `CjkLayoutTest`.
- [ ] Commit: `feat(epub): draw the characters a font lacks in a backup font`

### Task 3: the build and the reader

**Files:** modify `lib/Epub/Epub/parsers/ChapterHtmlSlimParser.{h,cpp}`, `lib/Epub/Epub/Section.{h,cpp}`, `src/activities/reader/EpubReaderActivity.{h,cpp}`. Test: `test/epub_pipeline/BackupFontPipelineTest.cpp`; the shim there gets fonts that lack chosen characters.

**Produces:** `ChapterHtmlSlimParser::setBackupFont(int32_t backupFontId, const FontSizeLadder&)`; `int32_t Section::BuildParams::backupFontId` (by value, so params kept across a font change keep their key) and `const FontSizeLadder* backupFontSizes`; `ChapterHtmlSlimParser::resolveBackupFont(ParsedText&)`, called before each of the four `layoutAndExtractLines` calls, sets slot 6 at the block's real size.

- [ ] Tests: paragraph, heading at twice the size, paragraph of more than 96 words, table cell and list marker each carry the backup's font at their size; the property hash changes with a backup and stays as it was without one; the chapter's visible text offsets are those of the same chapter without a backup.
- [ ] Implement. The reader passes Noto Sans at the nearest size when `sdFontSystem.pointSizeOf(bodyFontId)` is not 0, in `makeSectionBuildParams()` and in the sleep screen's rebuild.
- [ ] Run `EpubPipelineTest`, `VerticalTextTest`; build `default`; compare `RAM:` and `Flash:` with master.
- [ ] Commit: `feat(reader): use noto sans for characters a card font lacks`

### Task 4: docs

- [ ] `docs/user-guide/languages-and-fonts.md`: what happens to characters a font lacks, and which scripts the built-in font does not have.
- [ ] `docs/future_work/backup-font.md` and its README row: a chosen backup family from the card; OpenDyslexic as `.otf`; device measurements still owed.
- [ ] Commit: `docs(fonts): describe the backup font and what is left`

## Validation

CI's `unit-tests` on the final tree; `default` build size against master; on a device, a book with accents, Cyrillic and Greek in the catalog's OpenDyslexic `.cpfont`, and the layout time of a Cyrillic chapter with and without the backup.
