[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | **Languages & Fonts** | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# Languages, Scripts & Fonts

Witch Reader runs its full layout, bidirectional, and OpenType shaping pipeline on **every supported board** — including the no-PSRAM ESP32-C3 Xteink X3 and X4. This page covers supported scripts, downloadable language/hyphenation/font packs, RTL, CJK and vertical formatting, and how Witch Reader's script support compares with sibling firmwares.

For previews of all 59 reading font families in the Font Manager catalog, see **[SD Font Preview](../sd-fonts-preview.md)**. For setting your reading font, Publisher Fonts, and line spacing, see **[Settings → Reader](settings.md#reader)**.

## On this page

- [Supported Languages](#supported-languages)
- [Language, Hyphenation, Font & Interface Packs](#language-hyphenation-font--interface-packs)
  - [Interface Languages](#interface-languages)
  - [Hyphenation Packs](#hyphenation-packs)
  - [Reading Fonts](#reading-fonts)
  - [Backup Font: Characters Your Font Lacks](#backup-font-characters-your-font-lacks)
  - [Interface Packs (CJK Titles)](#interface-packs-cjk-titles)
- [Text Shaping, RTL, CJK & Vertical Formatting](#text-shaping-rtl-cjk--vertical-formatting)
  - [Complex Script Shaping (Arabic, Indic, Burmese)](#complex-script-shaping-arabic-indic-burmese)
  - [Right-to-Left (Hebrew, Jewish Languages & Arabic) and Mixed Bidi](#right-to-left-hebrew-jewish-languages--arabic-and-mixed-bidi)
  - [CJK Support (Chinese, Japanese & Korean)](#cjk-support-chinese-japanese--korean)
  - [Top-Down / Vertical Formatting (`vertical-rl`)](#top-down--vertical-formatting-vertical-rl)
  - [Multi-Script Dictionary Page, Keyboards & Search](#multi-script-dictionary-page-keyboards--search)
  - [How Witch Reader Compares with CrossPoint, CrossInk and Matcha Reader](#how-witch-reader-compares-with-crosspoint-crossink-and-matcha-reader)

---

## Supported Languages

Witch Reader renders text using the following Unicode character blocks, enabling support for a wide range of languages:

- **Latin Script (Basic, Supplement, Extended-A):** Covers English, German, French, Spanish, Portuguese, Italian, Dutch, Swedish, Norwegian, Danish, Finnish, Polish, Czech, Hungarian, Romanian, Slovak, Slovenian, Turkish, and others.
- **Cyrillic Script (Standard and Extended):** Covers Russian, Ukrainian, Belarusian, Bulgarian, Serbian, Macedonian, Kazakh, Kyrgyz, Mongolian, and others.
- **Chinese, Japanese and Korean:** With your language's font from the **Font Manager**, lines break and punctuation is spaced by CJK rules, and a book can be set in vertical columns (**Vertical Text** in **[Reader Settings](settings.md#reader)**). What is left is listed under **[Current Limitations](troubleshooting-and-limitations.md#current-limitations--roadmap)**.
- **Indic scripts (Devanagari, Bengali, Gurmukhi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam, Sinhala):** Hindi, Marathi, Nepali, Sanskrit, Konkani, Maithili, Bhojpuri, Awadhi, Magahi, Rajasthani, Dogri, Bodo and Newari (Devanagari), Bengali, Assamese and Manipuri (Meitei, written in the Bengali script), Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam and Sinhala are shaped with a TrueType family that maps their script: conjuncts are formed and vowel signs sit where the script puts them. The Font Manager offers a Noto Sans and a Noto Serif family for each script (NotoSansDevanagari, NotoSerifBengali and so on; Odia is NotoSansOriya and NotoSerifOriya), each with a Regular and a Bold file. A book in one of these languages uses an installed family of its script by itself when the reader font you chose has none of the script's letters or is a `.cpfont` font: Noto Sans if your reader font's name contains "Sans", otherwise Noto Serif (so Inter or OpenDyslexic get Noto Serif first, and so does any built-in reader font, which counts as a serif one here), and the other one when only that is installed. You can also choose the family as the reader font. If no family of the script is installed, opening the book first offers to download one (see **[Reading Fonts](#reading-fonts)**); without it, the book opens in your reader font and draws the script's letters as replacement boxes. A `.cpfont` font that has the script's letters places their vowel signs but forms no conjuncts (see **[Reading Fonts](#reading-fonts)**); the built-in fonts have none of these letters. With the language's **[hyphenation pack](#hyphenation-packs)** (Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam) a line may also end inside a word, between two syllables, without a hyphen. A chapter in these scripts takes longer to prepare the first time you open it: on the X3, a 2,593-word chapter of a Hindi novel takes 6.9 s, against 2.6 s for a Latin chapter of the same length. While you read, the next chapter is prepared in the background.
- **Hebrew:** Lines run right to left, with Latin words and numbers inside them left to right, and the niqqud (vowel points) sit on their letters. It needs a font that has the Hebrew letters, which the built-in fonts do not: the Font Manager offers **NotoSansHebrew** and **NotoSerifHebrew**, each with a Regular and a Bold file. A Hebrew, Yiddish or Ladino book uses an installed one by itself when the reader font you chose has no Hebrew letters: Noto Sans Hebrew if your reader font's name contains "Sans", otherwise Noto Serif Hebrew, and the other one when only that is installed. You can also choose the family as the reader font, or put another TrueType family's files in `/.crosspoint/fonts/<Family>/`.
- **Arabic, Persian (Farsi) and Urdu:** Lines run right to left, with Latin words and numbers inside them left to right, and the letters are joined into words, with their vowel marks placed; the end-of-ayah sign (۝) and the other number signs are drawn around the digits after them, as a Quran shows its verse numbers. This needs a TrueType family that has the Arabic letters: the Font Manager offers **NotoNaskhArabic** (a serif, Naskh) and **NotoSansArabic**, each with a Regular and a Bold file. A book in an Arabic-script language (also Pashto, Sindhi, Uyghur, Sorani Kurdish and the like) uses an installed one by itself when the reader font you chose has no Arabic letters or is a `.cpfont` font: Noto Sans Arabic if your reader font's name contains "Sans", otherwise Noto Naskh Arabic, and the other one when only that is installed. You can also choose the family as the reader font. If neither is installed, opening the book first offers to download one (see **[Reading Fonts](#reading-fonts)**); without it, the book opens in your reader font: a TrueType reader font that has the Arabic letters joins them, one without them draws replacement boxes, and a bitmap or built-in font never joins. A chapter in these languages takes longer to prepare the first time you open it: on the X3, a 2,529-word chapter of an Arabic book takes 7.9 s, against 2.5 s for a Latin chapter of the same length. While you read, the next chapter is prepared in the background.
- **Myanmar (Burmese, Mon, Shan, S'gaw Karen and the other languages of the script):** Shaped with a TrueType family that has the Myanmar letters: the vowel sign ေ and the medial ြ are drawn before their consonant, stacked consonants and kinzi take the font's forms, and the marks sit where the font puts them. The Font Manager offers **NotoSansMyanmar** and **NotoSerifMyanmar**, each with a Regular and a Bold file; their lines are taller than a Latin font's, for the stacks and the marks below, so a page holds fewer of them. A book in a Myanmar-script language uses an installed one by itself when the reader font you chose has no Myanmar letters or is a `.cpfont` font: Noto Sans Myanmar if your reader font's name contains "Sans", otherwise Noto Serif Myanmar, and the other one when only that is installed. You can also choose the family as the reader font. A bitmap or built-in font does not shape Myanmar. Burmese puts spaces between phrases, not words, so a line may also end inside a phrase, between two syllables, without a hyphen and whatever the **Hyphenation** setting: never inside a syllable, a stacked consonant or kinzi, never inside a number, and never before ၊ or ။. A justified line stretches only the spaces between phrases. Latin words in such a paragraph are hyphenated only with **Hyphenation** on. The text must be Unicode: a book in the older Zawgyi encoding shows its letters in the wrong order and with dotted circles, and the reader neither detects nor converts it, so convert such a book to Unicode on a computer before you transfer it.
- **Vietnamese:** The built-in reading fonts have its precomposed letters with their tone marks.
- **Greek:** Needs a TrueType or OpenType reading font that has the Greek letters; the built-in reading fonts have none. The menu fonts and the keyboard have Greek. With the **[hyphenation pack](#hyphenation-packs)** for Greek, books in modern spelling and in the old one with breathings and several accents (polytonic) are hyphenated; a book marked as Ancient Greek (`grc`) is not.

---

## Language, Hyphenation, Font & Interface Packs

Some language support is not built into the firmware but downloaded from the **Font Manager** (**Settings → Reader → Font Manager**, or via the web interface's **[Font Manager](../webserver.md#8-font-manager)**), so the firmware keeps its room for everything else. A pack you do not install costs nothing.

### Interface Languages

- **English** is built in. Every other interface language is a pack of its own, its menus and messages (**Language-German** and so on in the Font Manager, 10–15 KB each).
- **Getting a pack:** Picking a language under **Language** (**Settings → System**) whose pack is not on the card asks whether to download it, in one question with what else the language needs and the card lacks: its hyphenation pack, for Chinese, Japanese and Korean its [interface pack](#interface-packs-cjk-titles), and for those three, Hebrew, Arabic and Persian a [reading font](#reading-fonts) for its books. **Download** connects to Wi-Fi and installs it all in the Font Manager; leaving the Font Manager puts the new language in use (on the X3 and X4 through a quick restart). Until the pack is there, the interface stays in English. The Home screen asks once after a start when the card lacks the pack of the language you set; **No** is remembered there, and picking the language again asks again.
- **Without Wi-Fi:** Use the [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) (**Install language packs over USB afterwards** copies what your language needs over USB right after flashing: its menu texts, its hyphenation pack, and for a script the built-in fonts lack its [reading font](#reading-fonts) and, for Chinese, Japanese and Korean, its [interface pack](#interface-packs-cjk-titles)), or copy the pack to `/.crosspoint/lang/` on the card and restart: `de.cplang` for German, as named in the `Language-<Name>` folders of the firmware's repository (`assets/sd-fonts/Language-German/de.cplang`).
- A pack serves every firmware from 2.41 on. After an update the reader rebuilds the language from the pack on the card once, about a second, without a download. Texts newer than the pack are in English until the pack is updated: **Check for Updates** (**Settings → System**) offers that after the firmware check, and so does the Font Manager.
- **X4 Pro installed over its stock firmware:** The reader keeps the interface language (and its font cache) in a flash area, a `spiffs` partition of its partition table. An SD card, OTA or web-flasher install keeps the table the device came with, whose `spiffs` partition is too small for it (80 KB on the X4 Pro's factory layout, against the 128 KB the language takes since 2.41) or missing. The X4 Pro, X4 Classic, T5 S3, Murphy M3, BOOX Picco (on Onyx's table, whose `spiffs` partition is left to Onyx's data) and EEGO A4 then keep the area in their PSRAM and save it to the card as `/.crosspoint/flash-area.img` (3.4 MB) before sleeping or restarting, and when a book closes. Everything works; the first start writes the file once (a few seconds), and the first book after a start reads its TrueType font back from the card. Deleting the file only costs that rebuild. **System Information** shows it in its Flash section: **Flash area** reads "PSRAM + card", with "spiffs 80.0 KB" (or "spiffs -") below it.
- **Updating from 2.40 or 2.41RC** keeps your interface language without a download: on the first start the reader writes the language it kept in its memory to the card as its pack. Chinese, Japanese and Korean, which only 2.41RC had, are downloaded once.
- **Removing a pack** in the Font Manager, or with **Delete** under Language packs in the web interface's Font Manager, makes the interface English from the next start.

### Hyphenation Packs

- **English** is hyphenated out of the box. **German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian, Ukrainian, Dutch, Czech, Danish, Slovenian, Lithuanian, Catalan, Belarusian, Finnish, Turkish, Hungarian, Greek, Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada and Malayalam** each hyphenate with their pack (0.2–206 KB). A book in a language without its pack is laid out without hyphenation, as is a language not listed here.
- The reader picks the pack by the book's language, as the book's metadata names it.
- **Getting a pack:** With **Hyphenation** on:
  - Opening a book whose language has a pack that is not on the card asks, before the first page, whether to download it, in the same question as the book's [reading font](#reading-fonts) when that is missing too. **Download** connects to Wi-Fi and installs it in the Font Manager; leaving the Font Manager brings you back to the book, now hyphenated. **No** is remembered for that language, for every book.
  - The Home screen asks once after a start for the interface language's pack, when the card lacks it.
  - The Font Manager lists every pack as a row at the end of its list, named after its language (**Hyphenation-German** and so on), whether or not you were asked. **Download All** leaves them out.
  - Packs that CrossInk put in `/.crossink/hyphenation/` are used as they are. The [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) can also copy a language's hyphenation pack over USB right after flashing; a pack copied by hand goes to `/.crosspoint/hyphenation/`, named `hyph-<code>.cphyph` (`hyph-de.cphyph`).
- **On the X3 and X4**, a pack is copied into the reader's flash memory: when the Font Manager installs it, or at the first book that needs it ("Preparing hyphenation...", about a second for German, once). When the partition table leaves no room for it ([emergency mode](troubleshooting-and-limitations.md#emergency-mode-on-the-way-to-home-x3-x4)), it is read from the card while the book is laid out, which makes a chapter slower to prepare. The other devices read it into memory when the book opens.
- **Indic languages** break a line between two syllables of a word, without a hyphen.
- **Removing a pack** in the Font Manager, or with **Delete** under Language packs in the web interface's Font Manager, stops hyphenating that language's books.
- **Updating from 2.40 or earlier**, which had German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian and Ukrainian built in: their books are laid out once more, and are hyphenated again once their pack is installed.

### Reading Fonts

- A book in Chinese, Japanese, Korean, an Indic language, Arabic, Persian, Urdu, Hebrew or Myanmar needs a font of its script. When the reader font you chose has none of its letters, the book uses an installed Noto family of the script by itself (see **[Supported Languages](#supported-languages)**).
- **When none is installed**, opening the book asks, before the first page, whether to download the one it would use first: Noto Sans when your reader font's name contains "Sans", otherwise Noto Serif (NotoSerifDevanagari for a Hindi book in Serif, NotoNaskhArabic for an Arabic one). These families take 0.2–7.3 MB of the card. When the book's [hyphenation pack](#hyphenation-packs) is missing as well, the same question offers both. **Download** connects to Wi-Fi and installs it in the Font Manager; leaving the Font Manager brings you back to the book, now drawn in it. **No** is remembered for that script, for every book and both styles; the Font Manager still has the families.
- **`.cpfont` fonts and Indic, Arabic-script and Myanmar books:** A `.cpfont` font can hold these letters but cannot join them: conjuncts fall apart and Arabic letters stand alone. CrossPoint's fonts for the Indic scripts are such fonts, in `/.fonts` or `/fonts` on the card, and some have the same names as the families here (NotoSansBengali). A book in one of these scripts is drawn in the TrueType family as soon as it is installed, also when your reading font is a `.cpfont` one with the letters. Until then it is drawn in the `.cpfont` font, and opening it asks to download the TrueType family. A `.cpfont` family of that name in `/.crosspoint/fonts/` is one you put there: the reader offers the script's other style then, and never replaces it by itself. To read a book in a `.cpfont` font all the same, choose the font for that book in the reader menu.
- **With the interface language:** When you pick Chinese, Japanese, Korean, Hebrew, Arabic or Persian under **Language** and its pack is missing, the question about the pack offers the script's Noto Sans family too when no font for its books is installed, so that they open without another download. Noto Sans is the smaller of the two styles, and books use it also under a serif reader font. **No** to that question does not decline the font: the first book that needs it still asks.
- **Without Wi-Fi:** The [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) can copy the Noto Sans family over USB right after flashing, for Chinese, Japanese, Korean, Hebrew, Arabic, Persian and the Indic languages in its list.
- Not asked when you chose a font for the book itself, or when the book's own fonts (**[Publisher Fonts](settings.md#fonts--font-manager)**) have its letters.
- A font that lacks only some of a book's characters stays the book's font: see **[Backup Font](#backup-font-characters-your-font-lacks)** below.

### Backup Font: Characters Your Font Lacks

A book can hold characters your reading font does not have: a Hebrew quotation, a Greek word, a maths sign. The reader draws only those from another font, at the same size and also in the middle of a line. Everything else stays in your reading font, so you can keep one you chose for its letter shapes, such as a dyslexia-friendly font, for books in more than one script.

| Choosing the Backup Font | A page in OpenDyslexic with NotoSansHebrew as Backup Font |
| :---: | :---: |
| <img src="../images/settings/backup-font.png" width="200" height="347" alt="The Backup Font screen on a Murphy M3: a note that it draws the characters your reading font lacks and that only TTF and OTF fonts can be chosen, then the list Noto Sans, Bitter, NotoSansArabic and NotoSansHebrew."> | <img src="../images/settings/backup-font-page.png" width="352" height="140" alt="Part of a page on an Xteink X3: a heading and the word Hebrew in OpenDyslexic, followed by a Hebrew sentence in Noto Sans Hebrew, running right to left."> |

Without any setup, characters missing from a font on the card come from the built-in Noto Sans. It has accented Latin letters (Vietnamese included), Cyrillic, punctuation, superscripts and currency signs. It has no Greek, Hebrew, Arabic, Indic, Chinese, Japanese, Korean or Burmese letters and hardly any symbols. For those, choose a font that has them:

1. Put the font on the card: download it in the **[Font Manager](settings.md#fonts--font-manager)**, or add your own `.ttf` or `.otf` file with **Upload a font** in the [web interface](../webserver.md#8-font-manager).
2. Choose it under **Settings → Reader → Reader Font → Backup Font**.

| Missing characters | Fonts in the Font Manager |
| --- | --- |
| Hebrew | NotoSansHebrew, NotoSerifHebrew |
| Arabic, Persian, Urdu | NotoSansArabic, NotoNaskhArabic |
| Hindi, Marathi, Nepali, Sanskrit | NotoSansDevanagari, NotoSerifDevanagari |
| Another Indic script, Burmese | The Noto Sans or Noto Serif family named after the script (Odia is NotoSansOriya) |
| Japanese, Chinese, Korean | NotoSansJP, NotoSansSC (Simplified), NotoSansTC (Traditional), NotoSansKR, and the same in NotoSerif |
| Greek, maths signs, arrows | None made for these: upload a `.ttf` or `.otf` font that has them |

Good to know:

- **One font for all books.** You choose one Backup Font, and most Noto families have one script and Latin letters. A book that lacks both Hebrew and Arabic needs a font with both. When your reading font is one from the card, the built-in Noto Sans still draws what the Backup Font lacks too. What no font has shows as � or a similar sign.
- **Only `.ttf` and `.otf` fonts can be chosen**, and the reading font must be a `.ttf`, `.otf` or built-in one. A `.cpfont` reading font can only be used alone: the setting has no effect with it, and its screen says so.
- **Your reading font is a `.cpfont`** (the Font Manager's OpenDyslexic is one)? Upload the `.ttf` or `.otf` files of the same font under a family name of their own, such as `OpenDyslexicOTF`, and choose that as your reading font.
- **A whole book in another script** takes an installed Noto family of its script for all of its text when your font has none of its letters (see **[Reading Fonts](#reading-fonts)**), whatever the Backup Font is.
- It works in EPUB, TXT and Markdown books. After you change it, each chapter is prepared once more when you open it; your place is kept.

#### Smaller Files for a Font with Chinese and Latin Letters

Some TrueType and OpenType families, such as [GenKiMin EB Garamond](https://github.com/sungyachang/GenKiMin-EBGaramond), combine Chinese characters with Latin letters that have real italics. The italic files often contain a second copy of each Chinese character. Removing these duplicates saves space while keeping the Latin italics. The same approach works for Japanese and Korean.

In EPUB, TXT and Markdown, the reader tries Italic then Regular for each character, or Bold Italic then Bold (Regular if there is no Bold). It repeats this check in each Backup Font before moving to the next family. Chinese characters drawn upright may lose the visible emphasis of italics.

**When it helps**

- If the italic files are about as large as the upright ones, you can save space on the card. The four files of GenKiMin EB Garamond TW shrink from about 61 MB to 32 MB.
- If the upload page says the family is too large for the reader's font area, compacting can help when an italic file is too large. The reader maps one style at a time, so only the largest style needs to fit. Compacting leaves Regular and Bold complete.

**When you can skip it**

- The family has no italic files, like the Noto families in the Font Manager. The reader can slant the upright letters itself.
- You just want to combine a Latin font and a Chinese font. Choose the Latin font as your reading font and the Chinese one as your Backup Font.

**How to make a compact family**

[font-family-compact v0.2.0](https://github.com/sungyachang/font-family-compact/releases/tag/v0.2.0) runs on your computer. These steps use Python 3.11 or later, Git and [pipx](https://pipx.pypa.io/). Other installation options are available in [English](https://github.com/sungyachang/font-family-compact/blob/v0.2.0/README.md) and [繁體中文](https://github.com/sungyachang/font-family-compact/blob/v0.2.0/README.zh-TW.md).

1. Install the tool with `pipx install git+https://github.com/sungyachang/font-family-compact.git@v0.2.0`.
2. Put the family's static `.ttf` or `.otf` files together in a folder called `MyFont`. Regular and Italic are enough. Include Bold and Bold Italic if you have them.
3. Preview the savings with `font-family-compact MyFont --dry-run`.
4. Run `font-family-compact MyFont -o smaller`. The tool leaves your originals untouched and writes the new family in a subfolder of `smaller`. The family name ends in “Compact”.
5. In the [web interface](../webserver.md#8-font-manager), choose **Upload a font** and upload all the new font files together. Select the new family on the reader and check a page with both italic and bold italic text. Once satisfied, you can remove the old family from the card.

Good to know:

- **Keep the originals on your computer.** Witch Reader 2.60 and earlier and readers without this fallback can show � for the removed characters.
- The default settings keep Chinese glyphs whose outlines or metrics differ, including genuinely slanted glyphs. Such families may shrink very little.
- Check the font's licence before modifying it or sharing the smaller files.

### Interface Packs (CJK Titles)

The menu fonts hold Latin, Cyrillic, Greek, Hebrew and Arabic letters. Arabic, Persian and Urdu titles, authors and chapter names are joined and run right to left in every menu font, with no download: vowel marks are centred over their letter, and lam-alef is the only ligature. For book titles, authors and chapter names in other scripts, on the screens outside a book, the Font Manager offers interface packs. They install like a font, are not offered as reading fonts, and are left out of **Download All**.

- **ChineseUI, ChineseTradUI, JapaneseUI, KoreanUI** (1.6–3.3 MB each): CJK titles are drawn whole instead of with boxes for the characters the menu fonts lack. A title with Japanese kana takes the Japanese pack first and one with Hangul the Korean one; any other takes the interface language's region first, then Simplified Chinese, Traditional Chinese, Japanese and Korean, so one title keeps one region's character forms. Inside a book, the book's own font draws them.
- Indic and Myanmar titles have no interface pack yet: see **[Current Limitations](troubleshooting-and-limitations.md#current-limitations--roadmap)**.

---

## Text Shaping, RTL, CJK & Vertical Formatting

Small ESP32 e-readers often treat text as a flat sequence of pre-rendered bitmaps, which breaks as soon as a book uses joining letters, stacked vowel marks, mixed left-to-right and right-to-left lines, or vertical columns. Witch Reader runs its full layout, bidirectional, and OpenType shaping pipeline on **every supported board** — including the no-PSRAM ESP32-C3 Xteink X3 and X4 (all screenshots below come straight from an X3).

### Complex Script Shaping (Arabic, Indic, Burmese)

When a chapter is prepared for the first time, Witch Reader runs an OpenType GSUB/GPOS shaper (ported from HarfBuzz 14.5) over the book's TrueType font and stores the shaped glyph runs in the chapter cache on the SD card, so subsequent page turns draw straight from the cache with no shaping delay:

- **Arabic, Persian & Urdu (18+ Arabic-script languages):** Covers all three Unicode Arabic blocks (`U+0600–06FF`, Arabic Supplement `U+0750–077F`, and Arabic Extended-A/B `U+0870–08FF`) with full contextual joining, cursive attachment (`curs`), UTR #53 modifier mark reordering, and GPOS mark-to-base/mark-to-mark placement matching HarfBuzz across the shipped Noto fonts. Selects OpenType language-system tags (`ARA`, `FAR`, `DRI`, `URD`, `PAS`, `SND`, `UYG`, `KUR`, `KSH`) from the book's language metadata; shapes **all** Unicode Arabic number signs (`۝` end-of-ayah, year, footnote, page, samvat, pound/piastre) around European, Arabic-Indic, and Extended Arabic-Indic digits; merges styled/colored standalone diacritic spans back onto their base letter (important for tajweed-colored Qurans); keeps up to 16 code points of cluster context across inline `<span>` cuts so ligatures (`الله`, `لا`) stay whole; and preserves meaningful Persian/Urdu `ZWNJ` half-spaces and `ZWJ` joiners while still stripping watermark runs.
- **Indic scripts (10 scripts) & Burmese (18 Myanmar-script languages):** Forms consonant conjuncts, half-forms, reph, stacked consonants and kinzi, keeps meaningful `ZWJ`/`ZWNJ` joiners intact, places vowel signs around their base, shapes Indic text embedded inside right-to-left paragraphs, and breaks lines cleanly at syllable boundaries (without inserting hyphens) when an Indic hyphenation pack is installed (12 languages) or in Myanmar-script text (Burmese, Mon, Shan, Karen, Rakhine, `pi-Mymr`, and others). Indic and Burmese book titles, chapter names, and TOC entries are also shaped in the UI when the book's font maps their script.
- **Automatic script fonts & script-aware e-ink stem fitting:** Opening a book in a script your current reading font lacks automatically switches to an installed Noto family for that script (or offers to download it from the **Font Manager**). TrueType outlines are fitted to the e-ink pixel grid using script-specific references — locking **Arabic** baseline joins (`ـ` tatweel) and verticals (`ل`, `ح`), **Devanagari** and **Bengali** shirorekha headlines (shifting marks above in lockstep), and **Myanmar** top lines onto crisp pixel rows.

### Right-to-Left (Hebrew, Jewish Languages & Arabic) and Mixed Bidi

- **Full Unicode 17 Bidirectional layout & HTML/CSS isolation:** Honors HTML `dir="ltr|rtl|auto"`, `<bdi>`, `<bdo>`, and CSS `unicode-bidi` (`isolate`, `isolate-override`, `plaintext`) — even when publisher CSS is disabled — along with complete Unicode 17 bidi classes for Hebrew points, cantillation (`te'amim`), and Yiddish/Hebrew presentation ligatures (`U+FB1D–FB4F`, including Ladino varika `U+FB1E`), plus UAX #9 bracket-pair and mirroring fixes. Embedded English titles, numbers, percentages, and punctuation stay in the right reading order on **99.9%** of tested book lines.
- **Hebrew & Jewish language support:** Automatically detects **Hebrew** (`he` and legacy `iw`), **Yiddish** (`yi`), **Ladino / Judeo-Spanish** (`lad`), **Judeo-Arabic** (`jrb`), and any `*-Hebr` tag (while respecting script-subtag vetoes so `lad-Latn` stays Latin) for RTL layout, RTL page turns, and automatic `NotoSansHebrew` / `NotoSerifHebrew` font selection.
- **Reverent Hebrew Divine Name (`יהוה` → `ה׳`):** Automatically substitutes the Tetragrammaton with **`ה׳`** using the proper Hebrew **geresh** (`U+05F3`), matched in logical order before bidi reversal while transparently ignoring interleaved or trailing niqqud and cantillation marks — even when trailing marks cross an inline `<span>` boundary.
- **Complete right-to-left reading flow & calendar:** With **Page Turn Buttons** on *Follow Book* (the default), physical buttons, touch tap/swipe zones, 10-page skips, chapter progress bars (filling right-to-left), and **Go to %** all follow RTL book progression. **First Day of Week** under Clock Settings supports **Saturday** alongside Monday and Sunday for Arabic and Persian calendars and weekly reading stats.
- **Live-joined Arabic & RTL keyboard entry:** The on-screen keyboard entry field (search, bookmarks, Wi-Fi) joins Arabic letters live as you type (including `lam-alef` ligatures and isolated Hamza) and maps the caret, block cursor, and touch taps accurately between visual joined glyphs and logical text for both Arabic and Hebrew.

| Devanagari shaping (Hindi) | Hebrew RTL + mixed bidi, niqqud & `ה׳` | Arabic RTL OpenType shaping |
| --- | --- | --- |
| <img src="../images/languages/shaping-hindi.png" width="220" height="330" alt="A page of Premchand's Gaban in Hindi on an Xteink X3 set in Noto Serif Devanagari, showing shaped conjuncts, reph, vowel signs and connected headlines."> | <img src="../images/languages/rtl-hebrew-bidi.png" width="220" height="330" alt="A Hebrew bidirectional test page on an Xteink X3 set in Noto Sans Hebrew, showing mixed Hebrew with embedded English (The Book of Ruth), numbers (25, 3.50, 14%), pointed biblical Hebrew with niqqud and reverent ה׳ rendering."> | <img src="../images/languages/rtl-arabic.png" width="220" height="330" alt="A page of Jurji Zaydan's Rihla ila Urubba in Arabic on an Xteink X3 set in Noto Naskh Arabic, showing contextual OpenType letter joining, lam-alef ligatures, vowel marks and justified right-to-left lines."> |

### CJK Support (Chinese, Japanese & Korean)

- **Region-accurate line breaking & typography:** Applies distinct punctuation compression rules for **Mainland Simplified Chinese (CLREQ)**, **Taiwan/Hong Kong Traditional Chinese & Classical Chinese (CLREQ)**, **Japanese (JLREQ)**, and **Korean (KLREQ)**, plus automatic CJK–Latin quarter-em spacing, kinsoku rules, a dedicated CJK line-spacing grid (1.2× to 3.0× text size), whole-character paragraph indents, `<ruby>` furigana/pinyin annotations, all 10 CSS `text-emphasis` styles (filled and open dot, circle, double-circle, triangle, sesame), Hangul Jamo NFC composition, and Vietnamese NFD canonical-order recomposition.
- **Interface & titles outside a book:** Downloadable CJK interface packs (**ChineseUI**, **ChineseTradUI**, **JapaneseUI**, **KoreanUI**) render CJK titles, authors, and chapters cleanly in the Library, Home, and Table of Contents.
- **CJK StarDict dictionaries:** Automatically extends the highlight across the longest matching dictionary headword starting at the cursor (up to 12 characters, skipping ruby readings) and displays both the longest match and up to two shorter prefix matches (see [Dictionary](../dictionary.md#chinese-japanese-and-korean)).

### Top-Down / Vertical Formatting (`vertical-rl`)

- **Automatic or manual vertical columns:** **Settings → Reader → Vertical Text** (*Automatic* by default; also toggleable per book in the reader menu, and per language with a [reading profile](reading.md#defaults)) lays Chinese, Japanese, and Korean books out in vertical columns reading top-to-bottom, advancing right-to-left across the screen whenever the book's CSS or right-to-left page progression asks for it.
- **Vertical typesetting details:** Places furigana/ruby and emphasis dots alongside their columns, rotates brackets, quotes, ellipses, and dashes, shifts small kana (`っ`, `ゃ`, `ッ`, `ァ`) and punctuation (`、`, `。`) into their vertical cell positions, and sets CSS `text-combine-upright` (*tate-chu-yoko*, such as upright `13` in `第13章`) horizontally across a single character cell while turning longer Latin words and years sideways.
- **RTL navigation & vertical dictionary:** Pages turn right-to-left automatically, and in dictionary word selection **Up / Down** step down a column while **Left / Right** jump between columns.

| Horizontal CJK (Traditional Chinese) | Vertical Japanese: ruby & sideways Latin | Vertical Japanese: `tate-chu-yoko` & small kana |
| --- | --- | --- |
| <img src="../images/languages/cjk-chinese.png" width="220" height="330" alt="A page of Dream of the Red Chamber in Traditional Chinese on an Xteink X3 set in Noto Serif TC, showing CJK kinsoku line breaking and punctuation spacing."> | <img src="../images/languages/vertical-ruby.png" width="220" height="330" alt="Vertical Japanese (vertical-rl) on an Xteink X3 set in Noto Serif JP showing right-to-left columns, furigana ruby beside kanji, vertical quotation brackets, vertical link underline and sideways Latin text (Winterfell, 1998)."> | <img src="../images/languages/vertical-tatechuyoko.png" width="220" height="330" alt="Vertical Japanese on an Xteink X3 showing upright combined digits 13 in 第13章 (tate-chu-yoko), vertically positioned small kana, and rotated ellipses, dashes and brackets."> |

### Multi-Script Dictionary Page, Keyboards & Search

- **Script-aware dictionary page with merged IPA:** Latin lookups draw in Noto Sans with ~100 IPA phonetic symbols; CJK lookups and bilingual definitions containing letters the dictionary font lacks automatically switch to the book's reading font (ignoring arrows, punctuation, and symbols so English entries keep their pronunciation font). All 26 Font Manager Noto script families (10 Indic scripts, Arabic, Hebrew, Myanmar — Sans and Serif/Naskh) carry the full **IPA phonetic alphabet** alongside Noto Latin, so bilingual dictionaries (e.g. English–Arabic, English–Hebrew, English–Hindi, English–Burmese) render both the target script and phonetic pronunciations cleanly in one font. Missing IPA symbols, StarDict dingbat bullets, and Oxford/PocketBookDic curved angle brackets fall back cleanly instead of drawing boxes.
- **Shaped HTML & plain-text definitions:** Both HTML (`sametypesequence=h`, up to 16 KB) and **plain-text** definitions containing Arabic, Indic, or Myanmar text run through the full EPUB shaping and bidi layout engine (and the footnote popup shares this path).
- **Cross-language lookup intelligence:** Word selection keeps shaped glyph runs whole and moves in reading order on RTL and vertical CJK pages. Lookups strip guillemets/CJK/fullwidth/Spanish punctuation, retry non-ASCII lowercase across Latin, Greek (including final `ς`), and Cyrillic, strip French and Italian elisions (`l’histoire` → `histoire`, `dell'acqua` → `acqua`) and English contractions (`they're` → `they`), retry without Hebrew niqqud/cantillation/Ladino varika or Arabic harakat (preserving shaddah, maddah, and hamza), try hyphenated compound parts, and offer **"Did you mean?"** fuzzy suggestions on a miss. *(Note: bilingual script switching checks the active book's reading font, so an English book using an English–Burmese or English–Arabic dictionary needs a reading font that covers that script.)*
- **11 on-screen keyboard layouts & folded book search:** Includes **Greek (`Ελληνικά`)**, **Hebrew**, **Arabic** (with live letter joining and visual-to-logical RTL caret), 4 Cyrillic layouts (Russian, Ukrainian, Belarusian, Kazakh), and 4 Latin layouts. In-book search automatically folds Latin accents (`café` ↔ `cafe`), ligatures and special letters (`ß` ↔ `ss`, `æ` ↔ `ae`, `œ` ↔ `oe`, `ø`/`ł`/`đ`/`ı`), Greek tonos/dialytika/final `ς`, curly quotes and dashes, and strips soft hyphens, `ZWJ`/`ZWNJ`, and bidi marks.

*(See also the 10-script gallery on the [README](../../README.md) showing English, Hebrew, Arabic, Hindi, Bengali, Tamil, Burmese, vertical Japanese, Chinese and Korean on an X3, [Dictionary](../dictionary.md), and [Text Shaping](../text-shaping.md) for the technical architecture.)*

### How Witch Reader Compares with CrossPoint, CrossInk and Matcha Reader

All four firmwares share the [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader) lineage for compact ESP32 e-readers, but each focuses on different strengths. Verified directly against source on **2026-12-10** (`witchhunt-reader` `master` `d1c2205ed`, [CrossPoint](https://github.com/crosspoint-reader/crosspoint-reader) `develop` `485a00ca5`, [CrossInk](https://github.com/uxjulia/CrossInk) `development` `8d46f4617` / `main` `d53849e1c`, and [Matcha Reader](https://github.com/eszter007/matcha-reader) `develop` `055f5f38a`; all four evolve quickly):

| Capability | Witch Reader | CrossPoint (`develop`) | CrossInk (`development`) | Matcha Reader (`develop`) |
| --- | --- | --- | --- | --- |
| **Primary focus** | Full CSS layout, complex-script shaping, vertical CJK, C3+S3 parity | Broad board support, highlights/clippings, plugins | Polished UI/UX, modular packs, refined everyday reading | Japanese & Chinese reading and language learning |
| **TrueType (`.ttf`/`.otf`) on C3 (X3 / X4)** | ✅ Flash glyph store + script-aware stem fitter (Latin, CJK, Arabic, Devanagari, Bengali, Myanmar) | ❌ `.cpfont` only (TTF + FreeType auto-hint on S3/PSRAM) | ❌ `.cpfont` only (TTF on S3/PSRAM) | ❌ `.cpfont` only (TTF on S3/PSRAM) |
| **Indic (10 scripts)** | ✅ OpenType `OtShaper`, 12 Indic syllable hyphenation packs, Indic inside RTL, shaped UI titles | ✅ OpenType `OtShaper` (`ComplexShaper` on TTF & `.cpfont` blobs); no Indic hyphenation | ✅ OpenType `OtShaper` (on `development`, not yet `main`) | ✅ OpenType `OtShaper` (inherited from CrossPoint) |
| **Burmese (Myanmar script)** | ✅ OpenType shaping (`OtMyanmar`, 18 languages) + syllable line breaks + stem fitter | ❌ Not shaped | ❌ Not shaped | ❌ Not shaped |
| **Arabic / Persian / Urdu** | ✅ HarfBuzz 14.5 GSUB/GPOS (all 3 Unicode blocks, language tags, tajweed spans, end-of-ayah/number signs, Arabic stem fitter, live-joined Arabic keyboard, Saturday week start) | ⚠️ Presentation forms only; unjoined keyboard entry | ⚠️ Presentation forms only (RTL + RTL clippings); no Arabic keyboard | ⚠️ Presentation forms only (CJK-focused) |
| **Hebrew, Jewish languages & mixed Bidi** | ✅ 99.9% book-line bidi, `<bdi>`/`<bdo>`/`unicode-bidi`, logical `ה׳` (`U+05F3`) across cantillation/spans, `he`/`iw`/`yi`/`lad`/`jrb`, RTL buttons/taps/bars | ⚠️ 52.6% book-line bidi; visual `'ה` (ASCII apostrophe); taps/swipes RTL only | ⚠️ CrossPoint bidi base + RTL clipping selection & gesture reversal | ⚠️ CrossPoint bidi base |
| **Vertical CJK (`vertical-rl`) & regional CJK** | ✅ Automatic & per-book, CLREQ/JLREQ/KLREQ punctuation, ruby, emphasis dots, `tate-chu-yoko`, vertical dict | ❌ Horizontal only | ❌ Horizontal only | ✅ Native tategaki, vertical punctuation/small kana, furigana scaling (40–70%) |
| **Multi-script dictionary page** | ✅ Auto script font switch, IPA merged into all 26 Noto script families, shaped HTML & plain-text definitions, niqqud/harakat/elision stripping, "Did you mean?", CJK longest-prefix | ⚠️ Reader font only; strips Hebrew/Arabic vowel marks; no plain-text shaping or IPA script families | ⚠️ Reader font only; strips Hebrew/Arabic vowel marks & French elisions; suggestions | ✅ Custom JP/ZH engine: word segmentation, Japanese deinflection, Yomitan/pitch accent, Anki mining |
| **Keyboards & folded search** | ✅ 11 layouts (incl. Greek, Hebrew, live-joined Arabic + RTL caret); accent/ligature/Greek-tonos-folded book search | ⚠️ 10 layouts (no Greek, no live-joined Arabic caret); no folded in-book search | ⚠️ 9 layouts (no Arabic or Greek) | ⚠️ 10 layouts (no Greek) |
| **CSS layout & extras** | ✅ Floating images, 8-col tables, Markdown, Publisher Fonts, Weather | ✅ Highlights/clippings, on-device plugins | ✅ Polished UI, guide dots, inline images/tables, modular SD packs, `inky` web tool | ✅ Manga reader mode, embedded book fonts, separate Latin/CJK profiles, language-split stats |

OPDS 2 and library loans were checked again on **2026-12-13** against CrossPoint `develop` `e204e6860`: both read OPDS 2 catalogs, and neither borrows Readium LCP library loans yet, since both go through the Free-Ink LCP service, which is not certified yet.

**Which one should you pick?**

- Pick **Witch Reader** if you read Arabic/Persian/Urdu, Hebrew/Yiddish/Ladino, Indic languages, or Burmese, want **TrueType + OpenType shaping + vertical CJK + Publisher Fonts** working identically on an **X3/X4** (no PSRAM) as well as S3 boards, use bilingual multi-script StarDict dictionaries, or want floating images, 8-column tables, and Markdown.
- Pick **Matcha Reader** if your main goal is studying Japanese or Chinese — its Japanese deinflection, Yomitan/pitch-accent dictionaries, furigana sizing, Anki sentence mining, and manga mode are built specifically for that workflow.
- Pick **CrossInk** if visual polish and a streamlined, refined UI/UX are your top priority.
- Pick **CrossPoint** if you want highlights & clippings (`My Clippings.txt`), on-device plugins, or boards Witch Reader does not support (such as M5Stack PaperMono or Metalio E-Ink 4).

For the full feature-by-feature and measured speed comparison with CrossPoint, see [Feature Comparison](../feature-comparison.md).

---

[← Previous: File Transfer, OPDS & KOReader Sync](transfer-and-sync.md) · [User Guide](../../USER_GUIDE.md) · [Next: Settings Reference →](settings.md)
