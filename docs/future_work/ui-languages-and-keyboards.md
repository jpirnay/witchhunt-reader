# Interface languages and keyboards

Status: open as of 2027-01-02. How languages and their card packs work is in [../i18n.md](../i18n.md). Which layouts a
keyboard offers is `src/activities/util/KeyboardLayoutSet.h`; the layouts themselves are the SDK's
(`freeink-sdk/libs/ui/FreeInkUI/include/components/keyboard/keyboard.h`, `KeyboardLayoutId`).

## Texts in every image that no build shows

**Open.** The 31 texts only the Boot Diagnostics screen shows (`STR_DIAG_*` without `STR_DIAG_BOARD_PROFILE`) take 589 to
971 bytes in each of the 24 language packs that have them, and 607 bytes, plus 62 for their offsets, in the English table
of every image. No release or dev build has that screen (`ENABLE_BOOT_DIAGNOSTICS_SCREEN`, `src/DiagnosticScreens.h`).
`gen_i18n.py` keeps a key that any source names, also one inside an `#if` that no build sets. Next step: leave out the keys
of a screen that is switched off, and tell the generator which screens a build has.

## Packing the letters of a language: only past 60,000 bytes

**Considered, not planned** (asked by the owner on 2026-12-28). How much text a language may have, and why:
[../i18n.md](../i18n.md#how-much-text-a-language-may-have). Greek, Cyrillic, Arabic and Hebrew letters take two bytes in
UTF-8, Chinese and Japanese ones three. Bytes of text, the closing NULs included, measured over the 2.60 texts:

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
