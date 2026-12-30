#include "FontSelectionActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_heap_caps.h>

#include "CrossPointSettings.h"
#include "FontPreviewCache.h"
#include "MappedInputManager.h"
#include "SdCardFontGlobals.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace fui = freeink::ui;

void FontSelectionActivity::onEnter() {
  // Before the lock: the names may have to be read from the card.
  const int count = static_cast<int>(fontFamilyOptionCount()) + (overrideSetting ? 1 : 0);
  const int chosen = overrideSetting ? static_cast<int>(overrideSetting->getEnumSelectedIndex())
                                     : static_cast<int>(fontFamilyDynamicGetter(nullptr));

  RenderLock lock(*this);
  fontCount = count;
  fontsLeftOut = sdFontSystem.registry().leavesOut();
  chosenRow = chosen < count ? chosen : 0;
  lendPreviewArena();
  UiListActivity::onEnter();
  nav.selected = chosenRow;
  updatePreviewFontLocked(chosenRow);
  showNoteWithLastFont(chosenRow);
}

void FontSelectionActivity::onExit() {
  // Nothing may be drawn before the return: the exit's busy indicator may still be finishing, and
  // with the buffer lent its finish reads the write buffer (see returnPreviewArena).
  dropPreviewFont();
  returnPreviewArena();
  UiListActivity::onExit();
}

void FontSelectionActivity::lendPreviewArena() {
  if (previewArena_ || !renderer.hasSecondaryBuffer()) return;
  // HomeActivity's lend sequence. Safe with the transition's busy-indicator waveform still running:
  // the copy only reads the displayed frame, and the RED seed and the borrow both drain it first.
  renderer.syncWriteBufferFromDisplayed();
  renderer.syncRedRamFromFrameBuffer();
  size_t lentSize = 0;
  uint8_t* lent = renderer.borrowSecondaryBuffer(&lentSize);
  if (!lent) return;
  previewArena_ = makeUniqueNoThrow<BuildArena>(lent, lentSize);
  if (!previewArena_ || !previewArena_->valid()) {
    previewArena_.reset();
    renderer.returnSecondaryBuffer();  // cannot fail: the region never entered the heap
    return;
  }
  // The selector draws only plain black-and-white frames, so FAST keeps diffing against the seeded
  // RED baseline instead of degrading to HALF on the X4. No-op on X3.
  renderer.setSingleBufferFastDiff(true);
  LOG_DBG("FPRV", "Lent secondary framebuffer for previews (%u bytes)", static_cast<unsigned>(lentSize));
}

void FontSelectionActivity::returnPreviewArena() {
  if (!previewArena_) return;
  previewArena_.reset();
  renderer.returnSecondaryBuffer();  // cannot fail: the region never entered the heap
  renderer.setSingleBufferFastDiff(false);
}

void FontSelectionActivity::loadPreviewFont(const SdCardFontFamilyInfo& family) {
  dropPreviewFont();
  if (previewArena_) {
    previewBlock_ = previewArena_->reserveBlock();
    sdFontSystem.ensureLoadedForPreview(renderer, family, selectedFontSize(), previewArena_.get());
    if (sdFontSystem.resolveFontId(family, selectedFontSize()) != 0) return;
    LOG_ERR("FPRV", "%s did not load into the lent buffer (%u of %u bytes used); trying the heap", family.name.c_str(),
            static_cast<unsigned>(previewArena_->used()), static_cast<unsigned>(previewArena_->capacity()));
    dropPreviewFont();
  }
  sdFontSystem.ensureLoadedForPreview(renderer, family, selectedFontSize());
}

void FontSelectionActivity::dropPreviewFont() {
  sdFontSystem.unload(renderer);
  // Only after the unload: the font's arrays live in this block (SdCardFont::useArena).
  if (previewArena_ && previewBlock_.valid()) previewArena_->release(previewBlock_);
}

const char* FontSelectionActivity::headerTitle() const { return tr(STR_FONT_FAMILY); }

uint8_t FontSelectionActivity::selectedFontSize() const { return SETTINGS.fontPointSize; }

int FontSelectionActivity::previewOptionIndex(const int index) const {
  if (!overrideSetting) return index;
  if (index == 0) return static_cast<int>(fontFamilyDynamicGetter(nullptr));
  return index - 1;
}

void FontSelectionActivity::updatePreviewFont(const int index) {
  if (!isRowSelectable(index)) return;

  RenderLock lock(*this);
  updatePreviewFontLocked(index);
}

