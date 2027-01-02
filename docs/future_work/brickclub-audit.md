# Brick Club Repository Audit vs. Witch Reader

Status: snapshot against `master` (`9c4bf3772`, including merged PRs [#1519](https://github.com/jpirnay/witchhunt-reader/pull/1519), [#1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), [#1527](https://github.com/jpirnay/witchhunt-reader/pull/1527), [#1529](https://github.com/jpirnay/witchhunt-reader/pull/1529), [#1536](https://github.com/jpirnay/witchhunt-reader/pull/1536), and [#1540](https://github.com/jpirnay/witchhunt-reader/pull/1540)) and `freeink-sdk/` (including merged [#89](https://github.com/jpirnay/freeink-sdk/pull/89)).

Audit of all **41 accessible GitHub repositories + Codeberg's `shrike_reader`** cataloged on [The Brick Club List](https://brickclub.pages.dev/) (excluding `jpirnay/witchhunt-reader` itself, inaccessible `casper`/`crosspoint-reader-lua`, and pure novelty/offensive ports like `doom-xt4`/`biscuit`/`CrossWordle`/`CrossPlant`), cross-checked against Witch Reader, `freeink-sdk/`, and [SCOPE.md](../../SCOPE.md).

---

## 1. Confirmed Bugs & High-Priority Codebase Checks

These items were verified directly against Witch Reader's source tree (items Witch Reader already solves are listed in Section 4).

### Confirmed Missing Fixes — Merged in [PR #1519](https://github.com/jpirnay/witchhunt-reader/pull/1519) (`fix/brickclub-confirmed-fixes`)

1. ✅ **Vancouver timezone moved to permanent UTC-7** (`crosspoint-reader` `#4994`, Steve Statia — merged in `#1519`, commit `02dd1d102`)
   - Split `"Los Angeles / Vancouver"` into `"Los Angeles"` (`PST8PDT`) and `"Phoenix / Vancouver"` (`MST7`) in place in `src/util/Timezones.cpp` (preserving saved `clockTimezone` indices), updated `src/util/TimezoneDetectMap.h` (`America/Vancouver` → `"Phoenix / Vancouver"`), and added regression coverage in `test/timezone/TimezoneTest.cpp`.
2. ✅ **Vedic Extensions (`U+1CD0–U+1CFF`) included in Devanagari stem fitting** (`aimindseye/rustmix-x4-firmware` — merged in `#1519`, commit `3f91d41c5`)
   - Added `in(0x1CD0, 0x1CFF)` to `fitScriptOf()` in `lib/EpdFont/ttf/TtfStemFit.cpp` (matching `make_shaped_book_fonts.py`) with boundary assertions in `test/ttf_rasterizer/TtfStemFitTest.cpp`.
3. ⚠️ **Active BLE CPU clock lowered to 80 MHz on ESP32-C3; BLE modem/light sleep still open** (`andrewjiang/flowe-os` `v0.7.0` — merged in `#1519`, commit `7db2d59be`)
   - **Merged in PR #1519:** added `IdleClock::waitMhz()` (`lib/hal/IdleClock.h`, `lib/hal/HalPowerManager.{h,cpp}`, `src/main.cpp`, `test/idle_clock/IdleClockTest.cpp`) so C3 boards step down from 160 MHz → 80 MHz (keeping the 80 MHz APB bus clock) during idle polling and waveform waits while BLE is active, instead of staying at 160 MHz.
   - **Still open (future work):** enabling ESP-IDF `CONFIG_PM_ENABLE` + `CONFIG_BT_CTRL_MODEM_SLEEP` for BLE-alive light sleep (`flowe-os`'s 44 mA → 7 mA drop) requires a C3 core rebuild, `ld/esp32c3-iram-budget/sections.ld` regeneration, and on-device X3/X4 validation against `HalPowerManager::lightSleep()`'s manual `GPIO13` latch hold and tick catch-up.
4. ✅ **EEGO A4 manual Display Calibration UI exposed in Settings** (`crosspoint-reader` `#4813`, Justin Mitchell & Uri Tauber — merged in `#1519`, commit `2b2168574`)
   - Added `HalCapabilities::vcomCalibrationReadings()` (`3` for `UC8279C`, `0` elsewhere), `DisplayCalibrationActivity` (modeled on `ScreenRepairActivity`, with `ConfirmationActivity`, `preventAutoSleep()`, `RenderLock`, 3× `display.refreshVcom()`, and `FULL_REFRESH`), and **Settings → Display → Refresh → Calibrate Display**.

All five firmware PRs ([#1519](https://github.com/jpirnay/witchhunt-reader/pull/1519), [#1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), [#1527](https://github.com/jpirnay/witchhunt-reader/pull/1527), [#1529](https://github.com/jpirnay/witchhunt-reader/pull/1529), [#1536](https://github.com/jpirnay/witchhunt-reader/pull/1536)) passed **19/19 GitHub CI checks** and [freeink-sdk #89](https://github.com/jpirnay/freeink-sdk/pull/89) passed **2/2 checks**; all are **merged on `master` / `witchhunt`**. None have been verified on physical hardware for their specific edge cases yet.

### Audited Edge Cases

Legend: ✅ **Merged on `master` ([#1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), [#1527](https://github.com/jpirnay/witchhunt-reader/pull/1527), [#1529](https://github.com/jpirnay/witchhunt-reader/pull/1529), [#1536](https://github.com/jpirnay/witchhunt-reader/pull/1536))** · 🟡 **Partial / minor remaining hardening** · 🟢 **Already handled**

| # | Edge Case | Verdict | Status & Codebase Findings |
| --- | --- | :---: | --- |
| **1** | **KOReader `DocFragment[N]` spine-index mismatch vs. percentage** (`crossfade` `v1.3.2`) | ✅ | **Merged ([PR #1527](https://github.com/jpirnay/witchhunt-reader/pull/1527), `016f6d39f`):** `ProgressMapper::toCrossPoint()` rewrites `DocFragment[N]` and probes `percentageSpineIndex` whenever the XPath spine parsed cleanly (`outSearched == true`) without an exact match (or when `DocFragment[N]` is out of range), recovering exact text-point offsets on shifted spines and falling back to the percentage spine when the XPath spine had no match at all, while keeping exact XPath matches authoritative (`#268`). Tested in `ProgressMapperTest.cpp`. |
| **2** | **Footnote page after hyphenation (`#4999`) & round-trip jumps (`#4924`)** (`crosspoint-reader`, `minuta`) | 🟡 | **Primary `#4999` & `#4924` already handled** (`TokenBoundary::parserTokens()` avoids hyphenation double-counts; `waitingMarks_` + `EpubLinkBackStack` prevent round-trip drift). **Minor gap:** `pendingFootnotes` stamps `tokenOfLink()` at `</a>` (`lib/Epub/Epub/parsers/ChapterHtmlSlimParser.cpp`), so a multi-word link crossing a page break (or containing `<br>`) lands on the ending page/post-`<br>` block. |
| **3** | **ESP32-C3 `setCpuFrequencyMhz` (`PLL → XTAL`) APB/SPI transient** (`shrike_reader` `v1.9.2`) | 🟡 | **Waveform-wait hooks are already SPI-safe** (CS deasserted, `HalSpiBus::Lock` held). **Hardening gap:** `setPowerSaving()` / `Lock()` (`lib/hal/HalPowerManager.cpp`) switch `160 ↔ 10 MHz` without acquiring `HalSpiBus`, so `renderTask` waking during an unlocked loop-task SD read (e.g. `card_log::service()`) can jump APB 8× mid-SPI-transfer. **Fix:** guard `!waitsOnBusClock()` clock changes with `HalSpiBus::TryLock` / `Lock`. |
| **4a** | **X4 Classic panel-controller probe order** (`crossmux #459`) | 🟢 | **Already handled:** `BoardConfig::holdPowerRails()` runs first (`src/main.cpp`), and `HalDisplay::startPanel()` calls `applyXteinkDisplayController()` (`lib/hal/HalDisplay.cpp`) before `einkDisplay.begin()`. |
| **4b** | **EEGO A4 BLE remote** (`crossmux #470`) | 🟢 | **Already handled:** all three `eego_a4*` envs in `platformio.ini` include `${ble_s3}` with `FREEINK_CAP_BLE_HID_HOST=1` and PSRAM NimBLE. |
| **4c** | **Seeed reTerminal Sticky I2C / USB detection** (`papyrix-reader`) | ✅ | **Merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `be1d6bcb0`):** `HalI2cBus::ensureBusStarted()` honors `gauge.i2cBus` / `sensors.i2cBus` (`Wire1` when `SOC_I2C_NUM > 1 && bus == 1`) and checks `bus == 0` before skipping touch-owned `Wire`; `X3GPIO::readI2CReg16LE()` / `readBQ27220CurrentMA()` route through `gaugeWire()` and `batteryGauge.gaugeAddr`. *(Not yet verified on physical Sticky hardware.)* |
| **5** | **C3 OTA TLS heap fragmentation (`-125 MEMORY_E`)** (`CrossPoint-CJK`, `midad`, `crosspet`) | 🟡 | Firmware download already uses adaptive Range chunking (`6 KB → 1 KB`) with `MEMORY_E` step-down (`RangeDownload.cpp`). **Gap:** `OtaUpdater::checkForUpdate()` (`src/network/OtaUpdater.cpp`) is unchunked (`fetchUrlVerified`), `OtaUpdater::OOM_ERROR` is never returned, and there is no `SILENT_REBOOT_TARGET_OTA` clean-boot path after long C3 reading sessions. |
| **6** | **Crash-resilient boot (skip auto-reopening crashing book)** (`SUMI`) | ✅ | **Merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `c546bd072`):** `setup()` (`src/main.cpp`) captures `crashedBoot` (`HalSystem::isRebootFromPanic()` or `esp_reset_reason()` in `{PANIC, INT_WDT, TASK_WDT, WDT, BROWNOUT}`) before `clearPanic()` and gates `resumeIntoBook` with `!crashedBoot`. |
| **7** | **C3 BLE heap safeguards** (`CrumBLE v4.7.3`) | ✅ | **Merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `4658179ae`):** `LentLookupScratch` (`DictionaryWordSelectActivity.cpp`), `ttfReclaim()` (`SdCardFontSystem.cpp`), and `EpubReaderActivity::renderContents()`'s `glyphStarvedRedraw_` retry path reclaim the C3 BLE standing lend when it holds the secondary framebuffer. |
| **8** | **BLE RPA bonding, TX power & NVS/SPI contention** (`microslate-firmware`) | ✅ | **Merged ([freeink-sdk #89](https://github.com/jpirnay/freeink-sdk/pull/89) `cb225af7`/`04cb4841`, [witchhunt-reader #1536](https://github.com/jpirnay/witchhunt-reader/pull/1536) `fa167e38c`):** added `BLE_SM_PAIR_KEY_DIST_ID` to `setSecurityInitKey`/`setSecurityRespKey`, persisted/exposed `connInfo.getIdAddress()` in `onLinkUp()` (preserving pre-pairing scan names, updating `g_selectedAddr`, and upgrading pre-RPA bond entries in place so auto-reconnect and `deleteBond()` target the stable identity address), added `BleKeyboardHost::setTxPower(int8_t dbm)` + optional `FREEINK_BLE_HID_TX_POWER_DBM`, and updated `docs/ble-keyboard-host.md`. Verified with `1,385/1,385` SDK host tests and full 9-board CI matrix. *(Not yet verified on physical RPA remote hardware.)* |
| **9** | **CJK/Korean layout & `sup`/`sub` / ruby edge cases** (`crosspoint-reader-ko`, `leecming82`) | 🟡 | **9a (`sup`/`sub` width), 9c (CSS margins & hanging indent), normal 9d (CJK ruby bottom-of-page) already handled; 9b merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `3dde6dfe0`):** horizontal `SUP`/`SUB` underlines in `TextBlock.cpp` anchor to `wordY + ascender + 2` with `1 px` thickness below 75% scale (tested in `WordSizeLayoutTest.cpp`). **Found in the recheck of 2027-01-02, not by this audit:** in Chinese and Japanese text a line could end between a character and the `<sup>`/`<sub>` it carries, so a note's number could start the next line, and a CJK-Latin gap stood on both sides of it; fixed with section version 175. **Remaining 9d gap:** a CJK line with Hebrew or Arabic in it loses its ruby and emphasis dots, and can run past the margin: [cjk.md](cjk.md#a-cjk-line-with-hebrew-or-arabic-in-it). |
| **10** | **Corrupt/slow EPUB images & cancelled parse / SD-error UI** (`snapix`, `CrossPoint-CJK`, `papyrix-reader`) | 🟡 | **10b already handled; 10c merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `99667bca2`):** `FileBrowserModel::resultsLost()` reports `STR_SD_CARD_ERROR` when a normal folder fails to read with 0 entries (`!deepSearch && !usesIndex() && listingCut && files.empty()`, tested in `FileBrowserModelTest.cpp`). **Remaining 10a gap:** `ImageBlock::renderPlaceholder(..., Placeholder::Failed)` (`lib/Epub/Epub/blocks/ImageBlock.cpp`) skips stored `altText`; extraction/empty/unsupported failures don't record into `DecodeFailures`; `PngToFramebufferConverter.cpp` has no `CooperativeAbort::shouldAbortLongTask()` check. |
| **11** | **Overwriting a book under the same filename** (`cpr-vcodex`, `matcha-reader`, `crossmosa`) | ✅ | **Merged ([PR #1529](https://github.com/jpirnay/witchhunt-reader/pull/1529), `3f75d7972`, `e589f3e1c`):** added 24-byte `fingerprint.bin` check in `Xtc::load()` (preserving reading state on invalidation); called `clearCacheIfContentChanged()` (guarded by `BookMetadataCache::cacheExists()`) in `Epub::loadForCover()` & `loadForMetadata()` and cleared `g_coverMemo` on invalidation; resolved `bookSize == 0` and mixed FAT mtime in `BookDetailsLookup`; folded book file size + FAT mtime into `RecentBookMetadata` stamps so Home refreshes title/author/series automatically. Tested in `XtcCoverTest.cpp` & `FingerprintTest.cpp`. |
| **12** | **OPDS query params (`?raw`), redirects & HTTPS feed staging** (`crosslink #1535`, `cpr-vcodex`) | ✅ | **Merged ([PR #1527](https://github.com/jpirnay/witchhunt-reader/pull/1527), `20c00d46c`, `0427e9b3b`):** stripped `?#` in `OpdsAcquisition::trimmedHrefView()` and `downloadCoverSidecar()`; fixed `SecureHttpClient::resolveRedirect()` for queries containing `/`, `?query`-only, and `//host` redirects; replaced broken `http` prefix checks with `UrlUtils::buildUrl()`; staged OPDS feeds to `/.crosspoint/opds_0/feed.tmp` via `HttpDownloader::downloadToFile(..., &finalUrl)` before constructing `OpdsFeedParser`/`OpdsEntryList` and resolved entry/search/OSD/pagination links against `finalUrl`; invoked `sink.progress` for chunked (`total == 0`) Back cancellation. Tested in `OpdsParserTest.cpp` & `CredentialRedirectTest.cpp`. |
| **13** | **Library author normalization (`#3780`/`#3856`) & AppleDouble `._*` scans** (`crosspoint-reader`, `rustmix`) | ✅ | **Upstream `#3780`/`#3856` do not reproduce; 13b merged ([PR #1526](https://github.com/jpirnay/witchhunt-reader/pull/1526), `1e8c593f6`); 13a merged ([PR #1529](https://github.com/jpirnay/witchhunt-reader/pull/1529), `a59e4bce0`):** normalized typographic apostrophes/dashes/quotes to ASCII, added Cyrillic/Greek/Vietnamese folding, handled generational suffixes (`Jr.`/`Sr.`/`II`–`IV`) in `authorFilingName()` and `authorHash()`, and bumped `AUTHOR_KEYS_REVISION` to `2` (tested in `LibraryKeysTest.cpp`). |

**Remaining open edge cases (low-to-medium priority hardening):**
- `#2` (multi-word footnote link crossing a page break or containing `<br>`)
- `#3` (guarding `!waitsOnBusClock()` `160 ↔ 10 MHz` switches in `HalPowerManager::setPowerSaving()` / `Lock()` with `HalSpiBus`)
- `#5` (unchunked `OtaUpdater::checkForUpdate()` & `SILENT_REBOOT_TARGET_OTA` clean-boot path on C3)
- `#9d` (a CJK line with Hebrew or Arabic in it: [cjk.md](cjk.md#a-cjk-line-with-hebrew-or-arabic-in-it))
- `#10a` (rendering `<img alt>` in `Placeholder::Failed`, recording extraction/empty/unsupported failures in `DecodeFailures`, and adding `CooperativeAbort::shouldAbortLongTask()` to `PngToFramebufferConverter`)
- BLE-alive modem/light sleep (`CONFIG_PM_ENABLE` + `CONFIG_BT_CTRL_MODEM_SLEEP` C3 core rebuild)

---

## 2. High-Impact In-Scope Feature Gaps

Filtered strictly against [SCOPE.md](../../SCOPE.md) (core reading, typography, e-ink/power performance, library management, local transfer/sync, scripts/formats, offline reference tools).

### A. Typography, Layout & E-Ink Display

- **Granular multi-step paragraph spacing** (`crosspoint-reader`, `obijuankenobiii/inx`, `kiokonaki/lector`): Witch Reader now has word & character spacing (landed on `master` in PR `#1540`), while paragraph spacing remains On/Off.
- **Reading Guidelines** (`crosspoint-reader`, `inx`, `matcha-reader`): Thin lines beneath horizontal lines / beside vertical columns (plus grid/notebook modes in `inx`; Witch Reader currently only has guide dots between words).
- **Hanging punctuation & flush-left opening paragraphs** (`Jon-Vii/marigold-os` `v0.10.0`): Marigold's is the optical margin of Latin text. For CJK it is optional in both W3C drafts (JLREQ 2.5.1, CLREQ 6.1.3, which adds that most Chinese publications do not use it); not proposed there.
- **Monospace font for `<code>`/`<pre>` blocks** (`kiokonaki/lector` `v0.66.0`).
- **Wider font size & margin ranges**: `0 px` margin (`crosspoint-reader-ko`; Witch Reader minimum is `5 px`), `8 pt` "Teensy" (`shortbread`) up to `32 pt` accessibility size (`crossmosa`; Witch Reader caps at `26 pt`).
- **3-level synthetic Fake Bold** (`unbrokendub/snapix`, `matcha-reader`): Works on `.cpfont`/built-in faces without a separate bold font file.
- **Bionic Reading intensity (`Subtle` vs. `Normal`)** (`franssjz/cpr-vcodex`; Witch Reader is binary On/Off).
- **CJK/Vertical refinements** (rechecked 2027-01-02 against the code, both projects' sources and six books):
  - **Furigana on/off** (`matcha-reader`): a gap, described in [cjk.md](cjk.md#decisions-from-the-matcha-reader-triage-2026-11-15). Not proposed: its **ruby scale** (40–70%), because half the base's size, which we use, is JLREQ's rule (3.3.3), and its source filter `Book`, which only tells the readings matcha's own furigana tool adds from the book's.
  - **Kanji/kana/Greek CSS `list-style-type`** (`matcha-reader`): a gap. Such a list shows `1.` or a bullet. None of the six books has one. `CssListStyle` is stored in three bits with one value left, so more styles need a `CSS_CACHE_VERSION` bump.
  - **Upright digits in the note marks of vertical text** (`anki630/crossmosa`) (decide): a mark in a column is already half size and on the right, but its digits lie on their side. Digits stand upright only where the book's CSS asks for it ([writing-modes.md](../design/writing-modes.md)).
- **Full-bleed edge-to-edge full-page image mode** (`crossmosa`) & **full-screen EPUB image viewer with 2× zoom, pan, and wide-image rotation** (`kiokonaki/lector` `v0.66.0`; Witch Reader's `BmpViewerActivity` lacks zoom/pan/rotate).
- **Custom UI/menu font family** (`crosspoint-reader`, `CrossPoint-CJK`, `matcha-reader`) & **on-device Font Preview / A/B side-by-side comparison** (`CrossPoint-CJK`, `duet-xteink`).
- ~~**X3 no-flash periodic BW reinforcement waveform & 3-pass Magic Flash** (`Sichroteph/YACP` `v1.4.0`/`v2.1 RC2`)~~ — **Evaluated & skipped:** reuses OEM `aa_pre_bw_mid` 3× (~1.4–1.6 s) on X3 and UC8279 `0x68` (AA-off light text only). Witch Reader's X3 `_half_diff` (~0.7–0.8 s, no black flash, camera-tuned) + retuned `_fast` + One-Pass Text AA + `PanelRest` already outperform it, and repeated unidirectional drives shift X3 VCOM (`HalfSettlePlan.h`, `#1180`).
- ~~**Sub-200 ms partial-line waveforms with panel keep-alive (10 s idle timeout) & UI damage-rect tracking** (`microslate-firmware` `3.0.6`, `TernOS`)~~ — **Tested on X4 Classic (`UC8179`) & rejected** (see [display-and-refresh.md](display-and-refresh.md#short-1-phase-ui-waveforms-microslate-quickrefresh)): MicroSlate's 1-phase `QuickRefresh` at `PLL 0x0F` (5.25 ms/frame) cut `displayBuffer()` from 629 ms to 338/297/255 ms (32/24/16 frames) in Settings & FileBrowser, but ~126 ms of white drive (vs. `kRestTextUc8179`'s ~320 ms) is insufficient to clear solid-black list selection bars, leaving visible grey residue on every deselected row. TernOS's damage-rect tracker only skips CPU redraws and still runs full-screen refresh on X4 hardware.
- **Frontlight brightness & warmth schedule** (`matcha-reader`): Gradual dimming/warming by clock or sunset-to-sunrise (Witch Reader currently schedules Dark Mode only).

### B. Reading Experience & Navigation

- **Highlights & Clippings (excerpt-only, no typed notes)** (`crosspoint-reader`, `CrossInk`, `cpr-vcodex`, `CrumBLE`, `lector`, `matcha-reader`): Select spans via word picker / touch drag, save to `My Clippings.txt`, view/jump across books, export, and sync via KOReader/CrossPoint Sync — plus **multi-word phrase dictionary lookup** on selections.
- **Status bar reading pace & split top/bottom layout** (`cpr-vcodex` `2.1.0`, `lector` `v0.67.0`, `YACP` `v2.1 RC`): Show `WPM` or `Time Read Today` inside the reader status bar (the time left in the chapter or the book is in); optional split bar (clock/date/battery at top, book progress at bottom).
- **Collapsible / folding hierarchical Table of Contents** (`kiokonaki/lector` `v0.67.0`): Opens with only the current chapter's branch unfolded (`[+]`/`[-]`).
- **Jump Back & Recent Pages history** (`matcha-reader`): Persisted jump history across TOC / Go to % / bookmark / chapter jumps (Witch Reader's 3-step history covers links/search only).
- **Stable whole-book reference page numbers** (`cpr-vcodex` `x-locations.json`, `lector` synthetic steady pages): Invariant across font/margin changes for EPUBs without a publisher `page-list`.
- **Auto-turn visual countdown progress bar** (`hiitsalice/minuta` `v2.0`).
- **Transactional typography OOM rollback** (`duet-xteink` `alpha.9`): Automatically reverts to the last working font/layout if a relayout runs out of RAM.
- **Promote per-book settings directly to global defaults** (`CrossInk` `v2.1.0`) or **"Steal Look"** from another book (`lector`).

### C. Library, Home & Organization

- **Indexed Title, Author, Series & Metadata/Tag Search** (`crosspoint-reader`, `AvesO3`, `duet-xteink`) + removing the 2,000-book index cap via disk-paged lists (`aalu` `v3.3.0`, `crosspoint-reader` 4,096). Witch Reader's Library search is currently filename-only.
- **Series Grouping (stacked cover tiles) & User Collections / Shelves / Tags / Favorites** (`cpr-vcodex-steroids`, `CrumBLE`, `crossfade`, `aalu`, `lector`, `inx`, `matcha-reader`, `AvesO3`): Collapse multi-volume series into one cover stack with volume-order drill-in; organize books into custom shelves/tags independent of filesystem folders; filter by `All / Unread / In Progress / Finished / Favorites`.
- **Pin a Book to Home** (`crossfade` `v1.1.0`, `AvesO3`). *(Touch Home cover long-press book options menu landed on `master` in PR `#1513`.)*
- **On-device File Rename, Multi-select Batch Delete & Recycle Bin** (`crosspoint-reader`, `microslate-firmware` `3.0.3`, `papyrix-reader`).
- **Orphan-only Storage Cache Cleanup** (`lector`, `duet-xteink` `.attic`): Purges cache directories for deleted books without wiping valid caches.
- **Hide Button Hints setting** (`crossfade` `v1.1.0`) & **Minimal zero-cover Home switcher / pure B&W Terminal UI theme** (`YACP`, `shrike_reader`).

### D. Scripts, Formats & Offline Reference Tools

- **Thai script support** (`bigbag/papyrix-reader`, `unbrokendub/snapix`): Explicitly listed as unsupported in Witch Reader's `README.md`.
- **Additional reflowable book formats**: **FB2 / FB2.ZIP** (`papyrix-reader`, `InkPointX`, `snapix`), **standalone `.html`/`.htm`** (`papyrix-reader`, `snapix`, `crosspoint-reader-apps`), and experimental on-device **`.mobi`** (`inx`).
- **Fully mirrored RTL UI menus** (`midad-by-foulad`; Witch Reader translates RTL strings but keeps menus laid out LTR) and **Arabic kashida justification** (`midad-by-foulad`).
- **Dictionary UX & Language-Learning upgrades**:
  - **Per-book dictionary override**, **dictionary lookup history**, **quick dictionary switcher in reader menu**, and **compact definition size** (`YACP`, `cpr-vcodex`, `CrumBLE`, `seek-reader`, `duet-xteink`).
  - **Hold-scroll & wrap-around in word picker** + **whole hyphenated word selection** (`hiitsalice/minuta`) + **in-context popup anchored above/below the selected word** (`shortbread`).
  - **On-device Wi-Fi dictionary installer** (`matcha-reader`; Witch Reader's installer is web-UI only).
  - **Morphological deinflection / lemmatization** (Japanese conjugations, Korean particles, European verb forms) & **frequency-based Chinese segmentation** (`matcha-reader`, improving on longest-prefix matching).
  - **Standalone offline Thesaurus** (`crosspoint-reader-almanac`).

### E. Performance, Power, Sleep & System

- **Pre-index books while asleep & charging** (`CrossInk` `v2.1.0`, `cpr-vcodex` `2.1.0`): Pre-builds caches for unfinished recents/folders while plugged in, aborting cleanly on wake or unplug.
- **Off-device EPUB Pre-Bake & Optimize-Existing-Books on SD** in Web Transfer (`CrumBLE`, `inx`) + **Folder Upload** & **Web UI Screenshots Gallery tab** (`lector`, `CrossNotes`).
- **Back-stack persistence across Wi-Fi/USB reboots** (`lector` `v0.64.0`): Returns to the exact calling screen/row (e.g. specific OPDS server or KOReader settings) after a C3 memory-reclaim reboot instead of dropping back to Home.
- **Sleep screen UX**:
  - **Tap Power while asleep to cycle sleep artwork** (`CrumBLE`, `duet-xteink`).
  - **Per-book sleep image galleries** & **browser crop + live 4-level dither preview** (`YACP` `v1.5.0`).
  - **Quick Resume corner badge** (`CrumBLE`) & **only engaging Quick Resume when sleeping from an actual book page** (`crossfade`).
  - **Scheduled daily auto-wake from deep sleep** (`Glance-DailyAgenda`) — ideal for refreshing Witch Reader's plugin Home/Sleep images on a schedule even without manually reading/sleeping.
- **Battery Autonomy telemetry** (`YACP`): Tracks % drop per sleep & pages turned per charge cycle in 96 bytes (zero per-page SD writes), plus optional X3 `mA` draw in status bar.
- **Reading Stats depth**: **Monthly / 91-day / 12-month Reading Heatmap**, **Daily Reading Goal**, **custom day-start hour** (for late-night readers), **ignored paths**, **manual correction/reset**, and **dated stats backup/restore** (`cpr-vcodex`, `duet-xteink`, `YACP`, `matcha-reader`, `shrike_reader`).
- **Controls & Security**:
  - **X3 Tilt "Both directions advance"** (`cpr-vcodex`, `YACP`) & **dual-button chord** (e.g. press both page keys together to toggle frontlight, `YACP`).
  - **Device Wake PIN Lock** with SD recovery (`AvesO3`).
  - **Raw-partition SD cross-flasher** bypassing `esp_image_verify` for USB-locked X3/X4 units (`crosspet` `1.8.4`) + **direct-to-File-Transfer boot chord** (`YACP`).
  - **Inverted portrait UI** across menus, not only inside books (`CrossPoint-CJK`).

### F. Sync & Local Transfer

- **Serverless ESP-NOW Nearby Sync** (`duet-xteink`, `CrossInk`): Direct device-to-device reading progress & stats merge without Wi-Fi or a server.
- **LocalSend LAN receiver** & **AirPrint / IPP network printer** (`bigbag/papyrix-reader`) — zero-friction push from phones/desktops.
- **BLE file transfer + automatic BLE clock sync** (`psychoplath9450/SUMI`) — especially useful for clockless X4s offline.
- **KOReader Sync extras**: **Custom Device Name** (`crossfade`), **named server profiles** (`cpr-vcodex`, `crosspoint-reader-ko`), **custom HTTP headers** (`crosspoint-reader-ko`, `crossmux`), **BookFusion sync** (`shrike_reader`), and **OPDS filename format** (`Author - Title` vs `Title - Author`, `cpr-vcodex`) + **cached instant OPDS back-navigation & hold-Back-to-Home** (`crossmosa`, `crosspoint-reader`).

---

## 3. Outdated Brick Club Note About Witch Reader

On `brickclub.pages.dev`, the entry for `jpirnay/witchhunt-reader` currently includes this warning:

> *"Note: The SD flasher currently scans firmware .bin files from subfolders. If the firmware is placed directly in the SD card root, it may not appear in the firmware selection list."*

In the current codebase, `src/activities/settings/SdFirmwareUpdateActivity.cpp` launches `FileBrowserActivity` rooted at `"/"` in `Mode::PickFirmware`, so `.bin` files in the SD root **are** shown.

---

## 4. Already Present in Witch Reader (Verified & Filtered Out)

To avoid false positives, the following frequently praised items from other Brick Club repos were verified as **already implemented** in `witchhunt-reader` / `freeink-sdk`:

- **Knuth–Plass DP line breaking** (`lib/Epub/Epub/ParsedText.cpp`)
- **X3 UC8253 redundant `PON` guard & two-phase BUSY polling** (`freeink-sdk/libs/display/FreeInkDisplay/src/driver/Uc8253X3Driver.cpp`)
- **X3 & X4 `GPIO13` latch hold in light sleep & SD-rail cut in deep sleep** (`lib/hal/HalPowerManager.cpp`, `freeink-sdk/libs/hardware/PowerManager/src/PowerManager.cpp`)
- **X4 ADC battery median-of-3 + deadband** (`freeink-sdk/libs/hardware/BatteryMonitor/src/BatteryMonitor.cpp`)
- **64-bit XTC offsets (>2 GB files)** (`lib/Xtc/Xtc/XtcParser.cpp`)
- **Buffered SD page-cache I/O** (`BufferedFileWriter`/`BufferedFileReader`) & **atomic file replacement** (`FileReplace::recover`)
- **Non-blocking USB enumeration wait on boot** (`src/main.cpp`, citing `YACP`)
- **BLE passkey pairing support** (`src/BleRadio.cpp`) & multi-remote key preservation (including NimBLE CSFC/bond-slot fix in PR `#1516` / CrossPoint `#4995`)
- **Touch Home cover long-press book options menu** (`master` PR `#1513`, inspired by CrossInk 2.1.0), **Enclosed CJK preset (`U+3200–32FF`) + Arabic AE UI shaping** (`master` PR `#1514` / CrossPoint `#4906`), and **word & character spacing** (`master` PR `#1540`)
- **3-letter ISO 639-2 hyphenation mapping** (`lib/Epub/Epub/hyphenation/Hyphenator.h`)
- **Seeed reTerminal Sticky `SSD2677` driver** (`freeink-sdk/libs/display/FreeInkDisplay/src/driver/Ssd2677Driver.cpp`)
- **Inline footnote sheets, Dark Mode scheduling, Fast 1-pass AA, PNG sleep overlays, auto-rotate, tilt flick, USB serial transfer, full OpenType Arabic/Indic/Burmese shaping, vertical CJK + ruby + emphasis dots + `tate-chu-yoko`**.
- **Natural sorting** (`cpr-vcodex-steroids`; `Book 2` before `Book 10`): the Books tab sorts names with `FsHelpers::naturalCompare` (`src/activities/home/FileBrowserModel.cpp`).
- **Pinning a sleep image** (`CrossInk`, `lector`, `microreader`, `crosspet`): **Set Sleep** in a picture's options writes `/sleep.bmp`, which the Custom sleep screen shows before the images of the `.sleep` folder (`src/util/SleepBmp.h`).
- **No plaintext passwords on the card** (`lector` `v0.65.0`) & **write-only KOReader password in the web settings** (`cpr-vcodex`): Wi-Fi, OPDS and KOReader passwords are stored XOR-obfuscated with the device's MAC address (`src/WifiCredentialStore.h`, `src/OpdsServerStore.h`), which is not encryption, and the settings API says only whether a password is set (`src/network/CrossPointWebServer.cpp`).
- **Tables on vertical pages** (`matcha-reader` sets a table's rows as columns of text, one after the other; here it keeps its grid, turned with the page) and **centred columns on a vertical page** (`anki630/crossmosa`; `master` PR [#1487](https://github.com/jpirnay/witchhunt-reader/pull/1487)).

---

## 5. Out-of-Scope Repos & Features (Per `SCOPE.md`)

Excluded from recommendations: interactive PDA apps/games (`SUMI`, `shortbread`, `shrike_reader`, `crosspet`, `crossmux`, `papyrix-reader`, `crosspoint-reader-apps`, `CrossWordle`, `doom-xt4`, `CrossPlant`), embedded Lua VMs (`cpr-vcodex-steroids`, `SUMI`, `rustmix`), on-device typed annotations/typewriters (`CrossNotes`, `microslate-firmware`), AI translation (`matcha-reader`), AO3 scraping (`AvesO3`), WeRead cloud (`crossmux`), iOS productivity OS (`flowe-os`), PalmOS emulator (`TernOS`), wireless security tools (`biscuit`), built-in RSS/Wikipedia/almanac apps (`almanac`, `crosspoint-reader-apps`), and PDF rendering (`InkPointX`).
