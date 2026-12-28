# Interface languages and keyboards

Status: open as of 2026-12-27. How languages and their card packs work is in [../i18n.md](../i18n.md). Which layouts a
keyboard offers is `src/activities/util/KeyboardLayoutSet.h`; the layouts themselves are the SDK's
(`freeink-sdk/libs/ui/FreeInkUI/include/components/keyboard/keyboard.h`, `KeyboardLayoutId`).

## How much text a language may have

**Open, planned for 2.61.** One language may hold 32,767 bytes of text. Every new text costs each language its
translation, and the languages whose letters take two bytes reach the limit first. On 2026-12-27 four pull requests,
each green alone, took Greek 29 bytes past it, and master did not build until #1421 took out 41 texts nothing showed any
more. Greek then had 534 bytes left. For 2.60 the seven tightest languages gave up the texts of the Boot Diagnostics
screen, Greek and Persian got shorter wordings, and one unused text went. Room left since: Arabic 2,244 bytes, Greek
2,277, Ukrainian 2,407, Belarusian 2,463, Persian 2,605, Kazakh 2,690, Russian 2,773. The next is Hebrew with 5,098.
Greek had 2,831 bytes at 2.58 and used up 2,297 of them by 2.60, so one more release like it does not fit.

**Said earlier now.** `gen_i18n.py` names each language with fewer than 500 bytes left, in CI as a note on the pull
request (`low_room_warnings()`), and an error past the limit says by how many bytes.

**What sets it.** The reader keeps one `uint16_t` per text, its offset. Bit 15 (`FlashLangPartition::FALLBACK`, 0x8000)
means "read the English one", which leaves 15 bits for the offset.

**The change.** One value instead of one bit: 0xFFFF means "read the English one", and every other value is an offset.
The places that hold the limit:

- `lib/hal/FlashLangPartition.h`: `FALLBACK`. `ChunkedSlotWriter::beginKey()` and the size `build()` gives it
  (`FlashLangPartition.cpp`) compare with it and can stay as they are.
- `I18n::get()` and `CardStrings::get()` (`LangCardStrings.cpp`) test the bit (`off & FALLBACK`). Both have to compare
  the whole value.
- `scripts/gen_i18n.py`: `MAX_BLOB_BYTES`. The table of the built-in English has a check of its own (`0x7FFF`), which can
  stay: English has 18,971 bytes.
- `lib/I18n/LangPackConvert.cpp` (`OLD_ENGLISH`) reads the slots that 2.40 and 2.41RC wrote and stays as it is.
- Tests: `StringsPastTheOffsetLimitOrAnUnknownKeyFailTheBuild` expects 40 KB to fail. `FlashLangPartitionTest`,
  `LangCardStringsTest`, `LangPackConvertTest` and `LangSlotPsramImageTest` test the bit. New ones: a text that starts
  past 32 KB reads back, from the slot and from the card.
- `docs/i18n.md` names 0x8000 and the 32,767 bytes.

**Formats.**

- The pack (`.cplang`) names its texts by the hash of their key and holds no offsets. It stays at format 1.
- The slot in flash goes from format 3 to 4, the strings file on the card (`/.crosspoint/lang/strings.bin`) from 1 to 2.
  Without a new number, a reader would take the old 0x8000 for an offset. Both are built anew from the pack, once.

**Cost on the X3, read in the code, not measured.**

- Memory: none. The table has 16 bits a text already, and the texts are read from the mapped flash. Boards without a slot
  read them from the card in 1 KB chunks, at most 63 of them, and a chunk is only taken while the heap has room.
- Flash map pages: none up to about 63,400 bytes of text. The slot starts on a 64 KB boundary and is mapped in whole
  pages, one for a language without CJK faces. The header (40 bytes) and the table (2 bytes a key, 1,027 keys) share that
  page with the texts. Past it the slot takes a second page, which the font cache then lacks. So set the new limit below
  that, at 60,000 bytes for example, not at the 65,535 the offset allows.
- The slot has 128 KB, so it holds that much. The CJK languages also keep two font faces there, about 91 KB in all.

**The catch: released readers.** One pack serves every version from 2.41 on, and a released version keeps the old limit.
It counts only the texts it knows. If those pass 32,767 bytes, it cannot build the slot, and its whole interface stays
in English (`PackState::SlotFailed`). Texts added after 2.60 do no harm there; making an existing text longer can. So
the generator needs a second check: for each language, the texts whose keys 2.60 knows, against the old 32,767. It needs
the list of those keys for that. Do not put the list into `lib/I18n/legacy/`: `load_legacy_layouts()` takes every
`.keys` file there for a slot to convert.

**Considered.** A wider offset takes 2 KB more for the table. Offsets in steps of two bytes need padded texts. Both
change the same formats and gain nothing over 0xFFFF at the size that fits one map page.

