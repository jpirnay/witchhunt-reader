# Traditional Chinese interface: design

Issue #1182, discussion #1181 (notoriouslab).

## Intent

A Traditional Chinese (繁體中文, Taiwan wording) interface next to Simplified Chinese, Japanese and Korean. Its
strings ship as a card pack like every other language's; its characters need a CJK UI face of their own, because
281 of the 606 characters the translation uses are not in `cjk_ui_zh_*`, and the shared ones must draw in Traditional
forms (Noto Sans CJK TC), not Simplified ones.

- **Goals:** a complete Traditional Chinese UI on every board, drawn as fast as the Simplified one (faces inflated into
  the language pack slot when it is the active language).
- **Non-goals:** moving the CJK faces to the card (`docs/future_work/cjk-ui-faces-on-card.md`), a CJK keyboard,
  Traditional Chinese reading typography (already handled by `Region::TraditionalChinese` and the book's language).
- **Anti-goals:** Traditional characters drawn in Simplified shapes; a change that breaks the other three CJK UIs or
  their slot; a Language enum renumbering (settings store the language as a number).

## Approaches

- **A. A built-in face in the image, like the other three. Picked (user, 2026-12-17).** About 63 KB more on every
  board (the contributor's measurement from the generated headers). On the C3 that is also one 64 KB MMU page less for
  the TrueType glyph store. When the faces move to the card later, four languages move as easily as three.
- **B. The faces on the card from the start**, as the pilot of the card move: ~1 KB in the image, but a new
  self-describing face in the pack extension, device-only verification, and no Traditional faces on boards without a
  flash slot until card mode is designed.
- **Dropped: a delta face** with only the 281 characters Simplified lacks (about half the cost). The 325 shared
  characters would draw in Simplified shapes, which defeats the face.

## Design

- **Language:** `chinese_traditional.yaml`, `_language_code: "ZT"`, `_language_name: "繁體中文"`, `_order: "31"`
  (appended). Not `ZHTW`: `UiLanguagePacks::languageDeclineKey` keeps two letters, so it would share Simplified's
  decline key `Zh`.
- **Faces:** `"ZT": ("zt", "TraditionalChinese/NotoSansCJKtc-Regular.otf")` in `CJK_UI_LANGUAGES`
  (`lib/EpdFont/scripts/ui_font_coverage.py`); `build_cjk_ui_fonts.py` cuts `cjk_ui_zt_{10,12}.h`. The other six
  headers must come out unchanged apart from the "Command used" line.
- **Runtime:** a fourth row in `CjkUiFonts.cpp` `LANGUAGES` (the last of `FallbackFaceProvider::MAX_FACES`) and its
  64 KB `static_assert`; `CjkUiPack::setLanguage`: `ZT` → `Region::TraditionalChinese`; `UiLanguagePacks` `kPacks`:
  `{"ZT", nullptr, "ChineseTradUI"}`, so a Traditional UI offers the Traditional title pack.
- **Pack:** `assets/sd-fonts/Language-ChineseTraditional/zt.cplang` from `gen_i18n.py --packs`, its `sd-fonts.yaml`
  entry, and the manifests regenerated with the existing tooling.
- **Tests:** add the two faces to the tables in `test/ui_font_compression`; extend the `test/cjk_ui_pack` and
  `test/fallback_face_provider` cases that list all CJK faces.
- **Docs:** the language list and the CJK section of `docs/i18n.md` (four languages, the new costs),
  `docs/future_work/cjk-ui-faces-on-card.md` (its byte counts).

## Translation

**Decided (user, 2026-12-17): a stand-in now.** `chinese_traditional.yaml` is made from `chinese_simplified.yaml` by
OpenCC `s2twp` (Taiwan characters and phrasing: 文件→檔案, 设置→設定, 内存→記憶體), then a wording review for Taiwan UI
terms. notoriouslab's human translation (discussion #1181), when it arrives, replaces it and the faces are regenerated;
they are credited. The rejected alternative was waiting for their PR.

## Costs and checks

- Flash: quote the `Flash:` lines of the CI builds against master; expected ~+63 KB on every env.
- Slot: Traditional needs about 91 KB of the 128 KB slot (strings plus 2 × ~37 KB of faces), like Simplified's 90 KB.
- Checks: `gen_i18n.py`'s glyph check passes; the whole host suite; CI's seven boards plus Sticky; on an X4: the
  picker shows 繁體中文, Settings, Home and Library in Traditional Chinese, the boot log says the faces are read from
  the language pack, switching ZT → ZH → ZT rebuilds the slot.

## Left to the builder

Label lengths that overflow on the X4 (fix in the translation, not in layout), and the commit split.
