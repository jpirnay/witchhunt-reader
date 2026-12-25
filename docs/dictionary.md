# Dictionary

*Ported from [crosspoint-reader](https://github.com/crosspoint-reader/crosspoint-reader), where the feature and this document originate: PR #2583 by Uri Tauber, with contributions from William Floyd, Thiago Kenji Okada, Justin Mitchell, Ryan Hitchman, Kurtis Grant, kemonine and DustinHu. Adapted here for this device — see the notes on background work, fonts, web tools and dictionary switching below.*

Look up words offline while reading an **EPUB** using **StarDict** dictionaries stored on the SD card. You can install and check dictionaries from your browser, bind button presses and touch gestures in **Web Settings**, look up words directly by long-pressing them on touch screens, follow nested lookups inside definitions, and read definitions in Latin, CJK, Hebrew, Arabic, Indic, and Myanmar scripts.

**Contents**

- [Supported Format](#supported-format)
- [Install from the Web Interface](#install-from-the-web-interface)
- [Manual Setup on the SD Card](#manual-setup-on-the-sd-card)
- [Configuring Controls and Web Settings](#configuring-controls-and-web-settings)
- [Looking Up a Word](#looking-up-a-word)
  - [How Lookup Works](#how-lookup-works)
- [The Definition Screen](#the-definition-screen)
  - [Looking up a word in a definition](#looking-up-a-word-in-a-definition)
- [Chinese, Japanese and Korean](#chinese-japanese-and-korean)
  - [How the CJK search is built](#how-the-cjk-search-is-built)
- [What the reader does not do](#what-the-reader-does-not-do)
- [Where to find dictionaries](#where-to-find-dictionaries)

---

## Supported Format

The reader supports **StarDict** dictionaries. When searching for dictionaries online, look for "StarDict format" or files with `.dict`, `.idx`, and `.ifo` extensions.

A dictionary folder must contain:

- `.idx` — word index (required, **must be uncompressed** and end in lowercase `.idx` — a `.idx.gz` will not work directly; the web installer unpacks it automatically, or decompress it on your computer with `gzip -d` first)
- `.dict` or `.dict.dz` — definition data (`.dict.dz` is supported as-is when valid dictzip with up to 8,192 chunks; entries are decompressed on the fly during lookup)
- `.syn` — synonym index (optional, must be uncompressed — `.syn.gz` is ignored unless unpacked; maps alternate spellings and irregular forms to their headword)
- `.ifo` — metadata (optional; provides title, word count, and format flags)

Not supported: dictionaries with 64-bit index offsets (`idxoffsetbits=64` in the `.ifo` — rare, and rejected with an error).

**Prefer plain `.dict` over `.dict.dz` when you have the SD card space.** A `.dict.dz` lookup inflates through a 32 KB window alongside its working state and dictzip chunk table. Word selection borrows the display's secondary framebuffer for that window for the length of the lookup; where that buffer cannot be lent (or cannot fit a large chunk table), the window needs 32 KB in one contiguous block from a reading heap that cannot always supply it. A plain `.dict` needs no inflate buffer and is read directly. The web installer offers to unpack `.dict.dz` to `.dict` automatically (enabled by default).

---

## Install from the Web Interface

The easiest way to install, inspect, and remove dictionaries is through the reader's web interface (see [Web Interface Guide — Dictionaries](webserver.md#9-dictionaries)).

Start **File Transfer** on the device, open its address in a browser (`http://<device-ip>/` or `http://crosspoint.local/`), and open **Dictionaries** (`http://<device-ip>/dictionary`):

![The Dictionaries page in the web interface](images/web/dictionary.png)

### Installing a dictionary

Choose files or drag and drop them onto the page. Everything is unpacked and validated locally in your browser before uploading — no internet connection is needed:

- **Accepted inputs:** archives (`.zip`, `.tar.gz`, `.tgz`, `.tar.bz2`, `.tbz2`, `.tbz`, `.tar`) or raw StarDict files (`.ifo`, `.idx`/`.idx.gz`, `.dict`/`.dict.dz`/`.dict.gz`, and optional `.syn`/`.syn.gz`). Other archive formats (`.tar.xz`, `.txz`, `.7z`, `.rar`) are refused — repack them as `.zip`.
- **Automatic preparation:**
  - Unpacks `.idx.gz`, `.syn.gz`, and `.dict.gz` automatically, as well as any `.dict.dz` that is plain gzip or has a dictzip random-access table the reader cannot use.
  - For valid dictzip `.dict.dz` files, shows an **Unpack `.dict.dz` to `.dict`** option (checked by default) displaying both compressed and unpacked sizes.
  - Rejects dictionaries with `idxoffsetbits=64`, missing `.idx` or `.dict` files, and warns if `.ifo` is missing or its `idxfilesize` does not match the `.idx` size.
  - Ignores macOS archive junk (`__MACOSX/`, `._*`) and non-dictionary files (such as `README` files or `res/` images).
- **Multi-dictionary archives & naming:**
  - An archive holding several dictionaries is split into one entry per dictionary, each with a checkbox so you can pick which ones to install.
  - Each dictionary goes into its own folder under `/dictionaries/`, named after the `.ifo` title (or archive/file name), normalized to ASCII and capped at 127 bytes — you can edit the folder name before uploading. Unsafe internal file stems are renamed automatically to match.
  - If a folder of the same name already exists, the page asks before replacing it.
- **Reliable uploads:** files upload sequentially (`.ifo`, `.syn`, `.idx`, `.dict`) with automatic retry on transient low-memory (`503`) responses and automatic cleanup of partial folders if an upload fails.

Unpacking runs in your browser, so very large dictionaries need a current Chrome, Edge, Firefox, or Safari and a moment to upload (`.tar.bz2` decodes more slowly than `.zip` or `.tar.gz`).

### Checking and removing installed dictionaries

The **Installed dictionaries** section scans `/dictionaries/` (and `/.dictionaries/` as well when **Show Hidden Files** is enabled — see below) and checks each folder against the reader's exact rules:

- **Ready** — valid and using an uncompressed `.dict`.
- **Works** — usable, with a note on what would improve it (for example, compressed `.dict.dz` or an ignored `.syn.gz`).
- **Not usable** — the reader will skip it, with the specific reason (compressed `.idx.gz`, uppercase `.IDX`, multiple `.idx` stems in one folder, folder or `.idx` name over 127 bytes, dot-prefixed subfolder, missing `.dict`/`.dict.dz`, or loose dictionary files sitting directly in `/dictionaries/` outside a folder).

Each entry displays its title, word count, total size, and files. Click **Remove** to delete a dictionary folder and its sidecar files from the SD card.

> **Using hidden `/.dictionaries/` on the web:** the reader always checks both `/dictionaries/` and `/.dictionaries/`, but the web server hides dot-prefixed folders unless **Show Hidden Files** is turned on (**Settings → System → Show Hidden Files**, also toggleable in [Web Settings](webserver.md#6-settings)). Enable **Show Hidden Files** if you want to inspect or remove dictionaries stored in `/.dictionaries/` from the web interface.

After installing, select the dictionary on the reader under **Settings → Reader → Dictionary**.

---

## Manual Setup on the SD Card

If you prefer copying files directly to the SD card (via a card reader, USB, **File Manager**, or **WebDAV**):

1. Create one subfolder per dictionary under `/dictionaries/` on the SD card, e.g. `/dictionaries/webster/webster.idx` + `webster.dict`. A hidden `/.dictionaries/` folder works the same way if you want to keep dictionary folders out of the Library and File Manager.
2. Decompress `.idx.gz` (and `.syn.gz` if present) on your computer (`gzip -d`). If you can, also decompress `.dict.dz` to `.dict` (`dictunzip yourdict.dict.dz`).
3. Open **Settings → Reader → Dictionary** on the device and pick the dictionary from the list, or **None** to disable lookups.

Requirements checked by the reader:

- Keep both the folder name and `<stem>.idx` filename to **127 UTF-8 bytes or fewer** (127 plain ASCII characters; fewer in multi-byte scripts). Longer names are not listed.
- Use lowercase `.idx` and place **one dictionary per folder**. Folders containing multiple `.idx` stems, folders without a matching `.dict`/`.dict.dz`, and dot-prefixed subfolders inside `/dictionaries/` are skipped.

---

## Configuring Controls and Web Settings

Dictionary behavior spans both the reader's on-device menus and the web **Settings** page (`http://<device-ip>/settings`; see [Web Interface Guide — Settings](webserver.md#6-settings)).

- **What is chosen on the device:** **Settings → Reader → Dictionary** selects which installed dictionary is active (or **None**). Because available dictionaries are scanned live from the SD card, the active-dictionary picker is on the device rather than on the web Settings page. You can also choose a dictionary straight from a book when none is selected yet, or switch between installed dictionaries by holding **Confirm** on any definition screen.
- **What you can configure in Web Settings (`/settings`):** Web Settings exposes every control, gesture, font, and system setting with inline explanations, live search (press `/` or open `http://<device-ip>/settings?q=dictionary`), and a bottom **Save changes / Discard** bar:
  - **Button bindings** (**Controls → Button Actions**): assign **Dictionary** to any configurable short, double, or long button press (Left, Right, Up, Down, Power, Back double/long, Confirm double/long). You can also bind **Power → Short Press** to **Next Page** or **Previous Page**, which turns pages inside long definitions as well as in books. *(Short Back, short Confirm, and long Power are fixed.)*
  - **Touch gestures** (**Controls → Touch Navigation** on Web Settings; **Settings → Controls → Gesture actions** on touch devices — X4 Pro and LilyGo T5 S3): customize **Long tap on text** (default: **Dictionary**) and **Long tap centre** (default: **Dictionary**), or assign **Dictionary** to any other tap, long-tap, swipe, corner hold, or two-finger gesture. See [Buttons, Touch, Remotes & Reading Light](user-guide/controls-and-touch.md#touch-controls).
  - **Hidden dictionary folder visibility** (**System → Show Hidden Files**): enable to view or remove dictionaries stored in `/.dictionaries/` from the web **Dictionaries** page and **File Manager**.
  - **Reading font and layout** (**Reader**): choose your EPUB reading font (used automatically for CJK and non-Latin definitions; install additional script fonts from the web **Font Manager** at `/fonts`) and **Vertical Text** (which rotates word-selection cursor keys to match vertical CJK columns).

---

## Looking Up a Word

Dictionary lookups work while reading **EPUB** books. There are three ways to start one:

- **Reader menu:** Press **Confirm** (fixed short-press action; on a touch screen you can also tap the centre of the page — default **Tap centre**, which can be amended individually under **Settings → Controls → Gesture actions** or in Web Settings) to open the reader bars, then choose **More → Dictionary** (on the **Navigation** tab).
- **Mapped button:** Bind **Dictionary** to any configurable button press under **Settings → Controls → Button Actions** (or in Web Settings).
- **Touch screen shortcuts** (X4 Pro, LilyGo T5 S3):
  - **Long tap on text** *(default: **Dictionary**; can be amended individually under **Settings → Controls → Gesture actions** or in Web Settings)* — hold a finger directly on any word on the page to look that word up immediately, skipping word selection. Pressing **Back** on the definition then returns straight to reading. Holding on a link follows the link instead; holding off any word (or when no dictionary is selected) falls through to that zone's long-tap action.
  - **Long tap centre** *(default: **Dictionary**; can be amended individually under **Settings → Controls → Gesture actions** or in Web Settings)* — opens word selection over the page.

If you open **Dictionary** with no dictionary selected yet, the reader opens the dictionary picker instead of showing an error, so you can pick one without leaving your book.

### Word selection

When word selection opens, a word near the centre of the page is highlighted:

1. **Move the highlight:** Use **Left/Right** to step between words in reading order, and side **Up/Down** to jump between lines. Moving the highlight repaints only the two word boxes that changed, so stepping through a line does not re-render the page. On a vertical page (**Vertical Text**), the keys follow the columns: **Up/Down** step through words down the column and into the next one, **Left** moves to the next column (to the left), and **Right** moves to the previous column. The on-screen button hints show which direction each button moves.
2. **Touch selection (touch devices):** Uses point-then-confirm — tap any word to move the highlight to it, then tap the highlighted word again (or tap anywhere inside an expanded CJK match highlight) to look it up.
3. **Speculative pre-check:** After the cursor pauses briefly (about 0.3 s), the reader checks the dictionary index in the background without inflating a definition:
   - If the word is **not in the dictionary**, its highlight changes from a **solid black fill** to a **hollow outline**, so you can see immediately that there is nothing to look up without pressing Confirm.
   - On **Chinese and Japanese** text, the highlight automatically expands across the longest matching dictionary headword starting at the cursor.
4. **Smart word boundaries:**
   - Words **hyphenated across a line break** are automatically rejoined into a single selectable word (looked up without the join hyphen first, then retried *with* the hyphen for genuine hyphenated compounds).
   - Pairs fused by an **em dash or en dash** without spaces (e.g. `swiftness—a`, `truth–that`) are split into separate selectable words, including when Bionic Reading is enabled.
5. **Confirm, Search, or Cancel:**
   - Press **Confirm** to look up the highlighted word.
   - Hold **Confirm** (0.5 s) to search the book for the highlighted word instead (edge punctuation is stripped automatically; see [Searching the book](user-guide/reading.md#searching-the-book)).
   - Press **Back** to return to the reader.

<img src="images/dictionary/word-select.png" width="240" alt="Dictionary word selection on an Xteink X3 over a page of Pride and Prejudice: the word affectionate highlighted in black with bottom hints for Back, Look Up, Left and Right.">

### First-time indexing and memory

On the very first lookup with a dictionary (and again whenever the `.idx` or `.syn` source file changes), the reader shows *"Indexing dictionary…"* while it builds small sidecar files next to them — a `.qidx` for the word index, and a `.sidx` when a `.syn` synonym file is present. Each sidecar is rebuilt independently only when its own source changes. This takes a few seconds for large dictionaries and makes all subsequent lookups fast. Sidecars can be deleted safely at any time and will be rebuilt automatically.

While a lookup is open, the reader pauses its background work (look-ahead section builds and next-page pre-rendering) and releases the memory they hold (the borrowed 48 KB look-ahead region, build arena, and pre-rendered next page) so the lookup has maximum contiguous heap. No completed work is discarded: an aborted look-ahead keeps what it already extracted, finished chapter caches remain on the card, and background work resumes once you leave the dictionary.

### How Lookup Works

For non-CJK words, the reader walks through the following steps until a match is found:

1. **Direct match** — looked up as-is (ASCII case-insensitive) after stripping surrounding punctuation, including guillemets (`«mot»`), `¿` and `¡`, and CJK/fullwidth punctuation. Where a dictionary holds both a common word and a capitalized name (`husk` and `Husk`), the lowercase entry wins; words that only exist capitalized (`Paris`) are still found. A word capitalized with a non-ASCII letter (`Über`, `STRAẞE`, `Привет`, `Γεια`) that misses as written is retried in lowercase across Latin, Greek, and Cyrillic scripts.
2. **Synonyms** — on a miss, if the dictionary ships a `.syn` file, alternate spellings and irregular forms recorded there resolve to their headword (e.g. `oxen` → `ox`, `colour` → `color`). Skipped if `.sidx` could not be built (e.g. transient low memory during indexing), and retried on the next open.
3. **Stemming** — common English word forms are retried automatically: possessives and plurals (`dogs` → `dog`, `stories` → `story`) and verb endings (`walked` → `walk`, `running` → `run`, `making` → `make`). The form the ending points to is tried before a shorter coincidental word: `hated` finds `hate` (not `hat`), and `notes` finds `note` (not `not`).
4. **Without vowel marks** — pointed Hebrew (niqqud and cantillation) and vowelled Arabic (harakat) that miss as written are retried — synonyms and all — with vowel marks stripped (`שָׁלוֹם` → `שלום`, `كَتَبَ` → `كتب`). Dictionaries with pointed headwords keep their exact hits. Arabic shaddah, maddah, and hamza change the word and are preserved.
5. **Elisions and contractions** — a French or Italian elision with no entry of its own is retried using the word after the apostrophe (`l’histoire` → `histoire`, `lorsqu’il` → `il`, `dell'acqua` → `acqua`), an English contraction using the word before it (`they're` → `they`, `could’ve` → `could`; not `n't`); entries the dictionary carries whole (`d'accord`) are found as written.
6. **Hyphenated compounds** — the whole compound is tried first (`mother-in-law`, `well-being`); if it is not found, parts split on `-`, `U+2010`, or `U+2011` are tried longest-first (`multi-billionaire` → `billionaire`), combining with elisions when needed (`d'avant-garde` → `avant` / `garde`).
7. **Did you mean** — if there is still no match, the reader offers up to 8 nearby headwords, best first. Press **Confirm** (or tap an entry on touch devices) to open its definition, or **Back** to return to the page. Two kinds are offered:
   - a headword the word starts with, at least three letters and half the word, longest first (`fished` → `fish`, `kindness` → `kind`);
   - a headword a few edits away (insertion, deletion, substitution, or adjacent swap): 1 edit for words up to 4 letters, 2 up to 8, and 3 beyond (`quixotik` → `quixotic`, `recieve` → `receive`).

   Stems rank first, then fewest edits; ties favour rearranged letters (`recieve` → `receive`) and matching first letters. Only headwords near the word in index order are scanned (up to 768 headwords across the surrounding blocks), except swaps of the first two or second and third letters (`teh` → `the`), which are looked up directly. Stemming that changes internal spelling (`Häuser` → `Haus`) is not matched. Case is ignored and case-only duplicates are omitted. Requires a `.qidx` sidecar.
8. **Not found** — when nothing close exists either, a brief popup appears and you return to word selection.

When a dictionary lists the same headword more than once (for example, one entry per part of speech), all matching entries are shown together, up to 8, each under its own headword. Only the matched spelling counts (`polish` does not pull in `Polish`). A synonym pointing to several headwords shows all of them the same way, together with the headword's own entries.

---

## The Definition Screen

When a word is found, the definition screen displays the matched headword at the top left, and — when more than one dictionary is installed or the definition spans multiple pages — the active dictionary name and page counter at the top right. Lookups on Chinese, Japanese, or Korean text place each matched headword directly in the body above its entries instead.

<img src="images/dictionary/definition.png" width="240" alt="The Dictionary Definition screen on an Xteink X3: headword affectionate at the top left, dictionary name webster and page 1/3 at the top right, phonetic pronunciation and numbered definitions below, and Back, Dictionary and next-page hints at the bottom.">

### Controls on the definition screen

- **Left/Right** or side **Up/Down** — previous / next page. These follow the short-press page-turn directions configured under **Settings → Controls → Button Actions** (also editable in Web Settings).
- **Power** — turns pages as well when **Power → Short Press** is set to **Next Page** or **Previous Page** under **Settings → Controls → Button Actions** (or Web Settings), just as in the book.
- **Tap left / right half of body text** *(touch screens)* — previous / next page on multi-page definitions. *(Horizontal swipes do not currently turn pages inside definitions.)*
- **Confirm** — enter word selection inside the definition to look up another word (see [Looking up a word in a definition](#looking-up-a-word-in-a-definition)).
- **Long press on a word** *(touch screens)* — look up that word inside the definition immediately.
- **Hold Confirm** — look the same word up in the **next installed dictionary**, cycling through them. Available only when more than one dictionary is installed (when active, the dictionary's name appears in the top-right header). The new choice is remembered for subsequent lookups.
- **Back** — return to the previous definition on the page you left it; from the first definition, return to word selection (or straight to the book after a direct long-tap lookup on the reading page).
- **Hold Back** — close every open definition in the stack and return straight to reading.

*(Global button actions configured individually under **Settings → Controls → Button Actions** or Web Settings continue to apply where applicable.)*

### Formatting, fonts, and multi-script rendering

- **HTML vs. plain text:** Dictionaries declaring `sametypesequence=h` use the EPUB text-layout engine for headings, bold, italics, lists, line breaks, and hyphenation (using the current book's hyphenation patterns) for entries up to **16 KB**. Images and CSS styling are ignored. Definitions larger than 16 KB, multi-entry combined results, or entries that cannot be laid out within available memory fall back cleanly to plain text (up to **64 KB** per lookup). Dictionaries whose `.ifo` omits `sametypesequence` tag each field individually: each text field starts on its own line, sound and picture fields are omitted, and a single HTML-only field uses styled layout while mixed fields render as plain text.
- **Latin & phonetic notation (IPA):** Latin-script definitions render in **Noto Sans 14pt** rather than your reading font so that only one face needs to carry the ~100 IPA phonetic codepoints. Any character still missing falls back to a close shape rather than an empty box (schwa as `e`, primary stress as an apostrophe, StarDict dingbat bullets `U+274D`/`U+274F`–`U+2751` as `•`, and Oxford/PocketBookDic curved angle brackets `U+29FC`/`U+29FD` as `‹`/`›`).
- **CJK and non-Latin scripts:** Lookups started on Chinese, Japanese, or Korean text — and any definition written in a script Noto Sans lacks when your reading font has it (for example, an English–Burmese dictionary while reading with Noto Sans Myanmar from **Font Manager**) — automatically render in your reading font instead. The Font Manager's Indic, Arabic, Hebrew, and Myanmar families carry the IPA phonetic alphabet as well, keeping pronunciation lines intact. Plain-text definitions in Indic, Myanmar, and Arabic scripts also run through the shaped layout engine (shared with the footnote popup) so characters join, stack, and reorder properly. Missing symbols or punctuation alone (such as arrows or stars) do not switch the font.

### Looking up a word in a definition

Press **Confirm** on the definition screen to highlight words inside the definition, or **long press a word** directly on a touch screen:

- Moving the highlight (**Left/Right**, **Up/Down**, or touch point-then-confirm) and looking up (**Confirm**) work the same as on a book page, including **Did you mean** suggestions on a miss.
- The new definition opens over the one it came from, up to **16 definitions deep** (past 16, a brief message notes there is no room for more).
- **Back** steps back through the stack, restoring each earlier definition on the page you left it (and pressing **Confirm** again starts on the word you had looked up). **Hold Back** closes the entire stack and returns straight to the book.
- **Hold Confirm** on a nested definition re-looks-up *that* word in the next installed dictionary and opens the result over the definition it came from.
- Only the definition currently on screen stays in RAM; stepping back re-reads the previous definition from the SD card.

Following crosspoint-reader PR #4063 (Uri Tauber), which added nested lookups there.

---

## Chinese, Japanese and Korean

Chinese and Japanese are written without spaces, so word selection steps through them one character at a time (a punctuation mark rides along with the character before it). A lookup starting on a Han or kana character therefore searches for the longest dictionary headword starting at that character:

1. Move the highlight onto the **first character** of the word. On the second character of 大学 the search starts at 学.
2. After a brief pause, the highlight automatically grows over the longest dictionary word starting there: on 大 in 大学生活, it expands over 大学生. Moving on before then cancels the search immediately.
3. Press **Confirm** (or tap anywhere inside the highlight on a touch screen) to view every entry the dictionary has for that word (for example, CC-CEDICT's 行 three times: xíng, háng, and héng), followed by up to two shorter words starting at the same character (大学, 大), within the 64 KB definition limit. Each entry appears under its own headword in your reading font.

How word boundaries work on CJK pages:

- The search reads up to **12 characters** from the cursor, across words and line breaks, stopping at punctuation (。、「」（）…) or any non-Han/non-kana character. `々`, `〆`, and the long vowel mark `ー` count as letters, so コーヒー stays whole.
- **Korean** is written with spaces, so a lookup on Hangul takes the word under the cursor and finds the longest dictionary entry the word starts with (학교에서 finds 학교, dropping the particle).
- **Ruby readings (furigana)** are skipped: on 吾輩 with わがはい above it, the search reads 吾輩 onward and highlights the base characters.
- Each matched headword shows up to **8 entries**, including synonym hits. JMdict files kana readings as synonyms of each kanji spelling, so はし shows up to 8 matching entries (橋, 箸, 端, 嘴, and four more).

Known CJK limitations:

- **No deinflection:** 食べた has no entry of its own and matches 食; 먹었습니다 finds nothing in CC-KEDICT. Every entry is headed by the matched headword so you can see what was found.
- **Cross-script lookups depend on the dictionary:** CJK search uses `.idx` and `.syn` only (no Latin fallbacks). CC-CEDICT lists traditional forms as synonyms of simplified headwords, so 學校 finds 学校; dictionaries without cross-script synonyms only match the script they index.
- **Missing glyphs in regional fonts:** CC-CEDICT prints both scripts (大学生 / 大學生). A font covering only one region draws missing characters as boxes. The `.cpfont` NotoSansCJK family carries both scripts but omits pinyin's `ē`, `ǎ`, and `ū` (`dàxuéshēng` displays as `dàxuéshng`); a TrueType CJK family renders them completely.
- **Greedy longest match:** The longest word is not always the sentence's intended segmentation (研究生命 starts with 研究生 *graduate student*, not 研究 *research*), so shorter prefix matches are listed right beneath it. Against segmenters (word boundaries, F1), longest match scores 0.74 on *Hong Lou Meng* with CC-CEDICT vs `jieba` (0.88 without HMM, 0.90 mapped to simplified), and 0.77 on Soseki with JMdict vs `fugashi` + UniDic.

**Converting CJK dictionaries with PyGlossary:** None of these ship in StarDict format; convert them on a computer with [PyGlossary](https://github.com/ilius/pyglossary) using `dictzip=False` (plain `.dict` avoids needing a 32 KB inflate window on dense CJK pages when the framebuffer cannot be lent):

| Dictionary | Language | Licence | Source |
|---|---|---|---|
| CC-CEDICT | Chinese → English; simplified headwords, traditional forms as synonyms, pinyin | CC BY-SA 4.0 | `cedict_1_0_ts_utf-8_mdbg.txt.gz` from [MDBG](https://www.mdbg.net/chinese/dictionary?page=cc-cedict) |
| JMdict (JMdict_e) | Japanese → English; kanji headwords (kana for kana-only words), kana readings as synonyms | EDRDG licence (CC BY-SA 4.0) | `JMdict_e.gz` from the [EDRDG](http://ftp.edrdg.org/pub/Nihongo/) |
| CC-KEDICT | Korean → English | CC BY-SA 3.0 | `kedict.yml` from [mhagiwara/cc-kedict](https://github.com/mhagiwara/cc-kedict) |

```
pip install pyglossary lxml pyyaml      # lxml is required for EDICT2 and JMDict; pyyaml is for CC-KEDICT
gzip -d cedict_1_0_ts_utf-8_mdbg.txt.gz JMdict_e.gz
pyglossary cedict_1_0_ts_utf-8_mdbg.txt cedict/cedict.ifo --read-format=EDICT2 --write-format=Stardict --read-options="colorize_tones=False" --write-options="dictzip=False"
pyglossary JMdict_e jmdict/jmdict.ifo --read-format=JMDict --write-format=Stardict --write-options="dictzip=False"
pyglossary kedict.yml kedict/kedict.ifo --read-format=cc-kedict --write-format=Stardict --write-options="dictzip=False"
```

Run the `pyglossary` executable (`python -m pyglossary` does not start the converter). These commands preserve separate entries per headword (CC-CEDICT's 行 stays three entries, JMdict's 上 stays four) and emit HTML definitions (`sametypesequence=h`); `colorize_tones=False` keeps CC-CEDICT's pinyin uncoloured. Install each generated folder via the web interface or onto the SD card. Measured on the X4 (October 2026 releases):

| Dictionary | Words | Synonyms | `.idx` | `.syn` | `.dict` | First open ("Indexing dictionary…") |
|---|---|---|---|---|---|---|
| CC-CEDICT | 125,331 | 77,970 | 2.1 MB | 1.1 MB | 56.5 MB | 1.5 s (`.idx` 0.97 s, `.syn` 0.49 s) |
| JMdict_e | 218,975 | 550,503 | 4.7 MB | 15.8 MB | 62.0 MB | 9.2 s (`.idx` 2.1 s, `.syn` 7.1 s) |
| CC-KEDICT | 13,669 | none | 0.2 MB | none | 1.8 MB | 0.1 s |

### How the CJK search is built

For developers. Shipped in #574, alongside the heap fix of #569; the plan is `docs/superpowers/plans/2026-10-23-cjk-dictionary.md`. Open follow-ups are in [future_work/cjk.md](future_work/cjk.md#dictionary-on-cjk-pages).

- **The run** (`CjkLookupRun`): from the cursor's character, up to 12 code points across words and line ends, stopping at the first character that is not unspaced CJK or that `cleanWord` strips as punctuation; `々`, `〆`, `ー`, and kana are kept. On Hangul, the token itself. Each code point remembers its source word so match lengths map back to a word span.
- **The search** (`Dictionary::resolvePrefixes`): up to three headwords that are prefixes of the run, longest first, from `.idx` and `.syn` (ties go to `.idx`), each with up to 8 same-headword entries and none of the Latin fallbacks. Yields between probes when a button press is waiting (speculative search only).
  - Single descent per index file; shorter targets step back from the window left behind (`gallopSamples`).
  - Sidecar samples read in 512-byte blocks through whichever scan buffer is idle. Each probe reads its window's first headword from its own scan, `.syn` probes whose hits would all be dropped are skipped, and followed synonyms locate their run in their own window (`followSynonym`).
- **Definitions** (`readPrefixDefinitions`): every entry of the longest match, then shorter matches, in a single buffer bounded by `MAX_DEFINITION_BYTES`, each entry under its headword, drawn in the reading font (`DictionaryWordSelectActivity::definitionFontId`).
- **The word screen:** speculative highlight expansion with no extra press; Confirm or a tap inside the span looks it up; span drawn via differential repaint (2 runs, 2,048 bytes) or full repaint fallback.
- **Heap:** while a definition is open, word-selection arrays and snapshot are freed and rebuilt on return (8 ms for 232 words): +9.2 KB free heap on the X4 with 12 KB of ballast (#569).
- **Speed:** maintainer gate is median `ms / exact_ms` ≤ 1.5 over 50 words per book. #574's five speed-ups brought *Hong Lou Meng* + CC-CEDICT from 2.69 to 1.46; Soseki + JMdict went from 3.66 to 1.95 (accepted as best effort).
- **Cost:** no cache or sidecar version changed; `gh_release` flash +9,044 B, static RAM +0 B.
- **Tests:** `test/dictionary/DictionaryTest.cpp` and `test/dictionary/CjkLookupRunTest.cpp`. `CMD:ACT:DICT` reports the run, hits, entries, probes, reads, and timings (`docs/serial-test-api.md`).

---

## What the reader does not do

Decided on 2026-10-28, after comparing with matcha-reader's dictionary support:

- **EPUB and TXT books only:** word lookup is available in the EPUB reader, which reads `.txt` too (not `.md` or `.xtc`).
- **No automatic per-language dictionary switching or cross-dictionary fallback on a miss:** switching dictionaries manually (holding **Confirm** on the definition screen) is already fast and explicit.
- **No dictionary format other than StarDict:** custom per-language formats (RAM-tier index, POS-checked Japanese deinflection, frequency-based Chinese segmentation) are out of scope for the flash budget.
- **No sentence mining to Anki CSV:** out of scope.

Open future improvements — including multi-word phrase lookups, horizontal swipes in definitions, words hyphenated across a page break, and lower-memory `.dict.dz` reads — are tracked in [future_work/dictionary.md](future_work/dictionary.md).

---

## Where to find dictionaries

> Credit to https://github.com/koreader/koreader/wiki/Dictionary-support for the list.

- The [reader.dict](https://www.reader-dict.com) (formerly "BoboTiG/ebook-reader-dict") project provides StarDict versions of daily [Wiktionary](https://www.wiktionary.org/) monolingual dumps for many languages, as well as [non-free multilingual](https://www.reader-dict.com) dictionaries.
- The [WikDict](https://www.wikdict.com) project provides free bilingual dictionaries based on [Wiktionary](https://www.wiktionary.org/) for many language pairs. StarDict versions can be [downloaded here](https://download.wikdict.com/dictionaries/stardict/).
- The [`Vuizur/Wiktionary-Dictionaries`](https://github.com/Vuizur/Wiktionary-Dictionaries) repository contains Wiktionary-based dictionaries from many languages to English, including English–English.
- The [DictInfo](https://www.dictinfo.com/) website provides older monolingual dictionaries based on [Wiktionary](https://www.wiktionary.org/).
- The [Firedict site](https://tuxor1337.frama.io/firedict/dictionaries.html) lists freely available dictionaries.
- [wiktionary_stardict](https://xxyzz.github.io/wiktionary_stardict/) updates monthly.
- [Fictionaries](https://fictionary.gumroad.com/) provides dictionaries for speculative fiction books and series.
- [World Factbooks Archive](https://github.com/MilkMp/CIA-World-Factbooks-Archive-1990-2025) provides 36 years of CIA World Factbook editions in StarDict format.
- [StarDict-Hebrew](https://github.com/Uri-Tauber/StarDict-Hebrew) provides Hebrew–English StarDict versions of Babylon dictionaries.
- Chinese, Japanese, and Korean: CC-CEDICT, JMdict, and CC-KEDICT, converted with PyGlossary as described under [Chinese, Japanese and Korean](#chinese-japanese-and-korean).

---

Related: [Web Interface Guide — Dictionaries](webserver.md#9-dictionaries) · [Web Interface Guide — Settings](webserver.md#6-settings) · [Buttons, Touch, Remotes & Reading Light](user-guide/controls-and-touch.md) · [Languages & Fonts](user-guide/languages-and-fonts.md) · [Reading Guide](user-guide/reading.md#dictionary-lookups)