**Packing the letters was considered too** (asked by the owner on 2026-12-28): Greek, Cyrillic, Arabic and Hebrew
letters take two bytes in UTF-8, Chinese and Japanese ones three. Bytes of text, the closing NULs included, measured
over the 2.60 texts:

| | UTF-8, as now | 12 bits a character | 1 byte a character, with a table per language |
|---|---|---|---|
| Greek | 30,490 | 26,372 | 17,292 |
| Arabic | 30,523 | 26,610 | 17,394 |
| Japanese | 25,152 | 15,571 | 13,064 |
| Traditional Chinese | 17,743 | 11,807 | 11,034 |
| German | 21,039 | 31,753 | 20,721 |

(In the last column a character past the 120 most used takes two bytes, and the table is counted.) So one byte with a
table would be the better packing. It saves no space that is short, though: on the card the packs are deflated, 13 to 15
KB in every language, and in flash the slot takes as many map pages as before, one, or two with the CJK faces. Korean
alone could get from two to one: its slot takes 68 KB, and the texts would shrink by 9. What it costs: `I18n::get()`
hands out a pointer into the mapped flash, and a packed text has to be unpacked into memory first, for all of the more
than 900 places that call `tr()`, with a rule for how long it stays there. Worth another look only if a language comes
near 60,000 bytes.

**What 2.60 did instead, and what to take back.** The 31 texts only the Boot Diagnostics screen shows (`STR_DIAG_*`
without `STR_DIAG_BOARD_PROFILE`) are out of the seven languages above, about 1.1 KB each: a key a language lacks reads
as English. No release or dev build has that screen (`ENABLE_BOOT_DIAGNOSTICS_SCREEN`, `src/DiagnosticScreens.h`), so
nobody sees the difference, and bringing them back is worth it only together with the screen.

**The same 31 texts are unused in every other language too.** They take 589 to 971 bytes in each of the 24 other language
packs and 607 bytes, plus 62 for their offsets, in the English table of every image. `gen_i18n.py` keeps a key that any
source names, also one inside an `#if` that no build sets. Next step: leave out the keys of a screen that is switched
off, and tell the generator which screens a build has.

Shorter wording gave
less, 600 bytes for 20 texts in Greek and 691 for 21 in Persian. `STR_ONE_PASS_AA`, which nothing showed any more,
went from every language; 2.54 and 2.55 read it in English from a new pack.

## Estonian as an interface language (CrossInk 8ba743e6): decide

**Open.** The interface has 32 languages, English included (`lib/I18n/translations/`), Estonian not among them.
CrossInk added one. Its keys differ from ours and must be mapped onto `english.yaml`; keys left out fall back to
English. Latin script, so no font work; it would ship as a card pack like the others (`gen_i18n.py --packs`).
Hyphenation patterns exist: typst/hypher, the source `scripts/update_hyphenation.sh` downloads tries from, has
`tries/et.bin`, so an Estonian hyphenation pack can be built as the others are (`scripts/build_hyphenation_packs.py`).
Size M. Translation by Paavo Pihelgas (paavoph), with Julia Nguyen (@uxjulia).

## A Vietnamese keyboard (Free-Ink #90, a closed draft): decide

**Open.** We ship a Vietnamese interface (`lib/I18n/translations/vietnamese.yaml`) but no Vietnamese layout: the
pin's `KeyboardLayoutId` ends at `GreekEl`. Free-Ink #90 was closed unmerged on 2026-11-25. Choice: take a layout from
the closed draft, or wait for an upstream input method.

Taking it is a port, not a merge:
- **The SDK.** The draft adds to `builtinKeyboardLayout()`, which the firmware must not call: it brings back ~15 KB of
  expanded tables (`platformio.ini`, the comment on the FreeInkUI library entry). It needs a compact-form layout for
  `buildKeyboardLayout()` and an enum value appended after `GreekEl`, landed on the SDK's `witchhunt` branch first.
- **The firmware.** A row appended to `keyboard_layouts::ALL` (`KeyboardLayoutSet.h`), never inserted, since a row's
  position is its bit in the saved `keyboardLayouts` mask (11 of 16 bits used): `{KeyboardLayoutId::<the new value>,
  Language::VI, nullptr}`, so a Vietnamese interface opens its keyboard on it. Whether it joins `LATIN_BITS` (the
  layouts that can type a URL or a Wi-Fi password) follows from the next choice.
- **Combining or precomposed.** The draft, in VNI order, types combining marks, which puts decomposed (NFD) text into
  passwords and search fields; precomposed letters would not.

Free-Ink #90, brianhuster (@brianhuster).

## A CJK keyboard

**Open.** None of Chinese, Japanese and Korean has a layout (`KeyboardLayoutId`), so text entry stays Latin under a
CJK interface. No design or size yet. Next step: decide whether it is in scope ([SCOPE.md](../../SCOPE.md)), then
what each language would type with.
