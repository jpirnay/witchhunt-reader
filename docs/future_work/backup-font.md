# Backup font for missing characters

Asked for in [discussion #1248](https://github.com/jpirnay/witchhunt-reader/discussions/1248): a reader who needs a
dyslexia font for its letterforms has books with characters that font lacks, some of them in several scripts. The font
must stay the book's font; only what it lacks may come from another.

**Done:** a reader font from the card has those characters drawn in the built-in Noto Sans (#1252), and before that in a
`.ttf` or `.otf` family the reader chooses, the Backup Font setting (`lib/Epub/Epub/BackupFont.h`, plans in
`docs/superpowers/plans/2026-12-24-backup-font.md` and `2026-12-25-backup-font-family.md`).

The built-in Noto Sans has 1,071 characters: Latin with its accents, Vietnamese, Cyrillic, combining marks, punctuation,
superscripts and currency signs. At 14 pt alone it also has the IPA letters and three Greek ones. It has no Greek
otherwise, no Hebrew, Arabic, Indic or CJK, no arrows and one mathematical sign. The card's Noto family of a script has
that script and Latin, no Greek and no Cyrillic, so the built-in font stays behind it.

## Open: more than one script at a time

- One family is chosen, so a book with Hebrew and Arabic in it needs a font with both. The reader could instead find
  the Noto family of each script it meets, as it does for a whole book (`SdCardFontSystem::selectLanguageFamily`). Four
  families load together (`TtfFontSet::kMaxFamilies`), the body's and the book's own included.
- A `.cpfont` body cannot have a second card family beside it: it owns the font area.
- A book in a language whose script the reader's font lacks still takes the Noto family of the script as its font, also
  when the chosen family has the script: its line height and the shaping of its text go by the body's font.
- The examples asked for in the discussion decide which of these is worth doing.

## OpenDyslexic as `.otf` in the Font Manager

The catalog has it as `.cpfont`, converted without the font's Greek: 1,045 characters, none of them Greek and no U+FFFD,
where the source `.otf` has 102 Greek and 84 IPA characters. As `.otf` it would keep them, and could have a second
family beside it.

## Not covered

- Characters below U+0080: a font without them is not looked at.
- Ruby text and emphasis marks, which are drawn in their base's font.
- Hyphenation across a change of font inside a word. A word too long for any line ends one there, without a hyphen, as at
  a change of style (seen on a Murphy, in a table cell half a 240-pixel screen wide).
- A built-in reading font without a chosen family: Serif lacks the IPA letters Noto Sans has at 14 pt. The other way round, Serif has 8 arrows
  and 14 mathematical signs that Noto Sans lacks, and is not asked for them.

## Measured

On a Murphy (ESP32-S3, 2026-12-24), chapters laid out cold, Atkinson Hyperlegible Next at 14 pt, three runs each, against
the same build without the backup:

| Chapter | Without | With |
|---|---|---|
| English with accents, quotes and dashes, 25 KB, 151 pages | 1.17-1.18 s | 1.21 s |
| Russian, which this font lacks, 43 KB | 1.63-1.81 s, 24 pages: the text is not there | 1.83-1.87 s, 203 pages |

On an Xteink X3 (ESP32-C3, 2026-12-25), the same book and font, on one test build that switches the backup by a setting,
runs with and without it mixed (`createSectionFile ... done: total`):

| Chapter | Without | With |
|---|---|---|
| English, 40 pages, five runs each | 1.18-1.22 s, mean 1.19 s | 1.22-1.24 s, mean 1.23 s |
| Russian, two runs each | 2.18 s, 9 pages: only the punctuation is there | 1.89 s, 51 pages |

The Russian row does not give the cost of the backup: without it each missing glyph takes the font's miss path, and a
development build logs it, about 1,100 lines in that chapter, which is probably why it is the slower one. The build
arena's peak is the same with and without the backup (43,008 bytes for the Russian chapter, 35,008 for the English one,
give or take 12).

Not measured: a chapter in a script outside ASCII that the reader's font covers (one lookup for each such character).

### A second family from the card

On an X3 (2026-12-25, CI build of 2f8d0cd13), Bookerly 12 pt from the card, with test books that embed the other
families (Publisher Fonts, Accents), which load as a chosen backup does. Two runs each:

| Families loaded | Free when a chapter's layout starts | Free on page 2 | Layout of a 25 KB chapter |
|---|---|---|---|
| 1 | 61.6 KB | 64.5-65.1 KB | 2.84-2.86 s |
| 2 (Noto Sans Hebrew) | 59.4 KB | 63.4 KB | 2.86-2.87 s |
| 4 (Hebrew, Arabic, Devanagari) | 55.2 KB | 58.6-59.1 KB | 2.99-3.01 s |

OpenDyslexic as `.otf` with Noto Sans Hebrew: 63.8 KB free alone, 61.6 KB with it, 3.09 and 3.08 s. No allocation failed,
and words in the three scripts were in order and joined inside English text.

With the setting itself (X3, 2026-12-25, CI build of #1289), Bookerly 12 pt, a 25 KB English chapter with a Hebrew word in
every four and no fonts of its own:

| Backup Font | Free on page 2 | Largest block | Layout | Pages |
|---|---|---|---|---|
| Noto Sans (the default) | 64.7 KB | 51.2 KB | 3.11-3.22 s, five runs | 37, the Hebrew as replacement signs |
| Noto Sans Hebrew | 63.2 KB | 51.2 KB | 2.85-3.01 s, five runs | 33 |
| Noto Serif JP, which has no Hebrew either | 62.5 KB | 49.1 KB | 3.14 s, one run | 37, as the default |

The arena's peak is 35.8 KB in all three. A chapter laid out with the default setting opened from its cache on the master
build before it. Not measured: a chapter with much Chinese, Japanese or Korean text drawn from the backup; one with a few
words of it was right.