// One family at a time, and only while its preview is made: the list of them all took what the heap had to spare.
bool FontSelectionActivity::readPreviewFamily(const uint16_t index, SdCardFontFamilyInfo& family) {
  const SdCardFontRegistry& registry = sdFontSystem.registry();
  return !registry.outline(index) && registry.readFamily(index, family);
}

bool FontSelectionActivity::previewKey(FontPreviewCache::Key& key) const {
  if (previewFamily.empty() || previewW <= 0 || previewH <= 0) return false;
  key.familyName = previewFamily.c_str();
  key.sourceSize = previewSourceBytes;
  key.width = static_cast<uint16_t>(previewW);
  key.height = static_cast<uint16_t>(previewH);
  key.pointSize = previewPointSize;
  key.language = static_cast<uint8_t>(I18N.getLanguage());
  return true;
}

int FontSelectionActivity::prepareSdPreview(const SdCardFontFamilyInfo& family) {
  const uint8_t targetPt = SdCardFontSystem::sizeListOf(family).snap(selectedFontSize());
  const SdCardFontFileInfo* file = family.pickClosestSize(targetPt);
  if (!file) {
    previewFamily.clear();
    return 0;
  }

  previewFamily = family.name;
  // The size DRAWN, not the size of the file: a family lacking the selected size renders its
  // closest face scaled (SdCardFontManager::ensureSizeAlias), so 22 pt and 24 pt from the same
  // 18 pt file are different pictures and must not share a cache entry.
  previewPointSize = targetPt;
  previewSourceBytes = file->fileBytes;

  FontPreviewCache::Key key;
  stripLookedFor = previewKey(key);
  if (stripLookedFor && FontPreviewCache::available(key)) {
    // The pixels are on the card, so nothing has to be resident to draw them.
    // Dropping the font here is what keeps browsing flat on the heap.
    dropPreviewFont();
    previewFromCache = true;
    return 0;
  }

  // Preview-only: never let browsing the list rewrite the flash font partition.
  // The reader's own ensureLoaded() caches whatever the user actually picks
  // when the book opens.
  loadPreviewFont(family);
  const int fontId = sdFontSystem.resolveFontId(family, selectedFontSize());
  if (fontId != 0) prewarmPreviewGlyphs(fontId);
  previewNeedsStore = fontId != 0;
  return fontId;
}

// Without this the preview render thrashes: an SD font keeps only 8 overflow
// glyph slots, the sample sentence needs about twice that, and layout walks the
// text several times -- so every glyph is evicted and re-read from SD on each
// pass, at ~12 ms a go. Measured on device: >1280 misses and 15+ seconds for one
// preview. FontCacheManager.h states the rule outright ("prewarm every font it
// uses, or the render thrashes the glyph cache"); this screen was simply never
// following it.
//
// Only the regular weight is warmed. A style costs a glyph arena plus its own
// kern/ligature tables, and warming two left 1,624 bytes of free heap at the
// low-water mark on an X3 with six SD families.
void FontSelectionActivity::prewarmPreviewGlyphs(const int fontId) const {
  auto* fontCache = renderer.getFontCacheManager();
  if (!fontCache) return;
  // prewarmCache() appends without clearing, so previewing font after font would
  // otherwise pile up a page slot per font.
  fontCache->clearCache();
  fontCache->prewarmCache(fontId, tr(STR_FONT_PREVIEW_SAMPLE), PREVIEW_STYLE_MASK);
}

