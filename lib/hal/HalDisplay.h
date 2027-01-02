#pragma once
#include <Arduino.h>
#include <BoardConfig.h>  // FREEINK_DRIVER_LGFX_EPD, FREEINK_DEVICE_PICCO
#include <EInkDisplay.h>
#include <GrayLevelPlan.h>
#include <StandingLend.h>

#include <atomic>

class HalDisplay {
 public:
  // Constructor with pin configuration
  HalDisplay();

  // Destructor
  ~HalDisplay();

  // Refresh modes
  enum RefreshMode {
    FULL_REFRESH,  // Full refresh with complete waveform
    HALF_REFRESH,  // Half refresh (1720ms) - balanced quality and speed
    FAST_REFRESH   // Fast refresh using custom LUT
  };

  // Initialize the display hardware and driver.
  // When seamless=true, skip the on-wake resync so existing panel content is preserved
  // (used by Quick Resume to bring back the last reader page without a boot screen).
  void begin(bool seamless = false);

  // Starts the panel on the other core and returns; begin() then waits for what is left of it. For setup(), ahead of
  // the card's mount and the settings: 200-350 ms of resets and busy waits that need neither. Does nothing where the
  // panel cannot start beside the card (HalCapabilities::panelStartsBesideCard()).
  //
  // Only once the boot is sure to go on to begin(): one of the Picco's panels paints itself white as it starts, and
  // others raise their supplies, so a press that the wake gate refuses must not get here.
  void startBesideCard();

  // Display dimensions
  static constexpr uint16_t DISPLAY_WIDTH = EInkDisplay::DISPLAY_WIDTH;
  static constexpr uint16_t DISPLAY_HEIGHT = EInkDisplay::DISPLAY_HEIGHT;
  static constexpr uint16_t DISPLAY_WIDTH_BYTES = DISPLAY_WIDTH / 8;
  static constexpr uint32_t BUFFER_SIZE = DISPLAY_WIDTH_BYTES * DISPLAY_HEIGHT;

