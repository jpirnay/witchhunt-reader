# Backup font for missing characters

Asked for in [discussion #1248](https://github.com/jpirnay/witchhunt-reader/discussions/1248): a reader who needs a
dyslexia font for its letterforms has books with characters that font lacks, some of them in several scripts. The font
must stay the book's font; only what it lacks may come from another.

**Done:** an EPUB in a reader font from the card draws those characters in the built-in Noto Sans
(`lib/Epub/Epub/BackupFont.h`, plan in `docs/superpowers/plans/2026-12-24-backup-font.md`). No setting.

## A backup family from the card

The built-in Noto Sans has 1,071 characters: Latin with its accents, Vietnamese, Cyrillic, combining marks, punctuation,
superscripts and currency signs. At 14 pt alone it also has the IPA letters and three Greek ones. It has no Greek
otherwise, no Hebrew, Arabic, Indic or CJK, no arrows and one mathematical sign, so those characters are still U+FFFD
(a question mark in a black diamond) or a lookalike. They need a second family from the card, chosen by the reader or
found by the script. (OpenDyslexic has Cyrillic itself, so for that font the built-in backup adds little beyond rarer
letters, marks and signs.)

- `BackupFont` takes any font ID and its sizes, and the section key takes that ID, so the layout side is ready. The work
  is in loading the family beside the reader's font.
- A `.cpfont` body cannot have a second card family beside it: it owns the font area. Only TrueType and OpenType
  families load together (`TtfFontSet::kMaxFamilies`, 4), and the backup would take one of the slots the book's own
  families use (Publisher Fonts).
- Right-to-left and shaped scripts would have to be tried: a word cut between two fonts is shaped in pieces.
- Next step: the examples asked for in the discussion. Which scripts are missing decides between one chosen family and
  the per-script Noto families the reader already picks for whole books (`SdCardFontSystem::selectLanguageFamily`).

## OpenDyslexic as `.otf` in the Font Manager

The catalog has it as `.cpfont`, converted without the font's Greek: 1,045 characters, none of them Greek and no U+FFFD,
where the source `.otf` has 102 Greek and 84 IPA characters. As `.otf` it would keep them, and could have a second
family beside it.

## Not covered

- `.txt` and Markdown books outside the EPUB reader.
- Characters below U+0080: a font without them is not looked at.
- Ruby text and emphasis marks, which are drawn in their base's font.
- Hyphenation across a change of font inside a word. A word too long for any line ends one there, without a hyphen, as at
  a change of style (seen on a Murphy, in a table cell half a 240-pixel screen wide).
- A built-in reading font: Serif lacks the IPA letters Noto Sans has at 14 pt. The other way round, Serif has 8 arrows
  and 14 mathematical signs that Noto Sans lacks, and is not asked for them.

## Measured

On a Murphy (ESP32-S3, 2026-12-24), chapters laid out cold, Atkinson Hyperlegible Next at 14 pt, three runs each, against
the same build without the backup:

| Chapter | Without | With |
|---|---|---|
| English with accents, quotes and dashes, 25 KB, 151 pages | 1.17-1.18 s | 1.21 s |
| Russian, which this font lacks, 43 KB | 1.63-1.81 s, 24 pages: the text is not there | 1.83-1.87 s, 203 pages |

Not measured: layout time on a C3, for a chapter in a script the reader's font lacks (two or three lookups a character,
and a token more for a word with punctuation) and for one it covers (one lookup for each character outside ASCII).