void FontSelectionActivity::updatePreviewFontLocked(const int index) {
  const int optionIndex = previewOptionIndex(index);
  const uint32_t freeBefore = heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  const uint32_t largestBefore = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  previewFromCache = false;
  previewNeedsStore = false;
  int previewFontId = 0;
  if (optionIndex < CrossPointSettings::BUILTIN_FONT_COUNT) {
    previewFamily.clear();
    dropPreviewFont();
    previewFontId =
        CrossPointSettings::getBuiltinReaderFontIdForPoints(static_cast<uint8_t>(optionIndex), selectedFontSize());
  } else {
    SdCardFontFamilyInfo family;
    if (readPreviewFamily(static_cast<uint16_t>(optionIndex - CrossPointSettings::BUILTIN_FONT_COUNT), family)) {
      previewFontId = prepareSdPreview(family);
    } else {
      previewFamily.clear();
    }
  }
  // Also the fallback when the strip is blitted: FONT_TITLE must never name a
  // font that is not loaded, even though nothing draws with it in that case.
  if (previewFontId == 0) {
    previewFontId =
        CrossPointSettings::getBuiltinReaderFontIdForPoints(CrossPointSettings::NOTOSANS, selectedFontSize());
  }
  uiTarget.setFont(fui::GfxRendererTarget::FONT_TITLE, previewFontId);

  LOG_DBG("FPRV", "font=%d free=%lu->%lu largest=%lu->%lu", index, static_cast<unsigned long>(freeBefore),
          static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
          static_cast<unsigned long>(largestBefore),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
}

// The note that fonts are left out stands below the last one, where no selection goes: without this, stepping down
// ended a row above it and went on to the first font.
void FontSelectionActivity::showNoteWithLastFont(const int index) {
  if (fontsLeftOut && index == fontCount - 1) showRowBelow(fontCount);
}

void FontSelectionActivity::onSelectionChanged(const int index) {
  if (scanningPreviews()) {
    // The list is in use: no warm-up takes the screen from it now. Previews are made as the cursor comes to them.
    warmupScanned = true;
    previewsMissing.reset();
    previewsScanned = 0;
    warmupCount = 0;
  }
  updatePreviewFont(index);
  if (fontsLeftOut) {
    RenderLock lock(*this);
    showNoteWithLastFont(index);
  }
  // Also where the render moved the selection with a page: the preview it drew is the row's before.
  requestUpdate();
}

void FontSelectionActivity::afterUiRender() {
  handlePreviewStrip();
  if (warmupActive) drawWarmupNotice();
  drawPreviewFrame();
  listDrawn = previewW > 0 && previewH > 0;
}

// Drawn after the strip is captured or blitted, so it is chrome rather than
// cached pixels: the frame then costs nothing in the cache and stays correct if
// the theme changes under an already-stored strip.
void FontSelectionActivity::drawPreviewFrame() const {
  if (previewW <= 0 || previewH <= 0) return;
  renderer.drawRect(previewX, previewY, previewW, previewH, 1, true);
}

// The warm-up has to render each family into the preview rectangle to capture a
// strip of it, but showing those renders made the preview cycle through fonts
// unrelated to the cursor. The capture has already happened by the time this
// runs, so the rectangle can be painted over with the progress message -- which
// is where the eye already is, and it keeps the footer free for the Back hint.
void FontSelectionActivity::drawWarmupNotice() const {
  if (previewW <= 0 || previewH <= 0) return;
  renderer.fillRect(previewX, previewY, previewW, previewH, false);

  char buf[64];
  // warmupDone counts completed items, so it is 0 on the frame before the first
  // load; show that frame as "1 of N" rather than "0 of N".
  const unsigned shown = warmupDone < 1 ? 1u : warmupDone;
  snprintf(buf, sizeof(buf), tr(STR_CREATING_FONT_PREVIEWS), shown, warmupCount);
  const int textHeight = renderer.getTextHeight(UI_12_FONT_ID);
  renderer.drawCenteredText(UI_12_FONT_ID, previewY + (previewH - textHeight) / 2, buf);
}

void FontSelectionActivity::handlePreviewStrip() {
  FontPreviewCache::Key key;
  if (!previewKey(key)) return;  // a built-in font, or the rectangle is not known yet

  if (previewFromCache) {
    if (FontPreviewCache::restore(renderer, key, previewX, previewY)) return;
    // The entry stopped matching between the probe and the blit -- the card was
    // pulled, or the font was replaced underneath us. Load the font and render
    // properly next pass rather than leaving a half-painted strip.
    LOG_DBG("FPRV", "Cached strip for %s unusable; re-rendering", key.familyName);
    previewFromCache = false;
    updatePreviewFontLocked(nav.selected);
    requestUpdate();
    return;
  }

  if (previewNeedsStore) {
    previewNeedsStore = false;
    // The chosen font is loaded before the first layout gives the rectangle, so its strip may be on the card already.
    // Writing it anew at each opening held the list back for 1.8 to 3.1 s on the X3 (2026-12-30).
    if (stripLookedFor || !FontPreviewCache::available(key)) {
      FontPreviewCache::store(renderer, key, previewX, previewY);
    }
  }
}

bool FontSelectionActivity::scanForMissingPreviews() {
  // By family and not by row: the override variant lists the inherited font twice.
  const uint16_t families = sdFontSystem.registry().nameCount();
  if (!previewsMissing) {
    previewsMissing = makeUniqueNoThrow<uint8_t[]>(families / 8 + 1);
    if (!previewsMissing) {
      // The previews are then made one by one, as the cursor comes to them.
      LOG_ERR("FPRV", "OOM: %u bytes to note the missing previews", families / 8 + 1);
      return true;
    }
  }
  const uint32_t started = millis();
  SdCardFontFamilyInfo family;
  while (previewsScanned < families) {
    if (millis() - started >= SCAN_SLICE_MS) return false;
    if (readPreviewFamily(previewsScanned, family)) notePreview(previewsScanned, family);
    ++previewsScanned;
  }
  LOG_DBG("FPRV", "%u of %d fonts need a preview", warmupCount, fontCount);
  return true;
}

void FontSelectionActivity::notePreview(const uint16_t index, const SdCardFontFamilyInfo& family) {
  // Per family: each draws the selected size snapped to its own list, and that is the size
  // prepareSdPreview() keys the preview on.
  const uint8_t targetPt = SdCardFontSystem::sizeListOf(family).snap(selectedFontSize());
  const SdCardFontFileInfo* file = family.pickClosestSize(targetPt);
  if (!file) return;

  FontPreviewCache::Key key;
  key.familyName = family.name.c_str();
  key.sourceSize = file->fileBytes;
  key.width = static_cast<uint16_t>(previewW);
  key.height = static_cast<uint16_t>(previewH);
  // The size DRAWN, as prepareSdPreview() stores it. Keyed on the file's size, a family drawn
  // scaled (22 pt from an 18 pt file) was never found, and every visit ran the warm-up again.
  key.pointSize = targetPt;
  key.language = static_cast<uint8_t>(I18N.getLanguage());
  if (FontPreviewCache::available(key)) return;
  previewsMissing[index / 8] |= static_cast<uint8_t>(1u << (index % 8));
  ++warmupCount;
}

// Leaving the warm-up has to be atomic against the render task. Clearing
// warmupActive and then calling updatePreviewFont() -- which only takes the lock
// once it is already inside -- left a window where a render pass saw
// warmupActive == false while FONT_TITLE still pointed at the last warmed font.
// That pass skipped the progress notice and painted the wrong font's sample for
// one frame before the correct one arrived.
void FontSelectionActivity::finishWarmup() {
  {
    RenderLock lock(*this);
    finishWarmupLocked();
  }
  requestUpdate();
}

void FontSelectionActivity::finishWarmupLocked() {
  const int selected = nav.selected;
  warmupActive = false;
  previewsMissing.reset();
  previewsScanned = warmupNext = 0;
  warmupCount = warmupDone = 0;
  if (isRowSelectable(selected)) updatePreviewFontLocked(selected);
}

void FontSelectionActivity::advanceWarmup() {
  // The strip for the row in hand has not reached the framebuffer yet; a render
  // has to happen between two items or the first one is never captured.
  if (previewNeedsStore) return;

  while (warmupNext < previewsScanned && (previewsMissing[warmupNext / 8] & (1u << (warmupNext % 8))) == 0) {
    ++warmupNext;
  }
  if (warmupNext == previewsScanned) {
    finishWarmup();  // back to whatever the cursor is on
    return;
  }

  // From the drop to the next load in one step for the render task: a frame asked for before this one may still be
  // drawing the sample in the family in hand. It read the font's freed memory and restarted the X3 (2026-12-30).
  RenderLock lock(*this);
  // Drop the family in hand BEFORE measuring. The next load unloads it anyway,
  // so the heap it occupies is not pressure on that load -- measuring while it
  // was still resident read the font's own footprint as exhaustion and stopped
  // the warm-up after one family (largest 22516 -> 8692, then "below floor").
  // With nothing resident this reads ~22.5 KB on an X3 against the ~15 KB a
  // kern-heavy family needs, so the brake only bites when something else has
  // genuinely taken the big block.
  dropPreviewFont();
  const uint32_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  // The brake only matters on the heap path: with the buffer lent, previews never touch the heap.
  if (!previewArena_ && largest < WARMUP_MIN_CONTIGUOUS) {
    LOG_ERR("FPRV", "Stopping warm-up at %u/%u: largest free block %lu below floor", warmupDone, warmupCount,
            static_cast<unsigned long>(largest));
    finishWarmupLocked();
  } else {
    ++warmupDone;
    // The override variant lists the inherited font as row 0, before the options.
    updatePreviewFontLocked(CrossPointSettings::BUILTIN_FONT_COUNT + warmupNext++ + (overrideSetting ? 1 : 0));
  }
  requestUpdate();
}

bool FontSelectionActivity::handleCustomInput() {
  // Deferred to loop() rather than done in afterUiRender(), which runs before
  // displayBuffer(): the scan costs an open per family, and doing it there held
  // the list off the screen for as long as it took. In slices, with the list
  // taking presses between them: FAT looks for each strip among all of them, and
  // 250 families with their strips made took the X3 10.5 s (2026-12-30).
  if (scanningPreviews()) {
    if (!scanForMissingPreviews()) return false;
    warmupScanned = true;
    warmupActive = warmupCount > 0;
    if (warmupActive) {
      requestUpdate();  // repaint with the progress line before the first load
      return true;
    }
  }

  if (!warmupActive) return false;
  // Back abandons the warm-up; the remaining families then build lazily, one per cursor move,
  // exactly as they would without it. Read as an event like every other press on this list: a
  // Back read here by level would reach the list afterwards as an event and close the screen.
  // Other presses are dropped while the warm-up owns the screen.
  ButtonEventManager::ButtonEvent event;
  while (buttonEvents.consumeEvent(event)) {
    if (event.button == MappedInputManager::Button::Back) {
      LOG_DBG("FPRV", "Warm-up cancelled after %u of %u", warmupDone, warmupCount);
      finishWarmup();
      return true;
    }
  }
  advanceWarmup();
  return true;  // the warm-up owns the screen until it finishes
}

void FontSelectionActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (!isRowSelectable(index)) return;
  nav.selected = index;
  if (overrideSetting) {
    overrideSetting->setEnumSelectedIndex(static_cast<uint16_t>(index));
  } else {
    fontFamilyDynamicSetter(nullptr, static_cast<uint16_t>(index));
  }
  finish();
}

