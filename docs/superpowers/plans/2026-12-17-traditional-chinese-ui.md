# Traditional Chinese Interface Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Traditional Chinese (繁體中文, Taiwan wording) interface language, `ZT`, with its own built-in CJK UI faces.

**Architecture:** The fourth CJK UI language on the path Simplified Chinese, Japanese and Korean already use: a YAML
translation (stand-in made by OpenCC `s2twp` from the Simplified file), two compressed subset faces cut from Noto Sans
CJK TC, one row each in `CjkUiFonts`, `CjkUiPack` and `UiLanguagePacks`, and a card pack.

**Tech Stack:** C++20 firmware (PlatformIO), Python generators (`gen_i18n.py`, `build_cjk_ui_fonts.py`,
`generate-font-manifest.py`), host GoogleTest, OpenCC (scratch venv only, never a repo dependency).

**Spec:** `docs/superpowers/specs/2026-12-17-traditional-chinese-ui-design.md`

## Global Constraints

- Worktree `C:/tmp/wt-zt-ui`, branch `feat/traditional-chinese-ui` from `origin/master` (f5b33218d).
- `_language_code: "ZT"`, `_language_name: "繁體中文"`, `_order: "31"`, file `lib/I18n/translations/chinese_traditional.yaml`.
- Face names `cjk_ui_zt_10`, `cjk_ui_zt_12`; region font `TraditionalChinese/NotoSansCJKtc-Regular.otf`.
- No existing `_order` or `Language` value changes. The six existing `cjk_ui_*` headers change at most in their
  "Command used" line.
- Translation keys equal `chinese_simplified.yaml`'s; keys that file leaves in English stay English
  (`STR_FONT_PREVIEW_SAMPLE` among them); every value's printf specifiers equal `english.yaml`'s.
- Never run `gen_i18n.py` by hand into `lib/I18n/` (the ~31 KB unstripped-table trap): check into a scratch output dir,
  or `gen_i18n.main(strip_unused=True, force=True)`.
- Commit subjects `type(scope): summary`, lowercase, imperative; no AI trailers. Format with `bin/clang-format-fix -g`
  (new files: `clang-format-21 -style=file -i`).
- Local firmware builds: `default` only (C3), taking `C:/tmp/pio-c3.lock` with `mkdir` first, core dir `C:\pc3`.
  S3 envs are left to CI.
- Scratch files go in `C:\Users\jens\AppData\Local\Temp\claude\s\620457775207\scratchpad`.

## Review Focus

1. **The slot overflows**: Traditional strings plus both faces past the 128 KB language slot. The UI would then decode
   per glyph (slow, not wrong). Task 3 computes it; Task 5 reads the boot log line
   `CJK UI faces of language 31 read from the language pack`.
2. **Phrase conversion lengthens labels** (内存→記憶體, 文件夹→資料夾). Task 5 looks at the screens with the most
   changed labels (Settings › System, File Transfer, Font Manager) on the X4 in both orientations.
3. **Enum drift**: a new language renumbering the others would switch every user's language. Task 1 diffs the
   generated `Language` enum against master's.
4. **The other CJK UIs change**: regenerated zh/ja/ko faces or a reordered fallback. Task 1 checks the six headers;
   Task 2 appends the row last, so a non-CJK UI still searches zh, ja, ko first.
5. **A CJK book title in a Traditional UI** must draw from ChineseTradUI before ChineseUI. Task 5 checks a Traditional
   title on Home with both packs installed.

---

### Task 1: The stand-in translation and its faces

**Files:**
- Create: `lib/I18n/translations/chinese_traditional.yaml`
- Create: `lib/EpdFont/builtinFonts/cjk_ui_zt_10.h`, `lib/EpdFont/builtinFonts/cjk_ui_zt_12.h` (generated)
- Modify: `lib/EpdFont/scripts/ui_font_coverage.py` (`CJK_UI_LANGUAGES`)
- Scratch: `s2tw.py`, `check_zt.py`, `venv/`

**Interfaces:**
- Produces: `Language::ZT` (generated, value 31); headers `builtinFonts/cjk_ui_zt_{10,12}.h` defining `cjk_ui_zt_10`,
  `cjk_ui_zt_12`, `cjk_ui_zt_{10,12}Glyphs`, `cjk_ui_zt_{10,12}PackedBytes`, `cjk_ui_zt_{10,12}PackedCrc32`.

