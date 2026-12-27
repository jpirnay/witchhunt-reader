# Interface languages and keyboards

Status: open as of 2026-12-27. How languages and their card packs work is in [../i18n.md](../i18n.md). Which layouts a
keyboard offers is `src/activities/util/KeyboardLayoutSet.h`; the layouts themselves are the SDK's
(`freeink-sdk/libs/ui/FreeInkUI/include/components/keyboard/keyboard.h`, `KeyboardLayoutId`).

## How much text a language may have

**Open.** One language may hold 32,767 bytes of text. Every new text costs each language its translation, and the
languages whose letters take two bytes reach the limit first. On 2026-12-27 four pull requests, each green alone, took
Greek 29 bytes past it, and master did not build until #1421 took out 41 texts nothing showed any more. Left after that:
Greek 1,081 bytes, Persian 1,126, Arabic 1,561, Ukrainian 1,736. Only one more unused text is known
(`STR_ONE_PASS_AA`, which 2.54 and 2.55 show), so there is no second round of that.

**First step, small: say it earlier.** `gen_i18n.py` is silent until a language is over. A warning once a language has
fewer than about 500 bytes left, written so that GitHub shows it on the pull request (`::warning::`), would have shown
it before the merges.

**Then the limit itself.** An offset is a `uint16_t` whose bit 15 means "read English"
(`FlashLangPartition::FALLBACK`), which leaves 15 bits. The places that hold it:

- the generator: `MAX_BLOB_BYTES` for the packs, and the table of the built-in English (`0x7FFF`), which has room;
- the slot in flash: `ChunkedSlotWriter::beginKey()` and the size it is given (`lib/hal/FlashLangPartition.cpp`), read
  in `I18n::get()`;
- the strings file on the card: its table and the checks on its length (`lib/I18n/LangCardStrings.cpp`);
- the conversion of old slots (`lib/I18n/LangPackConvert.cpp`, `OLD_ENGLISH`), which reads what 2.40 and 2.41RC wrote
  and stays as it is.

The pack file (`.cplang`) names its strings by the hash of their key and holds no offsets, so its format can stay.
A wider offset, or the offset in steps of two bytes with the strings padded, changes the slot's format and the strings
file's; each needs a new version number, and both are then built anew from the pack. The slot of the CJK languages also
holds two font faces and is about 91 KB of 128 KB full, so there is room for more text.

A released version keeps its limit. It counts only the texts it knows, so a longer pack still loads there as long as
those stay below it.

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