  // Frame buffer operations
  void clearScreen(uint8_t color = 0xFF) const;
  void drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 bool fromProgmem = false) const;
  void drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            bool fromProgmem = false) const;

  void displayBuffer(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);
  void refreshDisplay(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);
  void displayWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool turnOffScreen = false);

  // Non-blocking display split — see EInkDisplay.h for full contract.
  // triggerDisplay() sends pixels + triggers waveform, swaps buffers, returns.
  // completeDisplay() sleeps (via FreeRTOS semaphore) until BUSY deasserts,
  // then does post-waveform SPI work. Both must be called from the render task.
  void triggerDisplay(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);
  void completeDisplay();
  // X4 async refresh split: triggerDisplayAsync() returns while the waveform
  // runs (BUSY ISR armed); finishDisplayAsync() sleeps until it completes and
  // clears the refresh bookkeeping. Between the calls the caller may do
  // CPU/RAM-only work — no display or SPI-bus access, same task as trigger.
  // On X3 the trigger falls back to triggerDisplay() and finish is a no-op.
  void triggerDisplayAsync(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);

  // Whether triggerDisplayAsync() actually returns while the waveform runs on
  // this panel, rather than falling back to a blocking refresh. False on drivers
  // that cannot overlap (PanelDriver's default, e.g. LgfxEpd and Paper Mono) and
  // while an inversion is pending. Callers that spend the gap on real work --
  // the reader's inline AA -- must ask this rather than infer it from the board,
  // or they pay the plane/gray/restore cost with no overlap to hide it in.
  bool supportsAsyncRefresh() const;
  // Whether this panel's driver can return while its waveform runs at all: supportsAsyncRefresh() less Dark Mode's
  // inversion, which turns that off for as long as it lasts. For what a screen offers on this panel (a setting that
  // pays only with an overlapping refresh), which must not come and go with Dark Mode. False before begin().
  bool panelRefreshesAsync() const;
  // The gray pass of a two-pass page stays the deferred one on this panel although its refresh can overlap work.
  // A driver that starts to defer moves its panel to the inline pass by that alone (usesDeferredAa() asks
  // supportsAsyncRefresh()), which waits AA_SETTLE_MS for a press before its gray and holds the render lock to its
  // end: the T5S3 lost a ghosting fix that way (docs/lilygo-t5s3-display-stack.md, section 7). Named here:
  //  - the Picco's SE0400 (SSD2677), whose driver defers a refresh (freeink-sdk, Ssd2677Driver::displayStart). With
  //    that driver its two-pass pages took the deferred pass on the device, none the inline one (2026-11-17); it
  //    has not been run inline.
  //  - the Murphy's UC8253, whose driver defers as well (Uc8253MurphyDriver::displayStart). With that driver its
  //    two-pass pages took the deferred pass on the device, none the inline one (2026-11-17); it has not been run
  //    inline.
  //  - the EEGO A4's UC8279C, whose driver defers a B/W refresh (Uc8279cA4Driver::displayStart) since 2026-12-12. Its
  //    text pages go out in one refresh, and a two-pass page has only ever run the deferred pass.
  // By the SDK's controller identity, so a Picco with an SSD1677 panel keeps the inline pass it has. The X3's UC8253
  // answers true as well, which changes nothing there: it defers for asyncRefreshHoldsFrameBuffer().
  bool keepsDeferredGrayPass() const;
  void finishDisplayAsync();
  bool isRefreshPending() const;
  // The pending refresh's waveform still runs (the panel's BUSY line); its finish is still owed after it ends.
  bool refreshBusy();
  // Diagnostics: effective refresh mode of the last refresh (after any downgrade).
  RefreshMode getLastRefreshMode() const;
  // Frames shipped to the panel since boot, every refresh path counted. Unchanged between two reads: nothing has been
  // drawn on the panel in between.
  uint32_t framesShipped() const;
  // Measured duration of the last FAST refresh, 0 if none has run yet. See lastFastRefreshMs.
  uint16_t getLastFastRefreshMs() const { return lastFastRefreshMs; }
  // Seed the measurement from persisted storage so the first decision after a boot is as good as
  // the last one before it, rather than being made blind.
  void seedLastFastRefreshMs(uint16_t ms) {
    if (lastFastRefreshMs == 0) lastFastRefreshMs = ms;
  }
  // Diagnostics: last X4 displayMode byte (0x0C fast / 0x1C OTP-flash / 0xD4 half / 0x34 full).
  uint8_t getLastDisplayModeByte() const;

  // The sync request GfxRenderer::requestPanelSync() sends: on the X3 the next B/W refresh, displayBuffer(),
  // refreshDisplay() or a reader's page (triggerDisplay(), triggerDisplayAsync(), displayOnePassFrame()), runs the full
  // sync with `settlePasses` `_normal` passes instead of its plain mode, and consumes the request. An absolute gray
  // picture drops it: it scrubs the panel to white itself. No-op on other panels, and for 0 passes.
  void requestResync(uint8_t settlePasses = 0);
  // The Thorough full refresh setting: on the X3 every HALF through displayBuffer() / refreshDisplay() runs the full
  // sync and one pass, not the plain `_half` (HalfSettlePlan::halfSettlePasses). No effect on other panels.
  void setThoroughHalfRefresh(bool enabled) { thoroughHalfRefresh.store(enabled, std::memory_order_relaxed); }

  // Dark mode: the panel shows every frame inverted, white on black. The frame buffers keep their
  // colours and nothing draws differently; the SDK inverts each frame on its way to the panel and
  // back (FreeInkDisplay::setInverted), and promotes the first FAST after a change to HALF. Inverted
  // frames go out B/W, and the gray planes are not inverted with them. Two kinds of panel show grays
  // all the same: one whose driver mirrors the greys of its single push (invertsGrayFrame(): the
  // LilyGo T5S3), and one whose gray waveform is good over an inverted page
  // (graysPicturesWhileInverted()). Pictures keep their own polarity by drawing inverted
  // (GfxRenderer::keepsImagePolarity).
  void setInverted(bool inverted);
  bool isInverted() const;
  bool invertsGrayFrame() const;
  // Output is inverted and the panel lays a gray pass over such a page: copyGrayscale*Buffers() and the gray refresh,
  // as in normal polarity. The pass is for pictures alone. Drawn inverted, a picture is on the glass as in normal
  // polarity, so the planes that gray it there gray it here, and every pixel they leave out rests. A glyph's edge is
  // white on the glass already, where the pass has nothing to lighten. Always false in normal polarity, where the gray
  // pass asks nothing of this.
  bool graysPicturesWhileInverted() const;
  // Whether a page with a picture or a large gray area should go out with FULL_REFRESH: without it the page before
  // shows through such areas, and the FULL is short (the LilyGo T5S3 on SQUID).
  bool picturesWantFullRefresh() const;

  // Power management
  // Powers the panel's analog circuits down between frames (HalCapabilities::powersPanelOffWhenIdle),
  // after any refresh still going onto the panel. RAM and the previous frame stay. Loop task, with
  // the render lock held and no render pass in flight.
  void powerOffPanelBetweenFrames();
  // The chip must not be halted: a refresh is pending, or the panel is one the chip scans itself (the T5S3's SQUID) and
  // is not known to be off. powerOffPanelBetweenFrames() ends the second, but not while the panel rests after a
  // refresh (about 0.5 s): ask again on a later pass then.
  bool panelNeedsChip() const;
  // Powers the panel down once its last refresh is old enough (HalCapabilities::panelRestsPoweredOff); the driver
  // counts, and does nothing until then. Same caller as powerOffPanelBetweenFrames().
  void restPanel();
  // The panel measures its own VCOM voltage (the EEGO A4): true until enough readings are stored, and one reading,
  // which takes about 9 s and lightens what is on screen, so call it just before the screen is redrawn.
  bool wantsVcomReading() const;
  void refreshVcom();
  void deepSleep();
  // A page turn's refresh is coming: start the panel's power-on now, so it runs while the page is drawn (the sunlight
  // fading fix powers the panel down after every refresh). Nothing when the rails are up, nor while a refresh is still
  // pending: the call returns without waiting for it.
  void beginPanelPowerOn();

  // Access to frame buffer
  uint8_t* getFrameBuffer() const;

  // Copy the just-displayed frame back into the write framebuffer. The display
  // path ends with a buffer swap, so the write buffer otherwise holds the frame
  // from two refreshes ago — partial repaints that patch a few regions and
  // re-display must call this first. No-op in single-buffer mode.
  void syncWriteBufferFromActive() const;
  // The next draw is an overlay on what the panel shows: put that frame in the write buffer and return true, where the
  // display knows it. Where it does not (the secondary lent or released, or back from a lend or a realloc nobody
  // vouched for, until the next full push) it changes nothing and returns false: the caller redraws its frame, or draws
  // over the write buffer as it stands knowing that. Touches no panel RAM. See FreeInkDisplay::restoreDisplayedFrame.
  bool restoreDisplayedFrame() const;

  // Release both frame buffers back to the heap (~52KB on X3, ~48KB on X4 each,
  // so ~104KB / ~96KB total). Call only after the final displayBuffer(); the
  // e-ink controller retains the image in its own RAM. No display operations
  // may be performed after this. The device must reboot before display resumes.
  void releaseBuffers();

  // Release only the secondary (previous-frame) buffer to free ~52 KB of heap
  // temporarily — e.g. during chapter compilation. BW rendering continues;
  // on X4 fast differential degrades to half/full until restored; on X3
  // fast differential is unaffected. Grayscale AA is unavailable until restored.
  // Returns true if the buffer was freed (false if already released).
  bool releaseSecondaryBuffer();

  // Restore the secondary buffer freed by releaseSecondaryBuffer().
  // Must be called before any grayscale AA pass or (on X4) fast differential.
  // Returns true on success, false on OOM.
  bool reallocSecondaryBuffer();

  // While true, reallocSecondaryBuffer() refuses, as when the heap has no block for it: what the released buffer left
  // is in use for longer than one screen (the network test port's Wi-Fi on a C3, src/NetworkTestPort.h). A screen that
  // ends its own single-buffer spell with setSingleBufferFastDiff(false) then changes nothing.
  void setSecondaryStaysReleased(const bool stays) { secondaryStaysReleased_ = stays; }
  bool secondaryStaysReleased() const { return secondaryStaysReleased_; }

  // Returns true when the secondary (previous-frame) buffer is allocated.
  bool hasSecondaryBuffer() const;
  // The display itself still holds its previous frame, which a PSRAM arena lend leaves in place
  // even though hasSecondaryBuffer() is false. For code that wants that frame, not the lend state.
  bool keepsPreviousFrame() const;
  // That buffer holds the frame on the glass, so a RED seed taken from it now (syncRedRamFromFrameBuffer) is the frame
  // on screen. False once a lend has come back: the return seeds it from the write buffer. See
  // FreeInkDisplay::secondaryHoldsFrameOnScreen.
  bool secondaryHoldsFrameOnScreen() const;
  // The frame the panel shows, as the renderer drew it, in either polarity (Dark Mode included), or nullptr when no
  // buffer holds it. Read-only: the refresh debt weighs the next FAST against it (RefreshPolicy.h). See
  // FreeInkDisplay::displayedFrame.
  const uint8_t* displayedFrame() const;

  // Borrow/return variant of release/realloc: the display drops to the same
  // single-buffer mode, but the block stays owned by the display and is lent to
  // the caller as scratch — it never enters the heap, so nothing can allocate
  // inside it and returnSecondaryBuffer() cannot fail. See FreeInkDisplay.
  //
  // Where HalCapabilities::keepsSecondaryBuffer() says so, the region is a block of PSRAM instead and the
  // display stays double-buffered, but callers see the same contract: one borrower at a time, a
  // second borrow gets nullptr, and hasSecondaryBuffer() is false until the region comes back.
  // Everything a borrower does around the call for the framebuffer's sake (seeding RED,
  // single-buffer fast diff) is harmless there, so callers need not ask.
  uint8_t* borrowSecondaryBuffer(size_t* size);
  bool returnSecondaryBuffer();
  // The lend that says what the host keeps (FreeInkDisplay::lendScratch): LendKeeps::DisplayedFrame for a frame that
  // stays on the glass, WriteBuffer for a frame being drawn. The facade keeps the previous-frame plane current itself,
  // so the caller seeds nothing. The PSRAM arena where the display keeps its secondary, as borrowSecondaryBuffer().
  // DisplayedFrame can move the framebuffer: getFrameBuffer() changes.
  using LendKeeps = EInkDisplay::LendKeeps;
  using WriteBufferHolds = EInkDisplay::WriteBufferHolds;
  uint8_t* lendScratch(LendKeeps keeps, size_t* size);
  // Ends it; WriteBufferHolds::DisplayedFrame is the caller's word that nothing was drawn since the lend or its last
  // push, which development builds check (FREEINK_CHECK_LEND_STATEMENTS). See FreeInkDisplay::endScratchLend.
  bool endScratchLend(WriteBufferHolds holds);
  // The lend is that PSRAM block (the arena could be had): it leaves both frames where they are and waits for no
  // refresh, so a caller may borrow and work while a refresh it started still paints.
  bool lendsPsramArena() const;
  // borrowSecondaryBuffer() right after starting a refresh. Where lendsDuringRefresh(), the block lent is the frame
  // not being painted, so nothing waits for the waveform, and the caller owes finishDisplayAsync() before it next
  // draws. Elsewhere it is borrowSecondaryBuffer(). See FreeInkDisplay::borrowSecondaryBufferDuringRefresh.
  uint8_t* borrowSecondaryBufferDuringRefresh(size_t* size);
  // The framebuffer lend (the C3s): a pending refresh's finish reads only the frame it paints, if anything, so the lend
  // takes the other one without waiting (FreeInkDisplay::borrowSecondaryBufferDuringRefresh, every panel since SDK
  // a0e2025). Not the PSRAM arena boards, whose lend never waits (lendsPsramArena). How the reader's Indexing popups
  // use either: IndexingPopupGate.h.
  bool lendsDuringRefresh() const;

  // A standing lend (StandingLend.h): the framebuffer lend above, held until something needs the block, by a holder
  // that keeps its own heap in it (the C3's Bluetooth LE radio while reading). The holder's callback, `reclaim`, gives
  // it back when asked. borrowSecondaryBuffer() does not ask: it gets nullptr while the lend stands, as with any lend,
  // so what can do without the block (the look-ahead page, a render's scratch) leaves the holder alone. What cannot
  // asks first with reclaimSecondaryBuffer(): releaseSecondaryBuffer() and reallocSecondaryBuffer() do it themselves,
  // and the reader does before a build. returnSecondaryBuffer() never ends a standing lend: the block is the holder's
  // heap until its callback says otherwise. nullptr where the display keeps its secondary
  // (HalCapabilities::keepsSecondaryBuffer()): those boards have PSRAM for such a heap, and their lend is the arena.
  // What the holder does around the lend for the frame's sake is a borrower's: sync the write buffer first.
  uint8_t* lendSecondaryBufferStanding(size_t* size, StandingLend::Reclaim reclaim);
  // The holder's own return, from its callback or when it stops on its own. False when no standing lend was out.
  bool endStandingLend();
  bool standingLendHeld() const;
  // Asks a standing lend's holder for the block. True when none stands afterwards; false when the holder kept it.
  bool reclaimSecondaryBuffer();

  // Allow fast differential refresh to continue (X4) after the secondary buffer
  // is released, diffing against the controller's retained RED-RAM baseline
  // instead of downgrading to half/full. See EInkDisplay::setSingleBufferFastDiff
  // for the contract the caller must uphold.
  void setSingleBufferFastDiff(bool enabled);

  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void syncRedRamFromFrameBuffer();
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);
  void cleanupGrayscaleWithPreviousBuffer();

  void displayGrayBuffer(bool turnOffScreen = false);
  // displayGrayBuffer() with its waveform left pending, where the panel splits the pass (the X3's overlay gray): poll
  // refreshBusy() or wait with waitRefreshOffBus(); cleanupGrayscaleBuffers(), as any display call, finishes it.
  // Meanwhile the write buffer may be drawn into and the card read. True when it is pending; false when the whole pass
  // ran, as displayGrayBuffer() runs it.
  bool displayGrayBufferAsync(bool turnOffScreen = false);

  // Ported from crosspoint-reader PR #3469 ("fix: vertical banding on X3
  // grayscale images", Bryan O'Sullivan / @bos). The diagnosis, the plane
  // encoding and the measurements are his: on a UC8279 X3 the checkerboard
  // column banding drops from 3.5-4.7% of the black-to-white range to 0.9%, and
  // the 8-gate-line period disappears. He also established that reshaping or
  // lengthening the nudge does not help -- only the long waveform does.
  //
  // The implementation differs. He added a supportsAbsoluteGrayPlanes() bool and
  // threaded a factoryMode flag through; our SDK already carries the generalized
  // GrayscaleMode / GrayscaleEncoding contract (Free-Ink/freeink-sdk#94 and #95,
  // also his, already merged into our submodule), so this selects
  // GrayscaleMode::Absolute instead.
  //
  // True when the panel accepts ABSOLUTE grayscale planes: planes that carry
  // every pixel, background included, instead of a differential mask layered
  // over the B/W base. The two encodings are not interchangeable — see
  // GfxRenderer::setAbsoluteGrayPlanes() for the bit patterns.
  //
  // On the X3 this selects the stock XTH4 waveform in place of the short AA
  // nudge. The nudge is what exposes the panel's 8-gate-line drive
  // nonuniformity as vertical banding on dithered grey images; the long,
  // DC-balanced XTH4 drive does not. It costs about a second per refresh
  // against the nudge's tenth, so it belongs on images, not on page turns.
  bool supportsAbsoluteGrayPlanes() const;

  // Open an absolute grayscale pass and push the framebuffer as its B/W base.
  // Returns false when the panel cannot run one, leaving the caller on the
  // ordinary differential flow — so callers need one branch, not two.
  //
  // Planes staged after this must cover the full panel height or the driver
  // abandons the pass; displayGrayBuffer() then runs the absolute waveform and
  // asks the controller for a clean B/W refresh next.
  bool beginAbsoluteGrayPass(RefreshMode fallback = HALF_REFRESH, bool turnOffScreen = false);

  // True when the panel can show a B/W base and its grayscale planes as ONE
  // waveform. Where it can, the two-push flow (base, then a grey overlay) is
  // not merely slower but wrong: a self-normalizing grey column expects the
  // pixel it drives not to have been driven already.
  bool supportsGrayFrame() const;
  // One-pass text: whether this panel can do it, and the switch for it. While it is on, supportsGrayFrame()
  // answers yes and copyGrayscale*Buffers() stage planes instead of uploading them, so hold it only around
  // a page that goes out through a gray frame: see ReaderUtils::OnePassTextScope.
  bool supportsOnePassText() const;
  void setOnePassText(bool on);
  // True while a book page is rendered and shown: panels with a reading waveform (the Picco's) use it. It does
  // not switch one-pass text on. See ReaderUtils::ReaderRefreshScope.
  void setReaderRefresh(bool reading);
  // Every gray level in the gray passes drawn over a black and white frame. The EEGO A4's panel otherwise draws the
  // dark one black, which suits text and costs a picture a tone. No-op elsewhere. Held by OverlayFullToneScope.
  void setOverlayFullTone(bool fullTone);
  // One-pass text with no memory beyond the two frame buffers (the X3, and the X4 family with an SSD1677): see
  // FreeInkDisplay::beginOnePassMask(). The mask is the buffer that held the frame on screen; null sends the
  // caller down its two-pass path.
  bool composesOnePassText() const;
  uint8_t* beginOnePassMask();
  void displayOnePassFrame(RefreshMode refreshMode, bool turnOffScreen);
  // Development builds only (the serial test API's LAB command): both planes and an external LUT as given.
  bool displayLabFrame(const uint8_t* bw, const uint8_t* red, const uint8_t* lut);
  // Register writes sent with every lab frame until cleared (FreeInkDisplay::setLabRegisters()); development builds.
  bool setLabRegisters(const uint8_t* records, size_t len);
  // A 16-level panel's calibration (FreeInkDisplay::setGray16Passes and setGray16Levels): three doses toward black and
  // three toward white in frames, the fast-turn erase, and each level's path {black dose 0..3, white dose 0..3, deep
  // 0/1}. Kept until the next call or a restart. False where the panel has no 16 levels or a path nets outside the
  // give-back's range. Development builds only (the serial test API's LAB:G16).
  bool setGray16Calibration(const uint8_t black[3], const uint8_t white[3], uint8_t erase, const uint8_t (*paths)[3]);
  // Compose the intact B/W framebuffer with the LSB/MSB planes staged by
  // copyGrayscale*Buffers() and display the result in one refresh. Falls back to
  // a plain displayBuffer() on a panel that cannot, so callers need no branch of
  // their own beyond deciding whether to stage planes at all.
  void displayGrayscaleFrame(RefreshMode refreshMode, bool turnOffScreen = false);
  // Deferred displayGrayscaleFrame(): returns while the waveform runs where the driver can, so
  // the caller can release its lock and let other work use the window. The caller owes a
  // completeDisplay() before the panel is touched again. Blocking fallback elsewhere.
  void triggerGrayscaleFrame(RefreshMode refreshMode, bool turnOffScreen = false);

  // Grey levels this panel resolves in one refresh. 4 on every dual-plane
  // controller (X3, X4, X4 Pro, M5 Paper Mono) — two selector bits per pixel is
  // the whole state space, so it is a hard ceiling, not a setting — and 16 on a
  // panel whose driver keeps a multi-bit buffer of its own (T5S3; the Picco's
  // 16-level image). Callers that can render either way branch on this;
  // everyone else keeps the plane path.
  uint8_t getGrayLevels() const;
  // Borrow the driver's composition buffer and paint 8-bit grey straight into
  // it: one byte per pixel (0x00 black, 0xFF white), `stride` bytes per row,
  // getDisplayHeight() rows, PHYSICAL panel orientation. Costs no heap — the
  // buffer is the driver's own and already allocated — and returns nullptr
  // wherever that is not on offer, which is every 4-level panel.
  //
  // The loan ends at displayGray8Canvas() or at the next ordinary refresh; a
  // caller that borrows and then abandons the frame corrupts nothing, because
  // every normal push rebuilds the buffer from the 1-bpp framebuffer.
  uint8_t* borrowGray8Canvas(uint16_t* stride);
  // Whether this build's panel driver can lend such a buffer at all: the
  // LovyanGFX EPD driver (LilyGo T5S3, PaperS3) and SQUID raw-parallel driver.
  // Known when building, so code that paints one is compiled out of every other
  // build; whether the panel resolves more than four levels is getGrayLevels()'s to say.
  static constexpr bool kMayLendGray8Canvas = (FREEINK_DRIVER_LGFX_EPD != 0) || (FREEINK_DRIVER_SQUID != 0);
  // Whether that buffer's bytes come out as the grays they stand for. SQUID's do: a byte is one of 16 levels that
  // rise evenly. The LovyanGFX driver's come out far too dark, so what is painted for it is brightened first
  // (picture_tone, ReaderGrayCanvas::antiAliasingGrays()); doing that for SQUID washes a picture out.
  static constexpr bool kGray8CanvasIsEven = FREEINK_DRIVER_SQUID != 0;
  // Quantise the borrowed canvas to the panel's native depth and show it as one
  // waveform. The driver picks a bank that can land every level, so this may
  // refresh more thoroughly (and more slowly) than `refreshMode` asked for.
  // False when nothing reached the panel (the X4 Pro without PSRAM for its
  // planes, say): the previous frame stays up, and the caller draws this one
  // another way.
  bool displayGray8Canvas(RefreshMode refreshMode, bool turnOffScreen = false);

  // A 16-level picture's owed drive, carried across deep sleep (FreeInkDisplay::exportGray16State()): what the picture
  // on the panel owes is packed into `out` (gray16StateSize() bytes, 0 where the panel owes nothing this way; returns
  // the bytes written, 0 when nothing is owed), and once handed back the next frame returns it first. False when the
  // state is not this panel's, or a picture of this boot still owes its own.
  size_t gray16StateSize() const;
  size_t exportGray16State(uint8_t* out, size_t len) const;
  bool importGray16State(const uint8_t* in, size_t len);
  // Whether this build's panel driver can owe any: the Picco's. Known when building, as kMayLendGray8Canvas.
  static constexpr bool kMayOweGray16Drive = FREEINK_DEVICE_PICCO != 0;

  // A panel without such a canvas can still show more than four levels where its driver runs a gray-level plan
  // (GrayLevelPlan.h: a B/W base, then passes of 1-bit planes the host draws). getGrayLevels() stays at what the
  // canvas offers, so callers that only know the canvas are not sent to one that is not there.
  //
  // nullptr on every panel for now: the waveforms (Free-Ink #220 on the X3; the X4 Pro and X4 to follow) are not
  // in the SDK yet. Once they are, the plan comes from the driver and the two calls below forward to it.
  const gray_levels::Plan* grayLevelPlan() const;
  // Whether this build's panel driver can answer with a plan at all. Known when building, as kMayLendGray8Canvas
  // is: code that runs a plan is compiled out of every other build (on the C3 it is ~7.7 KB of flash, most of it
  // the quantizer's soft-float setup). Turn it on with the first driver that carries a plan.
  static constexpr bool kMayRunGrayLevelPlan = false;
  // The plan's base, from `frame`. False, before any bus traffic, where the panel has no plan.
  bool displayGrayLevelBase(const uint8_t* frame, RefreshMode refreshMode);
  // Pass `pass` of the plan over the planes uploaded since the last step (copyGrayscaleLsbBuffers/MsbBuffers).
  bool displayGrayLevelPass(uint8_t pass, bool turnOffScreen = false);

  // What the panel does, from the SDK (FreeInkDisplay): ask these rather than which board this
  // is. They are what the old deviceIsX3() callers meant, and an X4 Pro can come up on any of
  // three controllers.
  //
  // A FAST refresh diffs against the previous frame the host keeps (the secondary buffer, or
  // RED seeded from it), so lending or releasing the secondary costs FAST refreshes unless RED
  // is seeded first. False where the controller keeps its own baseline: the X3 (DTM1), and an X4
  // whose RAM ping-pong reads on, which keeps RED at the frame on the glass itself (shown on the
  // camera stand, docs/design/x4-ram-ping-pong.md). There a release costs no FAST refresh.
  bool fastRefreshNeedsHostFrame() const;
  // An async refresh keeps the live frame buffer in use, and the refresh pending, until it
  // completes -- for the whole waveform (the X3).
  bool asyncRefreshHoldsFrameBuffer() const;
  // The card is on the panel's SPI bus, and a pending refresh needs that bus only to start and to finish: between the
  // two the controller runs the waveform from its own RAM, with its chip select released. Card work can then use the
  // waveform, if whoever waits for it does so without the bus lock (waitRefreshOffBus). The X4, on any of its three
  // controllers, and the X3. The X3's finish can read the painted frame back into the controller (the UC8279d's after
  // every refresh, the UC8253's after a full sync, with its conditioning passes): it still does so under the bus lock,
  // and the work beside the waveform reads and writes the card but draws nothing; whoever draws waits for the finish
  // (asyncRefreshHoldsFrameBuffer). Card work that reaches the card during the finish waits for it. X3, 2026-12-23, a
  // first open: the chapter laid out 0.57 s sooner, its section file byte-identical. Not where the card
  // has a bus of its own (nothing to hand over: HalCapabilities::decodesThroughRefresh covers those). The T5S3's panel
  // has no BUSY pin and a bus of its own, but a task that clocks the waveform out: waitRefreshOffBus asks that task.
  // T5S3, 2026-12-24, a first open: a 67-page chapter laid out in 4.78 s, not 6.78-6.87 s, its section file identical.
  // The EEGO A4's card has an SPI bus of its own as well, but takes the same lock (HalStorage's StorageLock), so it
  // counts here.
  bool refreshLeavesBusToCard() const;
  // Whether the card can be read while a refresh started with triggerDisplay() runs, by a caller that touches no
  // display method (nor the frame buffers) until it lets the refresh finish: any display call finishes it first, under
  // the bus lock. Looser than refreshLeavesBusToCard(), which also lends the secondary out meanwhile. True where the
  // refresh is started without waiting for it (supportsAsyncRefresh(): not under Dark Mode's inversion): the card has
  // a bus of its own, or shares the panel's with a controller that leaves it alone during the waveform. Measured
  // 2026-12-01, every byte as read again afterwards: the X3, 1.06 MB through the wake's full sync, the waveform
  // (936 ms) and its finish (1,213 ms) unchanged to the millisecond; the T5S3, whose panel task clocks the waveform out
  // beside the reads, 1.23 MB in 1.5 s of a HALF that took 2,459-2,483 ms against 2,413 ms without.
  bool cardReadableDuringRefresh() const;
  // Sleeps until the pending refresh's waveform has ended, and the settle its driver keeps after it (the X3's 200 ms
  // after a HALF or a full sync), WITHOUT the bus lock every other display entry point takes, so that the card can be
  // read meanwhile. A refresh of two waveforms (the EEGO A4's clean page, then its gray) has its second one started and
  // waited for the same way. Only where refreshLeavesBusToCard(). The finish is still owed: completeDisplay() next,
  // which takes the lock and finds the waveform over and the settle spent. Returns at once with nothing pending.
  void waitRefreshOffBus();

  // Runtime geometry passthrough
  uint16_t getDisplayWidth() const;
  uint16_t getDisplayHeight() const;
  uint16_t getDisplayWidthBytes() const;
  uint32_t getBufferSize() const;

 private:
  EInkDisplay einkDisplay;
  bool secondaryStaysReleased_ = false;
  // The panel's own part of begin(): which controller it has, then its reset and registers.
  void startPanel();
  // Given when the start that startBesideCard() began is through; null when begin() starts the panel itself.
  SemaphoreHandle_t startedBesideCard = nullptr;
  uint8_t pendingX3SettlePasses = 0;
  // Set from the loop task every tick, read by whichever task refreshes.
  std::atomic<bool> thoroughHalfRefresh{false};
  // The refresh count when begin() ran: a refresh that finds it unchanged is the first since begin().
  uint32_t panelSeqAtBegin = 0;
  // Arms the X3's full sync for the refresh displayBuffer() / refreshDisplay() is about to start, when it is owed
  // (HalfSettlePlan::halfSettlePasses).
  void armSettleFor(RefreshMode mode);
  // The same for a refresh that starts through a trigger path: only a sync asked for (requestResync()), so a reader's
  // cleans stay the plain `_half` whatever the Thorough full refresh setting says.
  void armRequestedSync();
  // Hands the driver the sync for the refresh about to start; nothing for 0 passes.
  void armSync(uint8_t passes);
  RefreshMode lastRefreshMode = RefreshMode::FAST_REFRESH;

  // How long this panel's last FAST refresh actually took, in ms. Measured rather than derived
  // from the board, because it is a property of the controller the runtime probe selected, not of
  // the model name -- an X4 Pro can come up on SSD1677, UC8179 or UC8279, and they do not agree.
  //
  // FAST specifically: it is the mode every intermediate repaint uses, so it is what a caller
  // deciding whether an extra repaint is affordable needs to know. 0 means "not measured yet".
  uint16_t lastFastRefreshMs = 0;
  uint8_t lastDisplayModeByte = 0x0C;  // default to fast refresh mode byte
};

extern HalDisplay display;

// Holds every gray level of the panel for a picture's gray pass, or not when `on` is false (a page of text).
// From CrossPoint Reader's FullToneScope (EpubReaderActivity, Justin Mitchell).
struct OverlayFullToneScope {
  explicit OverlayFullToneScope(const bool on) { display.setOverlayFullTone(on); }
  ~OverlayFullToneScope() { display.setOverlayFullTone(false); }
  OverlayFullToneScope(const OverlayFullToneScope&) = delete;
  OverlayFullToneScope& operator=(const OverlayFullToneScope&) = delete;
};
