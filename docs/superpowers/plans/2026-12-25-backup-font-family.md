# Backup Font setting: implementation plan

**Goal:** the reader chooses a `.ttf`/`.otf` family on the card that draws the characters the reading font lacks, before the built-in Noto Sans does.

**Architecture:** the layout side of `BackupFont` takes a list of fonts (`BackupFontSet`) instead of one: the chosen family, then the built-in Noto Sans, each in a word font slot of its own. The chosen family is loaded beside the reading font as Publisher Fonts' accent families are. The setting is one row in `SettingsList.h`, stored by family name.

**Spec:** GitHub discussion #1248, and the behaviour below, which the user approved on 2026-12-25.

## Behaviour

- Default: no card family. Everything is as before, and no chapter is laid out again.
- The options are the built-in Noto Sans (the default) and the card's `.ttf`/`.otf` families. A `.cpfont` family is not offered.
- The reading font stays the font of everything it covers. A missing character is asked of the chosen family first, then of Noto Sans.
- Beside a `.cpfont` reading font the setting has no effect, and its picker says so. Beside a built-in reading font it works.
- Families loaded together: body, backup, then the book's accent families, four at most. What does not fit is left out from the end, so the least used accent goes first.
- A book in a language whose script the reading font lacks still takes the Noto family of its script as its font.

## Constraints

- Slots: `TextBlock::kMaxWordFonts` is 8; the backups are slots 6 and 7. The section file format does not change.
- The property hash takes the fonts' IDs in order and only those there are: with Noto Sans alone the key is today's.
- Whether a family is TrueType is kept with its name (`SdCardFontRegistry`), so the settings rows do not read the family list again.

## Tasks

1. `BackupFontSet`, `BackupFont` with several fonts, `ParsedText`, the parser, `Section::BuildParams` and its key. Tests: `test/word_size_layout/BackupFontTest.cpp`, `test/epub_pipeline/BackupFontPipelineTest.cpp`.
2. `SdCardFontRegistry::outlineCount()/outlineName()/outlineIndex()`. Test: `test/ttf_font/RegistryOnDemandTest.cpp`.
3. The setting: field, row, persistence, installer clean-up, the note in the picker, strings in every language, web help. Tests: `FontInstallerTest`, `SettingInfoOptionsTest`.
4. Loading: `chooseEpubFonts()`, the reader's and the sleep path's `BackupFontSet`, the missing-language offer.
5. Docs with the X3's memory figures; device run; PR.

## Review focus

- The same family as reading font and backup: loaded once, asked once.
- The family removed from the card, or replaced by a `.cpfont` one of that name.
- A character neither font has; a letter one font has and its mark only the other.
- The backup not loaded because the set did not fit: the chapter's key must not claim it.