// cppcheck-suppress constParameterCallback ; the signature is fui::ListProps::rowProvider's
void FontSelectionActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  const auto* self = static_cast<const FontSelectionActivity*>(ctx);
  if (index >= self->fontCount) {
    char text[96];
    snprintf(text, sizeof(text), tr(STR_FONTS_LEFT_OUT),
             static_cast<unsigned>(sdFontSystem.registry().nameCount() + CrossPointSettings::BUILTIN_FONT_COUNT));
    self->rowLabel = text;
    item.enabled = false;
  } else {
    self->rowLabel =
        self->overrideSetting ? self->overrideSetting->getEnumOptionLabel(index) : fontFamilyOptionLabel(index);
    if (index == self->chosenRow) item.value = tr(STR_SELECTED);
  }
  item.label = self->rowLabel.c_str();
  item.actionValue = static_cast<int16_t>(index);
}

void FontSelectionActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);

  // The preview rectangle is only knowable here, and afterUiRender() needs it
  // to blit or capture the strip.
  const fui::Rect bodyRect = screen.body();
  const auto previewHeight = static_cast<int16_t>(bodyRect.height * 30 / 100);
  previewX = bodyRect.x;
  previewY = bodyRect.y;
  previewW = bodyRect.width;
  previewH = previewHeight;

  if (previewFromCache) {
    // afterUiRender() blits the strip over this space. Drawing sample text here
    // would only be overwritten, and its font is deliberately not loaded.
    screen.spacer(previewHeight);
  } else {
    fui::TextAreaProps preview;
    preview.text = tr(STR_FONT_PREVIEW_SAMPLE);
    preview.style = screen.theme().titleText;
    preview.style.font = fui::GfxRendererTarget::FONT_TITLE;
    // Regular weight, deliberately, whatever the theme's title style says: each
    // warmed style costs its own glyph arena AND its own kern/ligature tables
    // (Merriweather loaded kernL=841/kernR=870 twice when both were warmed).
    // Fixing the weight also makes PREVIEW_STYLE_MASK a constant, so the first
    // font no longer has to warm both to be safe.
    preview.style.bold = false;
    preview.showCaret = false;
    screen.textArea(preview, previewHeight);
  }
  screen.spacer(static_cast<int16_t>(UITheme::getInstance().getMetrics().verticalSpacing));

  auto props = listProps(screen);
  props.rowProvider = &FontSelectionActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  addList(screen, props);
}