- [ ] **Step 1: OpenCC in a scratch venv**

Run: `python -m venv <scratch>/venv && <scratch>/venv/Scripts/pip install opencc`
Expected: `python -c "import opencc; print(opencc.OpenCC('s2twp').convert('设置文件内存'))"` prints `設定檔案記憶體`.

- [ ] **Step 2: Write `<scratch>/s2tw.py <simplified.yaml> <out.yaml>`**

Line by line, keeping the source's line endings: the three header lines become the Global Constraints values; on a
`KEY: "value"` line only the quoted value goes through `OpenCC('s2twp')`, then “ ” → 「 」 and ‘ ’ → 『 』. Keys,
comments and blank lines pass through unchanged.

- [ ] **Step 3: Write `<scratch>/check_zt.py` and run it on the output**

It parses with `gen_i18n.parse_yaml_file` and fails unless: the key set equals `chinese_simplified.yaml`'s; each
value's printf specifiers (`%[-+ #0]*\d*(\.\d+)?[hlzjt]*[diouxXfFeEgGcsp%]`, in order) equal `english.yaml`'s; each key
the Simplified file leaves equal to English is equal to English here; `OpenCC('s2twp')` maps every value to itself.
Expected: `OK: <n> keys`.

- [ ] **Step 4: Wording review**

A reviewer (one subagent, sonnet) gets a JSON of `{key, english, simplified, traditional}` and returns only corrections
for Taiwan UI usage (e.g. 設定, 檔案, 字型, 記憶體, 網路, 螢幕, 預設, 資料夾, 伺服器, 程式, 選單, 書籤, 「」 quoting),
as `{key: value}`. Apply them, rerun Step 3. Expected: `OK`.

- [ ] **Step 5: Glyph check fails without the faces**

Run: `python scripts/gen_i18n.py lib/I18n/translations <scratch>/i18n-out --strip-unused --force`
Expected: `CRITICAL: translation(s) use characters no UI font can draw`, naming `ZT`.

- [ ] **Step 6: Add the face row and cut the faces**

`CJK_UI_LANGUAGES["ZT"] = ("zt", "TraditionalChinese/NotoSansCJKtc-Regular.otf")`, after `KO`. Copy the three cached
OTFs from `C:/_development/witchhunt-reader/lib/EpdFont/scripts/downloaded_fonts/NotoSansCJK/` first (the TC one
downloads on the run). Run: `python lib/EpdFont/scripts/build_cjk_ui_fonts.py` (~10 min).
Expected: `Generated ... cjk_ui_zt_10.h`, `... cjk_ui_zt_12.h`; `git diff -I'Command used' --stat -- lib/EpdFont/builtinFonts/`
lists nothing (only the two new untracked headers exist).

- [ ] **Step 7: Glyph check passes, enum appended**

Run Step 5's command again. Expected: no `CRITICAL`; `<scratch>/i18n-out/I18nKeys.h` has `ZT` last before `_COUNT`, and
its `Language` enum lines before `ZT` equal those of the same command run on a scratch copy of the translations
folder without `chinese_traditional.yaml`.

- [ ] **Step 8: Commit**

```bash
git add lib/I18n/translations/chinese_traditional.yaml lib/EpdFont/scripts/ui_font_coverage.py \
        lib/EpdFont/builtinFonts/cjk_ui_zt_10.h lib/EpdFont/builtinFonts/cjk_ui_zt_12.h
git commit -m "feat(i18n): traditional chinese translation and its cjk ui faces"
```
Body: the stand-in's origin (OpenCC s2twp from the Simplified file, reviewed), that notoriouslab's human translation
(discussion #1181) replaces it, and the faces' glyph counts and bytes.

### Task 2: Wire the faces and the title pack at runtime

**Files:**
- Modify: `src/CjkUiFonts.cpp` (includes, `LANGUAGES`, the 64 KB `static_assert`)
- Modify: `src/CjkUiPack.cpp` (`CjkUiPack::setLanguage`)
- Modify: `src/UiLanguagePacks.cpp` (`kPacks`)
- Test: `test/ui_font_compression/UiFontCompressionTest.cpp`, `test/cjk_ui_pack/CjkUiPackTest.cpp`,
  `test/fallback_face_provider/FallbackFaceProviderTest.cpp`

**Interfaces:**
- Consumes: Task 1's headers and `Language::ZT`.

- [ ] **Step 1: Tests**

- `UiFontCompressionTest` `FACES`: two rows `{"cjk_ui_zt_10", &cjk_ui_zt_10, GLYPHS(cjk_ui_zt_10), cjk_ui_zt_10PackedBytes, cjk_ui_zt_10PackedCrc32}` and the same for 12.
- `CjkUiPackFiles.DrawWhatTheFlashFacesHoldBitForBit` `pairs`: `{&cjk_ui_zt_10, Region::TraditionalChinese, 10}`,
  `{&cjk_ui_zt_12, Region::TraditionalChinese, 12}` (ChineseTradUI is cut from the same OTF; a mismatch means a
  different source, so find it rather than drop the pair).
- New `FallbackFaceProviderSetup.TheFourCjkUiFacesFitAndTraditionalFirstDrawsItsOwnForms`:
  `setFaces({&cjk_ui_zt_10, &cjk_ui_zh_10, &cjk_ui_ja_10, &cjk_ui_ko_10}, 4)` is true; 設 (U+8A2D, in zt, not in zh)
  draws `faceBytes(cjk_ui_zt_10, 0x8A2D)`; a codepoint both zt and zh hold whose bitmaps differ (found with a
  throwaway loop over zt's intervals, then written as a constant with its character in a comment) draws zt's bytes,
  and with zh first draws zh's.

- [ ] **Step 2: Build all host targets and run the three suites**

Run: `cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/test && ctest --test-dir build/test --output-on-failure -R "UiFontCompression|CjkUiPack|FallbackFaceProvider"`
Expected: PASS (these pin Task 1's data and the provider's fourth slot; the runtime rows below have no host harness).

- [ ] **Step 3: Runtime rows**

`CjkUiFonts.cpp`: include `builtinFonts/cjk_ui_zt_{10,12}.h`; a fourth `LANGUAGES` row `{Language::ZT, {{&cjk_ui_zt_10, ...}, {&cjk_ui_zt_12, ...}}}` last; add both zt sizes to the 64 KB `static_assert`.
`CjkUiPack::setLanguage`: `case Language::ZT: uiRegion = static_cast<size_t>(Region::TraditionalChinese);`.
`UiLanguagePacks` `kPacks`: `{"ZT", nullptr, "ChineseTradUI"}` after `{"KO", ...}`; update the comment above
`LanguagePack` that names the CJK languages.

- [ ] **Step 4: Firmware build**

Take `C:/tmp/pio-c3.lock`, then `PLATFORMIO_CORE_DIR=C:/pc3 pio run -e default`. Expected: links. The size is quoted
CI against CI: the PR's `Build (X3/X4)` `Flash:` line against master's at f5b33218d (6,208,241 B, RAM 67,180 B);
expected ≈ +63 KB flash and a few bytes of RAM (one more `LANGUAGES` row, in flash; `orderFaces`' stack array grows
by one pointer).

- [ ] **Step 5: Format, full host suite, commit**

Run `bin/clang-format-fix -g`, then `ctest --test-dir build/test --output-on-failure -j4`. Expected: `100% tests passed`.
```bash
git commit -am "feat(i18n): draw a traditional chinese ui from its own faces"
```

### Task 3: The language pack and the manifests

**Files:**
- Create: `assets/sd-fonts/Language-ChineseTraditional/zt.cplang` (generated)
- Modify: `lib/EpdFont/scripts/sd-fonts.yaml`, `assets/sd-fonts/fonts.json`, `assets/sd-fonts/fonts-v3.json`
- Test: `test/font_manifest_parser/FontManifestReaderTest.cpp`
  (`TheShippedManifestListsTheLanguageAndHyphenationPacksAfterTheFonts`), and the test holding
  `ShippedFontFilesTest.EveryLanguagePackIsTheSizeAndCrcTheManifestNames`

- [ ] **Step 1: Raise the two tests' shipped-language counts by one; run them**

Expected: FAIL (the manifest still lists the old count).

- [ ] **Step 2: Write the pack**

Run: `python scripts/gen_i18n.py --packs assets/sd-fonts`. Expected: `Wrote assets/sd-fonts/Language-ChineseTraditional/zt.cplang`,
`1 language pack(s) written`; `git status` shows no other pack changed.

- [ ] **Step 3: List it and regenerate the manifests**

`sd-fonts.yaml`, after `Language-ChineseSimplified`: `name: Language-ChineseTraditional`,
`description: "Menus and messages in Traditional Chinese"`, `format: language`, `inDownloadAll: false`. Then the
`generate-font-manifest.py` command from `docs/i18n.md` ("Write its pack"). Expected: the two manifests' diffs add only
the new entry.

- [ ] **Step 4: Tests pass; slot fits**

Run the two tests and `python scripts/test_gen_i18n.py`. Expected: PASS. Then compute the slot need with a scratch
script: the strings blob of `zt` (from `gen_i18n.language_packs`) plus, per size, `align4(PackedBytes) + align4(2 × glyphs)`
(as `faceBytes` in `CjkUiFonts.cpp`), against the same for `zh`. Expected: below the slot (128 KB less its header),
within a few KB of Simplified's ~90 KB. Record both figures for the docs and the PR.

- [ ] **Step 5: Commit**

```bash
git add assets/sd-fonts lib/EpdFont/scripts/sd-fonts.yaml test
git commit -m "feat(i18n): the traditional chinese language pack"
```

### Task 4: Docs

**Files:**
- Modify: `docs/i18n.md` (language list; "Adding a New Language": `0 to 31`, next free `32`, example `_order: "32"`;
  "Chinese, Japanese and Korean": four translations, `cjk_ui_{zh,zt,ja,ko}_{10,12}.h`, the cost figures from the
  headers, the slot sizes from Task 3 Step 4)
- Modify: `docs/future_work/cjk-ui-faces-on-card.md` (eight headers, byte sums from the headers, 繁體中文 among the
  picker's names in step 2)
- Modify: `docs/future_work/ui-languages-and-keyboards.md`, `docs/user-guide/settings.md` (Language), `README.md`:
  31 → 32 languages

- [ ] **Step 1: Recompute every byte figure from the headers** with a scratch script (array sizes of `*Bitmaps`,
  `*Groups`, `*Glyphs`, `*Intervals` for the eight faces) and write them in; no figure copied from the contributor.
- [ ] **Step 2: Commit** `docs(i18n): the traditional chinese interface`

### Task 5: Device check on the X4, then the PR

- [ ] **Step 1: Claim the device**: `ListAgents`, message every live peer, `CMD:STATE` is Home, back up the card's
  `/.crosspoint/lang/` and `settings.json` state.
- [ ] **Step 2: Flash the Task 2 build** to app1 (`docs/serial-test-api.md`, `tools/devctl.py`), copy the web bundle
  and `zt.cplang` to `/.crosspoint/lang/` on the card.
- [ ] **Step 3: Checks**, each with a screenshot: the picker from an English UI shows 繁體中文; `SET` the language to
  ZT; boot log has `read from the language pack` for language 31; Home, Settings (each tab), Library, File Transfer and
  Font Manager in Traditional Chinese, portrait and landscape, no label cut; with ChineseTradUI and ChineseUI
  installed, a Traditional title on Home draws whole; ZT → ZH → ZT each rebuild the slot and draw.
- [ ] **Step 4: Restore** the device's language and card state, ping the peers.
- [ ] **Step 5: Push and open the PR**: what, why (#1182, #1181), the stand-in's origin and the invitation to
  notoriouslab to replace it, verification, cost (Flash lines, slot figures), open points. `gh pr checks` after the push.

### Task 6: Draft the two replies (user request, 2026-12-17; drafts only, nothing posted)

Written for notoriouslab, in the user's voice, into scratch files shown to the user in full.

- [ ] **Step 1: Discussion #1181 reply**: answers to their three questions (image now; `ZT`, and why not `ZHTW`: the
  two-letter decline key; the fourth face slot is fine, the card move frees the slots later); what the branch/PR has
  and that its translation is a machine stand-in; how to contribute theirs: a PR against `master` replacing
  `lib/I18n/translations/chinese_traditional.yaml` (after ours merges, or onto our branch while it is open), then
  `build_cjk_ui_fonts.py`, `gen_i18n.py --packs assets/sd-fonts` and the manifest command, the host suites, and a look
  at the X4 screens for cut labels; credit via `Co-authored-by`. Link the PR and the measured costs.
- [ ] **Step 2: Issue #1182 reply**: two or three sentences: it is going in the image as `ZT`, the PR number, and a
  link to the discussion reply for how to contribute the human translation.
