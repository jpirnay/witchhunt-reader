#include <BoardConfig.h>
#include <BootHeapProbe.h>
#include <HalCapabilities.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <XteinkDetect.h>  // applyXteinkDisplayController() — see begin()
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstring>
#include <utility>

#include "HalSpiBus.h"
#include "HalfSettlePlan.h"

namespace {
const char* displayControllerName(BoardConfig::DisplayController controller) {
  switch (controller) {
    case BoardConfig::DisplayController::SSD1677:
      return "SSD1677";
    case BoardConfig::DisplayController::UC8253:
      return "UC8253";
    case BoardConfig::DisplayController::ED2208:
      return "ED2208";
    case BoardConfig::DisplayController::LgfxEpd:
      return "LgfxEpd";
    case BoardConfig::DisplayController::IT8951:
      return "IT8951";
    case BoardConfig::DisplayController::UC8279:
      return "UC8279";
    case BoardConfig::DisplayController::UC8179:
      return "UC8179";
    case BoardConfig::DisplayController::UC8279C:
      return "UC8279C";
    case BoardConfig::DisplayController::Epdiy:
      return "EPDiy";
    case BoardConfig::DisplayController::Squid:
      return "SQUID";
  }
  return "unknown";
}
}  // namespace

// Global HalDisplay instance, bracketed by static-init heap probes (slots 0/1).
static BootHeapProbe s_probePreDisplay(0);
HalDisplay display;
static BootHeapProbe s_probePostDisplay(1);

// Display pins come from the board profile rather than the C3 macros in
// HalGPIO.h. Verified identical for the C3 before converting: X3, X3-UC8279 and
// X4 all specify {8, 10, 21, 4, 5, 6} = {sclk, mosi, cs, dc, rst, busy}.
//
// SUBTLETY, and the reason for the static_assert below. `display` is a GLOBAL,
// so this constructor runs during static init — long before gpio.begin() calls
// BoardConfig::selectDevice(). At that point BoardConfig::ACTIVE still holds
// DEFAULT_DEVICE (for the dual C3 binary, the X4 profile), not the
// runtime-detected board.
//
// That is safe here only because every profile that can share one binary agrees
// on the display pins. Reading ACTIVE is itself sound at this point — it is an
// inline variable with a constexpr initialiser, so it is constant-initialised
// and immune to static-init order — but its VALUE is the default, not the
// detection result. Anything that differs per board within a binary must be
// read in begin(), not here.
#if FREEINK_DEVICE_X3 && FREEINK_DEVICE_X4
static_assert(BoardConfig::XTEINK_X3.display.sclk == BoardConfig::XTEINK_X4.display.sclk &&
                  BoardConfig::XTEINK_X3.display.mosi == BoardConfig::XTEINK_X4.display.mosi &&
                  BoardConfig::XTEINK_X3.display.cs == BoardConfig::XTEINK_X4.display.cs &&
                  BoardConfig::XTEINK_X3.display.dc == BoardConfig::XTEINK_X4.display.dc &&
                  BoardConfig::XTEINK_X3.display.rst == BoardConfig::XTEINK_X4.display.rst &&
                  BoardConfig::XTEINK_X3.display.busy == BoardConfig::XTEINK_X4.display.busy,
              "X3 and X4 ship in one binary but disagree on display pins; HalDisplay's constructor "
              "runs before selectDevice() and would latch the wrong ones");
#endif

// Every path that reaches the panel logs one line with a shared sequence number.
// Only displayBuffer() used to log, so a second refresh arriving through
// refreshDisplay / triggerDisplay / displayWindow was invisible -- and an
// invisible extra refresh is exactly what "the menu update appeared twice" and a
// doubled displayBuffer time look like from the outside. Cheap: one counter and a
// DBG line per refresh, not per pixel.
//
// Counted outside the log line, so a build that logs nothing still counts: framesShipped() tells a screen whether the
// panel still shows a frame it knows (the reader, the first open's Indexing popup), and armSettleFor() whether a
// refresh is the first since begin().
static std::atomic<uint32_t> panelSeq{0};
// Also where a refresh that never got onto the glass shows up in the log: only its driver knows, and nothing asks
// again until the next one. The driver has tried twice by then and cleans up by itself.
static unsigned long nextPanelSeq(const EInkDisplay& panel) {
  const unsigned long seq = ++panelSeq;
  if (!panel.displayCommitted()) LOG_ERR("DISP", "#%lu: the refresh before did not reach the panel", seq);
  return seq;
}

HalDisplay::HalDisplay()
    : einkDisplay(BoardConfig::ACTIVE.display.sclk, BoardConfig::ACTIVE.display.mosi, BoardConfig::ACTIVE.display.cs,
                  BoardConfig::ACTIVE.display.dc, BoardConfig::ACTIVE.display.rst, BoardConfig::ACTIVE.display.busy) {}

HalDisplay::~HalDisplay() {}

void HalDisplay::startPanel() {
#if !FREEINK_MCU_C3
  // Resolve which panel controller this unit actually carries, before
  // einkDisplay.begin() picks a driver from it.
  //
  // The Xteink 800x480 boards ship two different controllers depending on
  // production batch -- the original SSD1677 and, in newer batches, an UltraChip
  // UC8179/UC8279. FreeInkDisplay::begin() selects the driver purely from
  // BoardConfig::ACTIVE.displayController, and the ONLY thing that ever writes
  // that field is this probe. Without it a newer X4 Pro gets driven with
  // SSD1677 command streams and develops no image.
  //
  // The C3 already does this inside HalGPIO::begin(), which is where it has to
  // happen there: the probe bit-bangs the display pins, and the C3 pre-claims
  // them with SPI.begin() in that same function. Every other board leaves the
  // pins alone until EpdBus claims them inside einkDisplay.begin() below, so
  // here is that board's equivalent moment -- after gpio.begin(), before SPI.
  // Guarded rather than unconditional so the C3 does not probe a second time
  // with SPI already holding the bus.
  //
  // Safe to run on a unit that turns out NOT to be UltraChip: the probe only
  // resets and reads, and a part that does not answer the UC81xx read registers
  // leaves the profile's own controller in place. Matches upstream/develop,
  // which does the same call from setupDisplayAndFonts().
  static bool controllerResolved = false;
  if (!controllerResolved) {
    controllerResolved = true;
    if (freeink::applyXteinkDisplayController()) {
      LOG_INF("DISP", "Panel controller: UltraChip UC81xx variant detected");
    }
  }
#endif

  // Set X3-specific panel mode before initializing.
  if (gpio.deviceIsX3()) {
    einkDisplay.setDisplayX3();
  }

  HalSpiBus::Lock spiLock;
  einkDisplay.begin();
}

void HalDisplay::startBesideCard() {
  if constexpr (HalCapabilities::panelStartsBesideCard()) {
    static StaticSemaphore_t storage;
    startedBesideCard = xSemaphoreCreateBinaryStatic(&storage);
    const auto start = [](void* self) {
      auto* const display = static_cast<HalDisplay*>(self);
      display->startPanel();
      LOG_DBG("DISP", "Panel started beside the card, %u bytes of stack left",
              static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
      xSemaphoreGive(display->startedBesideCard);
      vTaskDelete(nullptr);
    };
    // Core 0: setup() runs on core 1, and nothing else is up yet.
    if (xTaskCreatePinnedToCore(start, "panelstart", 8192, this, 1, nullptr, 0) != pdPASS) {
      LOG_ERR("DISP", "No task to start the panel beside the card");
      startedBesideCard = nullptr;
    }
  }
}

void HalDisplay::begin(bool seamless) {
  const bool started = startedBesideCard != nullptr;
  if (started) {
    xSemaphoreTake(startedBesideCard, portMAX_DELAY);
    startedBesideCard = nullptr;
  }
  const BoardConfig::BoardProfile& profile = BoardConfig::ACTIVE;
  const BoardConfig::DisplayPins& pins = profile.display;
  LOG_DBG("DISP",
          "Profile=%s controller=%s framebuffer=%ux%u SPI=%luHz (0=driver default) pins SCLK=%d MOSI=%d CS=%d DC=%d "
          "RST=%d BUSY=%d mirror=%d/%d",
          profile.name, displayControllerName(profile.displayController), profile.displayWidth, profile.displayHeight,
          static_cast<unsigned long>(profile.displaySpiHz), pins.sclk, pins.mosi, pins.cs, pins.dc, pins.rst, pins.busy,
          profile.orientation.mirrorX, profile.orientation.mirrorY);
  LOG_DBG("DISP",
          "Touch profile: controller=%u SDA=%d SCL=%d addr=0x%02X IRQ=%d reset/power=%d; env capability=%d bus=%u "
          "SDA=%d SCL=%d addr=0x%02X",
          static_cast<unsigned>(profile.touch.controller), profile.touch.sda, profile.touch.scl,
          profile.touch.i2cAddress, profile.touch.irq, profile.touch.reset, FREEINK_CAP_TEMP_HUMIDITY,
          profile.sensors.i2cBus, profile.sensors.i2cSda, profile.sensors.i2cScl, profile.sensors.tempHumidityAddr);
  if (profile.board == BoardConfig::Board::MurphyM3) {
    LOG_DBG("DISP", "Murphy M3 geometry map: framebuffer=%ux%u, UC8253 controller RAM=240x416, 90-degree rotation",
            profile.displayWidth, profile.displayHeight);
  }

  // Drop the CPU clock while the render task sleeps out a waveform (any BUSY
  // wait that proves long — the SDK's bus fires the hooks around the ISR sleep
  // or the poll loop) and restore it before the post-waveform SPI work. Policy
  // (WiFi / lock / idle low-power guards) lives in HalPowerManager; the driver
  // just brackets the wait.
  // A start beside the card runs without them: setup() is at work on the other core.
  einkDisplay.setBusyWaitHooks([] { powerManager.enterWaveformWait(); }, [] { powerManager.exitWaveformWait(); });

  if (!started) startPanel();
  LOG_DBG("DISP", "Runtime framebuffer=%ux%u stride=%u bytes buffer=%lu bytes", einkDisplay.getDisplayWidth(),
          einkDisplay.getDisplayHeight(), einkDisplay.getDisplayWidthBytes(),
          static_cast<unsigned long>(einkDisplay.getBufferSize()));
  LOG_DBG("DISP", "Controller after init=%s variant=0x%02X", displayControllerName(profile.displayController),
          profile.displayControllerVariant);
  // Which frame a FAST diffs against decides how the reader builds and refreshes (fastRefreshNeedsHostFrame()): one the
  // host keeps (an X4's RED, loaded from the secondary) or one the controller keeps (the X3's DTM1, an X4's RED with
  // RAM ping-pong on). A field log has to say which one this unit ran. Why, on an X4, is the SSD1677's own line just
  // before (`display options ...: RAM ping-pong on in OTP`, or unreadable, or set); other controllers have no such bit,
  // and naming its state there read as if it mattered (an X3 logged "the controller's own (RAM ping-pong off)").
  LOG_INF("DISP", "FAST baseline: %s",
          einkDisplay.fastRefreshNeedsHostFrame() ? "the host's frame" : "the controller's own");

  panelSeqAtBegin = panelSeq.load(std::memory_order_relaxed);

  // Request resync after specific wakeup events to ensure clean display state.
  // Skip when seamless=true so the current panel content is preserved (Quick Resume).
  if (!seamless) {
    const auto wakeupReason = gpio.getWakeupReason();
    if (wakeupReason == HalGPIO::WakeupReason::PowerButton || wakeupReason == HalGPIO::WakeupReason::AfterFlash ||
        wakeupReason == HalGPIO::WakeupReason::Other) {
      einkDisplay.requestResync();
    }
  }
}

void HalDisplay::clearScreen(uint8_t color) const { einkDisplay.clearScreen(color); }

void HalDisplay::drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           bool fromProgmem) const {
  einkDisplay.drawImage(imageData, x, y, w, h, fromProgmem);
}

void HalDisplay::drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                      bool fromProgmem) const {
  einkDisplay.drawImageTransparent(imageData, x, y, w, h, fromProgmem);
}

static uint8_t refreshModeToByte(HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::RefreshMode::FAST_REFRESH:
      return 0x0C;
    case HalDisplay::RefreshMode::HALF_REFRESH:
      return 0xD4;
    case HalDisplay::RefreshMode::FULL_REFRESH:
    default:
      return 0x34;
  }
}

EInkDisplay::RefreshMode convertRefreshMode(HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH:
      return EInkDisplay::FULL_REFRESH;
    case HalDisplay::HALF_REFRESH:
      return EInkDisplay::HALF_REFRESH;
    case HalDisplay::FAST_REFRESH:
    default:
      return EInkDisplay::FAST_REFRESH;
  }
}

void HalDisplay::armSettleFor(const RefreshMode mode) {
  if (!HalCapabilities::panelNeedsHalfRefreshSettle()) return;
  // A HALF is the plain `_half`. The full sync runs only when a caller asked for it (requestResync), for a HALF that
  // is the first refresh since begin(), where the driver syncs anyway and the pass is kept, and for every HALF when
  // the Thorough full refresh setting asks for it (HalfSettlePlan).
  const bool firstSinceBegin = panelSeq.load(std::memory_order_relaxed) == panelSeqAtBegin;
  const uint8_t passes =
      HalfSettlePlan::halfSettlePasses(mode == RefreshMode::HALF_REFRESH, firstSinceBegin,
                                       thoroughHalfRefresh.load(std::memory_order_relaxed), pendingX3SettlePasses);
  pendingX3SettlePasses = 0;
  armSync(passes);
}

void HalDisplay::armRequestedSync() { armSync(std::exchange(pendingX3SettlePasses, 0)); }

void HalDisplay::armSync(const uint8_t passes) {
  if (passes == 0) return;
  // The request is for the refresh about to start. A refresh still pending, shipped async (an Indexing popup), is
  // finished first: its finish clears the request (Uc8253X3Driver::displayFinish), and the X3's HALF went out without
  // its full sync and settle passes (TXT first open after the popup: X3_DRF_half 462 ms against X3_DRF_full 938 ms
  // and two settle passes, 2026-11-17).
  einkDisplay.finishDisplayAsync();
  einkDisplay.requestResync(passes);
}

void HalDisplay::requestResync(uint8_t settlePasses) {
  if (HalCapabilities::panelNeedsHalfRefreshSettle() && settlePasses > pendingX3SettlePasses) {
    pendingX3SettlePasses = settlePasses;
  }
}

void HalDisplay::setInverted(const bool inverted) {
  if (einkDisplay.isInverted() == inverted) return;  // every render pass asks; no bus lock for a no-op
  HalSpiBus::Lock spiLock;                           // a pending refresh is drained first
  einkDisplay.setInverted(inverted);
  // The SDK turns the next FAST into a HALF, below this layer, and the X3's first frame in the new polarity keeps the
  // full sync: displayBuffer() cannot see the promotion, so the request is made here.
  if (HalCapabilities::panelNeedsHalfRefreshSettle()) einkDisplay.requestResync(1);
  LOG_INF("DISP", "Output %s", inverted ? "inverted (dark mode)" : "normal");
}

bool HalDisplay::isInverted() const { return einkDisplay.isInverted(); }

bool HalDisplay::invertsGrayFrame() const { return einkDisplay.invertsGrayFrame(); }

// The facade withholds its overlay capability while inverted unless the driver answers for it
// (PanelDriver::grayscaleWhileInverted()).
bool HalDisplay::graysPicturesWhileInverted() const {
  return einkDisplay.isInverted() && einkDisplay.grayscaleCapabilities().supported();
}

bool HalDisplay::picturesWantFullRefresh() const { return einkDisplay.picturesWantFull(); }

uint32_t HalDisplay::framesShipped() const { return panelSeq.load(std::memory_order_relaxed); }

void HalDisplay::displayBuffer(HalDisplay::RefreshMode mode, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;

  lastRefreshMode = mode;
  lastDisplayModeByte = refreshModeToByte(mode);

  armSettleFor(mode);

  // Panel time, measured at the one place every paint funnels through. The boot trace
  // (main.cpp) shows the splash costing seconds; without this the host-side compose and
  // the waveform itself are indistinguishable inside that number. FAST/HALF/FULL are
  // reported separately because promotions happen inside the driver (a FAST can be
  // upgraded to HALF on a cold panel), so the mode asked for is not always what ran.
  const unsigned long refreshStart = millis();
  einkDisplay.displayBuffer(convertRefreshMode(mode), turnOffScreen);
  const unsigned long refreshMs = millis() - refreshStart;
  // Keep the FAST figure: callers weighing an extra intermediate repaint need to know what one
  // costs on the controller actually in front of them. Clamped so a one-off stall (a contended
  // bus, a cold panel) cannot poison the measurement permanently.
  if (mode == RefreshMode::FAST_REFRESH) {
    lastFastRefreshMs = static_cast<uint16_t>(refreshMs > 60000 ? 60000 : refreshMs);
  }
  const char* const modeName =
      mode == RefreshMode::FAST_REFRESH ? "FAST" : (mode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL");
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);

  // The X4 differential keeps its previous-frame baseline in the host-managed secondary buffer,
  // so a FAST requested without one is promoted to HALF inside the driver
  // (FreeInkDisplay::resolveRefreshMode) — roughly 500 ms becoming 1700 ms. That used to be
  // invisible: the line read "mode=FAST took 1755 ms", which reads as a stuck panel rather than
  // a promotion, and cost a whole debugging session when Background-B's borrow of the secondary
  // buffer degraded every refresh behind the reader menu.
  //
  // The two flags are reported rather than the resolved mode on purpose: resolveRefreshMode() is
  // internal to the driver, and re-deriving its verdict here would be a second copy of the rule
  // that can drift from the first. These are the inputs it decides on, which is enough to explain
  // the duration without asserting what the driver did.
  //
  // Gated on the panel keeping its baseline in a host buffer rather than on deviceIsX4(): that
  // question is about the display path, and asking it by board name answers "no" on every S3
  // board by construction, so an X4 Pro promoted to the same driver would log the misleading
  // line this exists to prevent.
  if (mode == RefreshMode::FAST_REFRESH && fastRefreshNeedsHostFrame() && !einkDisplay.hasSecondaryBuffer() &&
      !einkDisplay.singleBufferFastDiff()) {
    LOG_DBG("DISP",
            "#%lu displayBuffer mode=%s took %lu ms (no diff baseline: secondary=0 fastDiff=0 -> driver runs HALF)",
            seq, modeName, refreshMs);
  } else {
    LOG_DBG("DISP", "#%lu displayBuffer mode=%s took %lu ms", seq, modeName, refreshMs);
  }
}

void HalDisplay::refreshDisplay(HalDisplay::RefreshMode mode, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;

  lastRefreshMode = mode;
  lastDisplayModeByte = refreshModeToByte(mode);

  armSettleFor(mode);

  const unsigned long refreshStart = millis();
  einkDisplay.refreshDisplay(convertRefreshMode(mode), turnOffScreen);
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG("DISP", "#%lu refreshDisplay mode=%s took %lu ms", seq,
          mode == RefreshMode::FAST_REFRESH ? "FAST" : (mode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL"),
          millis() - refreshStart);
}

void HalDisplay::powerOffPanelBetweenFrames() {
  HalSpiBus::Lock spiLock;
  einkDisplay.powerOffBetweenFrames();
}

void HalDisplay::restPanel() {
  HalSpiBus::Lock spiLock;
  einkDisplay.controllerIdle();
}

bool HalDisplay::wantsVcomReading() const { return einkDisplay.wantsVcomReading(); }

void HalDisplay::refreshVcom() {
  HalSpiBus::Lock spiLock;
  einkDisplay.refreshVcom();
}

void HalDisplay::setOverlayFullTone(const bool fullTone) { einkDisplay.setOverlayFullTone(fullTone); }

void HalDisplay::deepSleep() {
  HalSpiBus::Lock spiLock;
  einkDisplay.deepSleep();
}

void HalDisplay::beginPanelPowerOn() {
  // The SDK skips the power-on while a refresh is pending, but it decides that under the bus lock, which the render
  // task holds while it waits that refresh out (completeDisplay). Asked first, so a turn pressed during a waveform does
  // not park the loop task there: 550 ms a rapid turn on the EEGO A4 (2026-12-12). A stale answer costs no more than
  // the wait it saves, or a power-on the turn's own refresh does anyway.
  if (einkDisplay.isRefreshPending()) return;
  HalSpiBus::Lock spiLock;
  einkDisplay.beginPowerOn();
}

uint8_t* HalDisplay::getFrameBuffer() const { return einkDisplay.getFrameBuffer(); }

void HalDisplay::syncWriteBufferFromActive() const { einkDisplay.syncWriteBufferFromActive(); }

bool HalDisplay::restoreDisplayedFrame() const { return einkDisplay.restoreDisplayedFrame(); }

void HalDisplay::releaseBuffers() {
  // GfxRenderer drops its own pointer either way, so nothing paints until the reboot.
  if (HalCapabilities::keepsSecondaryBuffer()) return;
  HalSpiBus::Lock spiLock;
  einkDisplay.releaseBuffers();
}

// FBUF: centralized framebuffer-state trace. Every secondary-buffer / RED-RAM / single-buffer
// transition logs here so a ghosting regression can be tracked to the exact op that left the panel
// diffing against the wrong baseline. free=largest contiguous 8-bit block (what a realloc needs).
static uint32_t fbufContig() { return heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT); }

// `redSynced=` in the FBUF lines is FreeInkDisplay's advisory RED-RAM flag. It exists for the
// SSD1677's host-managed previous-frame plane; on X3 the facade never sets it (its baseline is
// controller DTM1) and isRedRamSynced() hard-returns false there. Printing "0" on X3 reads as a
// fact about the panel and is not one -- it was misread as the driver's own sync flag once,
// which cost a debugging cycle. Say n/a where it means nothing.
static const char* redSyncedLabel(const bool hasRed, const bool synced) {
  return hasRed ? (synced ? "1" : "0") : "n/a";
}

namespace {
// The holder of a standing lend, if one is out (lendSecondaryBufferStanding).
StandingLend standingLend;
// The framebuffer lend out (lendScratch) kept the frame on the glass, and framesShipped() when it began. A refused
// displayed-frame word is the caller's mistake only for such a lend with nothing shipped since: the framebuffer was
// then that frame, and drawn into while lent. Any other refusal has nothing to vouch for the word.
bool scratchLendKeptFrame = false;
uint32_t scratchLendFrames = 0;
}  // namespace

bool HalDisplay::releaseSecondaryBuffer() {
  if (HalCapabilities::keepsSecondaryBuffer()) return false;
  // A release wants the block in the heap. Asked before the bus lock: the holder's stop may wait on more than the bus.
  if (!reclaimSecondaryBuffer()) return false;
  HalSpiBus::Lock spiLock;  // see the note above borrowSecondaryBuffer()
  // Double-release guard. releaseSecondaryBuffer() returning false means the
  // secondary buffer was already gone — i.e. a caller released it without
  // tracking that it had, then released again. The release windows here are
  // NOT lexically scoped (Background-C releases in buildSection and restores in
  // recoverSecondaryBufferIfNeeded(), across page turns), so a lost release-flag
  // is a real, plausible bug rather than a theoretical one. It is not fatal —
  // the buffer is already freed — but it signals confused ownership that can
  // strand the reader in degraded (single-buffer) mode, so log it loudly.
  if (!einkDisplay.hasSecondaryBuffer()) {
    LOG_INF("FBUF", "releaseSecondary called but secondary already released (double-release; caller lost track)");
    return false;
  }
  // Carry the DISPLAYED frame into the write buffer before the active one is freed.
  //
  // In dual-buffer mode the secondary buffer holds the frame on the panel and the write buffer
  // holds the frame from TWO refreshes ago (displayBuffer() ends in swapBuffers()). Freeing the
  // secondary without this leaves the write buffer holding that two-generations-stale frame while
  // the display is now in single-buffer mode -- where every other code path, including
  // reallocSecondaryBuffer()'s own re-seed ("correct when the caller reallocs before drawing the
  // next page (frameBuffer then still holds the on-screen frame)"), assumes the write buffer IS
  // the on-screen frame.
  //
  // A full render does not notice, because it clears first. A PARTIAL repaint does: it composites
  // onto whatever the write buffer holds, and syncWriteBufferFromActive() cannot rescue it either
  // -- that memcpy is gated on `frameBufferActive` being non-null, so once the secondary is gone
  // it silently does nothing. Symptom on device: an overlay drawn over the previous screen
  // instead of the current one, after any activity that releases the buffer (HomeActivity during
  // cover loading, the reader around a section build).
  //
  // One framebuffer-sized memcpy on a path that is about to spend hundreds of ms parsing CSS or
  // decoding a cover, so the cost does not register.
  einkDisplay.syncWriteBufferFromActive();
  const bool ok = einkDisplay.releaseSecondaryBuffer();
  LOG_INF("FBUF", "releaseSecondary -> %d (hasSecondary=%d redSynced=%s contig=%lu)", ok ? 1 : 0,
          einkDisplay.hasSecondaryBuffer() ? 1 : 0,
          redSyncedLabel(fastRefreshNeedsHostFrame(), einkDisplay.isRedRamSynced()),
          static_cast<unsigned long>(fbufContig()));
  return ok;
}

bool HalDisplay::reallocSecondaryBuffer() {
  if (secondaryStaysReleased_) return false;
  // The caller wants the display double-buffered again; a block lent standing is where that buffer is.
  if (!reclaimSecondaryBuffer()) return false;
  HalSpiBus::Lock spiLock;  // see the note above borrowSecondaryBuffer()
  const bool ok = einkDisplay.reallocSecondaryBuffer();
  LOG_INF("FBUF", "reallocSecondary -> %d (hasSecondary=%d redSynced=%s contig=%lu)", ok ? 1 : 0,
          einkDisplay.hasSecondaryBuffer() ? 1 : 0,
          redSyncedLabel(fastRefreshNeedsHostFrame(), einkDisplay.isRedRamSynced()),
          static_cast<unsigned long>(fbufContig()));
  return ok;
}

namespace {
// Room for everything the lent framebuffer holds on the big panels (48 KB) several times over, and
// about 3 % of the PSRAM.
constexpr size_t PSRAM_ARENA_BYTES = 256 * 1024;
// Atomic, not behind the SPI bus lock: lending the arena must not wait for a refresh (see below).
std::atomic<bool> psramArenaLent{false};
// Allocated on first use and kept: PSRAM has the room, and a block that never goes back to the heap cannot fragment it.
// Null where it cannot be had; the framebuffer is then lent instead.
uint8_t* psramArena() {
  static uint8_t* const arena =
      static_cast<uint8_t*>(heap_caps_malloc(PSRAM_ARENA_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return arena;
}
}  // namespace

bool HalDisplay::lendsPsramArena() const { return HalCapabilities::keepsSecondaryBuffer() && psramArena() != nullptr; }

// False while the PSRAM arena is out, though the display's own buffer is still there. "No secondary
// buffer" is how every borrower tells a lend is in progress: the reader's recovery only gives the
// region back on seeing it, and reporting true left the arena out for good. The panel paths that
// care about the buffer itself ask einkDisplay directly.
bool HalDisplay::hasSecondaryBuffer() const { return einkDisplay.hasSecondaryBuffer() && !psramArenaLent; }
bool HalDisplay::keepsPreviousFrame() const { return einkDisplay.hasSecondaryBuffer(); }
bool HalDisplay::secondaryHoldsFrameOnScreen() const { return einkDisplay.secondaryHoldsFrameOnScreen(); }

const uint8_t* HalDisplay::displayedFrame() const { return einkDisplay.displayedFrame(); }

// The four buffer-ownership transitions below all take the SPI bus lock, for two reasons that
// both trace back to them running on the LOOP task (reader background builds) while the render
// task drives the panel:
//
//  - borrowSecondaryBuffer() is not a pointer swap. It calls syncPendingAsync(), which runs the
//    driver's displayFinish() — real SPI traffic plus a BUSY wait. Unlocked, that collides with
//    the render task's own refresh and with SD transfers, which is precisely the unsynchronised
//    SdSpiCard failure this lock exists to prevent (see HalSpiBus.h).
//  - all four reassign frameBufferActive, which a deferred refresh still reads (X3's
//    post-waveform DTM1 sync). Serialising them behind the same lock the display paths take
//    means the swap cannot land mid-refresh.
//
// The mutex is recursive, so a caller that already holds it is unaffected, and the lock is
// uncontended on the normal path — this costs nothing when nothing else is on the bus.
//
// Neither reason applies to the PSRAM arena, which is why lending and returning it stay outside the
// lock: no display work, no frame buffer moved, and a refresh holds the bus for its whole waveform,
// which a decode for the page on screen would otherwise sit out.
uint8_t* HalDisplay::borrowSecondaryBuffer(size_t* size) {
  // The PSRAM arena touches no bus, so it does not wait for one: the refresh in flight holds it.
  if (HalCapabilities::keepsSecondaryBuffer()) {
    // If the arena cannot be had, the framebuffer below is still a valid answer.
    if (uint8_t* const arena = psramArena()) {
      if (psramArenaLent.exchange(true)) return nullptr;  // one borrower at a time, as with the framebuffer
      if (size) *size = PSRAM_ARENA_BYTES;
      LOG_INF("FBUF", "borrowSecondary -> PSRAM arena (size=%lu)", static_cast<unsigned long>(PSRAM_ARENA_BYTES));
      return arena;
    }
    LOG_ERR("FBUF", "No PSRAM arena; lending the framebuffer");
  }
  HalSpiBus::Lock spiLock;
  uint8_t* buf = einkDisplay.borrowSecondaryBuffer(size);
  LOG_INF("FBUF", "borrowSecondary -> %d (size=%lu hasSecondary=%d)", buf ? 1 : 0,
          static_cast<unsigned long>(buf && size ? *size : 0), einkDisplay.hasSecondaryBuffer() ? 1 : 0);
  return buf;
}

uint8_t* HalDisplay::lendScratch(const LendKeeps keeps, size_t* size) {
  if (lendsPsramArena()) return borrowSecondaryBuffer(size);  // moves no frame, whatever the host keeps
  HalSpiBus::Lock spiLock;  // may seed the previous-frame plane, and moves the buffers, as borrowSecondaryBuffer()
  const bool frameKnown = einkDisplay.displayedFrame() != nullptr;
  uint8_t* buf = einkDisplay.lendScratch(keeps, size);
  scratchLendKeptFrame = buf && keeps == LendKeeps::DisplayedFrame && frameKnown;
  scratchLendFrames = framesShipped();
  LOG_INF("FBUF", "lendScratch(%s) -> %d (size=%lu redSynced=%s)",
          keeps == LendKeeps::DisplayedFrame ? "displayed" : "write", buf ? 1 : 0,
          static_cast<unsigned long>(buf && size ? *size : 0),
          redSyncedLabel(fastRefreshNeedsHostFrame(), einkDisplay.isRedRamSynced()));
  return buf;
}

bool HalDisplay::endScratchLend(const WriteBufferHolds holds) {
  if (psramArenaLent) return returnSecondaryBuffer();
  HalSpiBus::Lock spiLock;
  if (standingLend.held()) {  // as returnSecondaryBuffer()
    LOG_ERR("FBUF", "endScratchLend refused: the lend is a standing one (reclaimSecondaryBuffer asks its holder)");
    return false;
  }
  const bool ok = einkDisplay.endScratchLend(holds);
  const bool tracked = einkDisplay.displayedFrame() != nullptr;
  if (ok && holds == WriteBufferHolds::DisplayedFrame && !tracked) {
    if (scratchLendKeptFrame && framesShipped() == scratchLendFrames) {
      // The lend kept the frame on the glass as the framebuffer and nothing went out since, yet the facade refused the
      // word: drawn into while lent (the digest of FREEINK_CHECK_LEND_STATEMENTS). The caller's word is the bug.
      LOG_ERR("FBUF", "endScratchLend: the framebuffer was drawn into while lent; returned as unknown");
    } else {
      // A lend that began without the frame on the glass, or a gray pass since: nothing vouches for the word, and the
      // next FAST takes the plane or runs as a HALF. Expected, not a fault.
      LOG_INF("FBUF", "endScratchLend: nothing vouches for the frame on the glass; returned as unknown");
    }
  }
  scratchLendKeptFrame = false;
  LOG_INF("FBUF", "endScratchLend -> %d (tracked=%d)", ok ? 1 : 0, tracked ? 1 : 0);
  return ok;
}

uint8_t* HalDisplay::borrowSecondaryBufferDuringRefresh(size_t* size) {
  if (!lendsDuringRefresh()) return borrowSecondaryBuffer(size);
  HalSpiBus::Lock spiLock;  // moves frameBuffer and frameBufferActive, as the borrow above does
  const bool pending = einkDisplay.isRefreshPending();
  uint8_t* buf = einkDisplay.borrowSecondaryBufferDuringRefresh(size);
  LOG_INF("FBUF", "borrowSecondary during refresh -> %d (size=%lu pending=%d)", buf ? 1 : 0,
          static_cast<unsigned long>(buf && size ? *size : 0), pending ? 1 : 0);
  return buf;
}

bool HalDisplay::lendsDuringRefresh() const { return !HalCapabilities::keepsSecondaryBuffer(); }

bool HalDisplay::returnSecondaryBuffer() {
  if (psramArenaLent.exchange(false)) {
    LOG_INF("FBUF", "returnSecondary -> PSRAM arena");
    return true;
  }
  HalSpiBus::Lock spiLock;
  // Not the caller's to give back: the block is the holder's heap until its callback stops what lives there.
  if (standingLend.held()) {
    LOG_ERR("FBUF", "returnSecondary refused: the lend is a standing one (reclaimSecondaryBuffer asks its holder)");
    return false;
  }
  const bool ok = einkDisplay.returnSecondaryBuffer();
  LOG_INF("FBUF", "returnSecondary -> %d (hasSecondary=%d)", ok ? 1 : 0, einkDisplay.hasSecondaryBuffer() ? 1 : 0);
  return ok;
}

uint8_t* HalDisplay::lendSecondaryBufferStanding(size_t* size, const StandingLend::Reclaim reclaim) {
  if (reclaim == nullptr || HalCapabilities::keepsSecondaryBuffer()) return nullptr;
  HalSpiBus::Lock spiLock;  // as borrowSecondaryBuffer(), and so that no borrow comes between the lend and its holder
  uint8_t* buf = einkDisplay.borrowSecondaryBuffer(size);
  if (buf != nullptr && !standingLend.begin(reclaim)) {
    einkDisplay.returnSecondaryBuffer();  // a standing lend already out: the display had nothing to lend anyway
    buf = nullptr;
  }
  LOG_INF("FBUF", "lendSecondary standing -> %d (size=%lu)", buf ? 1 : 0,
          static_cast<unsigned long>(buf && size ? *size : 0));
  return buf;
}

bool HalDisplay::endStandingLend() {
  HalSpiBus::Lock spiLock;
  if (!standingLend.end()) {
    LOG_ERR("FBUF", "endStandingLend: no standing lend out");
    return false;
  }
  const bool ok = einkDisplay.returnSecondaryBuffer();
  LOG_INF("FBUF", "standing lend ended -> %d (hasSecondary=%d)", ok ? 1 : 0, einkDisplay.hasSecondaryBuffer() ? 1 : 0);
  return ok;
}

bool HalDisplay::standingLendHeld() const { return standingLend.held(); }

bool HalDisplay::reclaimSecondaryBuffer() {
  if (!standingLend.held()) return true;
  const unsigned long start = millis();
  const bool back = standingLend.reclaim();
  if (back) {
    LOG_INF("FBUF", "standing lend reclaimed in %lu ms", millis() - start);
  } else {
    LOG_ERR("FBUF", "standing lend NOT given back after %lu ms: the block stays lent", millis() - start);
  }
  return back;
}

void HalDisplay::setSingleBufferFastDiff(bool enabled) {
  if (!enabled && secondaryStaysReleased_) return;
  LOG_INF("FBUF", "singleBufferFastDiff=%d (hasSecondary=%d redSynced=%s)", enabled ? 1 : 0,
          einkDisplay.hasSecondaryBuffer() ? 1 : 0,
          redSyncedLabel(fastRefreshNeedsHostFrame(), einkDisplay.isRedRamSynced()));
  einkDisplay.setSingleBufferFastDiff(enabled);
}

void HalDisplay::triggerDisplay(RefreshMode mode, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;

  // Record here too, not just in displayBuffer/refreshDisplay. The reader fires full
  // page renders through this path (triggerWithRefreshCycle), so without this
  // getLastRefreshMode() reports whatever the previous displayBuffer() did and the
  // "Page summary: refresh=..." line describes the wrong paint entirely.
  lastRefreshMode = mode;
  lastDisplayModeByte = refreshModeToByte(mode);

  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG("DISP", "#%lu triggerDisplay mode=%s", seq,
          mode == RefreshMode::FAST_REFRESH ? "FAST" : (mode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL"));
  armRequestedSync();
  einkDisplay.triggerDisplay(static_cast<EInkDisplay::RefreshMode>(mode), turnOffScreen);
}

void HalDisplay::completeDisplay() {
  HalSpiBus::Lock spiLock;
  einkDisplay.completeDisplay();
}

// The async split locks each half separately rather than spanning the pair.
// triggerDisplayAsync() returns while the waveform runs, and that gap is
// deliberately used for CPU/RAM work (see GfxRenderer.h and the inline-AA path
// in EpubReaderActivity) - holding the bus across it would serialize away the
// overlap the split exists to create. It is safe to drop the lock in between:
// during the waveform the controller scans its own RAM and the panel is not
// driving SPI.
void HalDisplay::triggerDisplayAsync(RefreshMode mode, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;

  lastRefreshMode = mode;
  lastDisplayModeByte = refreshModeToByte(mode);

  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG("DISP", "#%lu triggerDisplayAsync mode=%s", seq,
          mode == RefreshMode::FAST_REFRESH ? "FAST" : (mode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL"));
  armRequestedSync();
  einkDisplay.triggerDisplayAsync(convertRefreshMode(mode), turnOffScreen);
}

bool HalDisplay::supportsAsyncRefresh() const { return einkDisplay.supportsAsyncRefresh(); }

bool HalDisplay::panelRefreshesAsync() const { return einkDisplay.panelSupportsAsyncRefresh(); }

bool HalDisplay::keepsDeferredGrayPass() const {
  const char* const controller = einkDisplay.getControllerName();
  return controller != nullptr && (strcmp(controller, "SSD2677") == 0 || strcmp(controller, "UC8253") == 0 ||
                                   strcmp(controller, "UC8279C") == 0);
}

void HalDisplay::finishDisplayAsync() {
  HalSpiBus::Lock spiLock;
  einkDisplay.finishDisplayAsync();
}

bool HalDisplay::isRefreshPending() const { return einkDisplay.isRefreshPending(); }
bool HalDisplay::panelNeedsChip() const { return einkDisplay.panelNeedsChip(); }
bool HalDisplay::refreshBusy() { return einkDisplay.refreshBusy(); }

HalDisplay::RefreshMode HalDisplay::getLastRefreshMode() const { return lastRefreshMode; }

uint8_t HalDisplay::getLastDisplayModeByte() const { return lastDisplayModeByte; }

void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer) {
  HalSpiBus::Lock spiLock;
  einkDisplay.copyGrayscaleLsbBuffers(lsbBuffer);
}

void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* msbBuffer) {
  HalSpiBus::Lock spiLock;
  einkDisplay.copyGrayscaleMsbBuffers(msbBuffer);
}

void HalDisplay::syncRedRamFromFrameBuffer() {
  // Only a panel that diffs against a host-supplied previous frame has a RED baseline to seed.
  // The SDK no-ops it elsewhere too, but returning here skips the bus lock and the log line.
  if (!fastRefreshNeedsHostFrame()) return;
  HalSpiBus::Lock spiLock;
  einkDisplay.syncRedRamFromFrameBuffer();
  LOG_INF("FBUF", "syncRedRamFromFrameBuffer (hasSecondary=%d redSynced=%s)", einkDisplay.hasSecondaryBuffer() ? 1 : 0,
          redSyncedLabel(fastRefreshNeedsHostFrame(), einkDisplay.isRedRamSynced()));
}

void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) {
  HalSpiBus::Lock spiLock;
  einkDisplay.cleanupGrayscaleBuffers(bwBuffer);
}

void HalDisplay::cleanupGrayscaleWithPreviousBuffer() {
  HalSpiBus::Lock spiLock;
  // The cleanup restores the frame on the glass where the display knows it, and otherwise leaves the driver to resync
  // on its next push: a HALF on the X4's next turn. The one sign on a device that a lend lost the frame before a gray
  // pass.
  if (einkDisplay.displayedFrame() == nullptr) {
    LOG_INF("FBUF", "gray cleanup without the frame on the glass (hasSecondary=%d): the next push resyncs",
            einkDisplay.hasSecondaryBuffer() ? 1 : 0);
  }
  einkDisplay.cleanupGrayscaleWithPreviousBuffer();
}

bool HalDisplay::supportsGrayFrame() const { return einkDisplay.supportsGrayFrame(); }

bool HalDisplay::supportsOnePassText() const { return einkDisplay.supportsOnePassText(); }

// No bus lock on either: each sets a flag, and a refresh in flight must not hold up the page that follows it.
void HalDisplay::setOnePassText(const bool on) { einkDisplay.setOnePassText(on); }

void HalDisplay::setReaderRefresh(const bool reading) { einkDisplay.setReaderRefresh(reading); }

bool HalDisplay::composesOnePassText() const { return einkDisplay.composesOnePassText(); }

uint8_t* HalDisplay::beginOnePassMask() {
  HalSpiBus::Lock spiLock;  // it may wait out a refresh in flight
  return einkDisplay.beginOnePassMask();
}

void HalDisplay::displayOnePassFrame(const RefreshMode refreshMode, const bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  lastRefreshMode = refreshMode;
  lastDisplayModeByte = refreshModeToByte(refreshMode);
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG(
      "DISP", "#%lu displayOnePassFrame mode=%s", seq,
      refreshMode == RefreshMode::FAST_REFRESH ? "FAST" : (refreshMode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL"));
  armRequestedSync();
  einkDisplay.displayOnePassFrame(convertRefreshMode(refreshMode), turnOffScreen);
}

bool HalDisplay::displayLabFrame(const uint8_t* bw, const uint8_t* red, const uint8_t* lut) {
  HalSpiBus::Lock spiLock;
  nextPanelSeq(einkDisplay);
  return einkDisplay.displayLabFrame(bw, red, lut);
}

bool HalDisplay::setLabRegisters(const uint8_t* records, const size_t len) {
  return einkDisplay.setLabRegisters(records, len);
}

bool HalDisplay::setGray16Calibration(const uint8_t black[3], const uint8_t white[3], const uint8_t erase,
                                      const uint8_t (*paths)[3]) {
  // The driver checks new doses against the paths in force and new paths against the doses in force, so a change of
  // both could be refused for a mix of old and new. Every level undriven first fits any doses.
  static constexpr uint8_t kUndriven[16][3] = {};
  HalSpiBus::Lock spiLock;  // a 16-level image on the glass gives its drive back first: refreshes
  return einkDisplay.setGray16Levels(kUndriven) && einkDisplay.setGray16Passes(black, white, erase) &&
         einkDisplay.setGray16Levels(paths);
}

bool HalDisplay::supportsAbsoluteGrayPlanes() const {
  return einkDisplay.grayscaleCapabilities(freeink::GrayscaleMode::Absolute).supported();
}

bool HalDisplay::beginAbsoluteGrayPass(const RefreshMode fallback, const bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  pendingX3SettlePasses = 0;  // its own scrub cleans the panel, and a request left behind would meet a later FAST
  // The base push happens inside the SDK call, so record the mode the way every
  // other display path does — otherwise the next page summary reports whatever
  // the previous B/W push used. See the note on displayGrayscaleFrame().
  if (!einkDisplay.displayGrayscaleBase(freeink::GrayscaleMode::Absolute, convertRefreshMode(fallback),
                                        turnOffScreen)) {
    return false;
  }
  nextPanelSeq(einkDisplay);
  lastRefreshMode = fallback;
  lastDisplayModeByte = refreshModeToByte(fallback);
  return true;
}

void HalDisplay::triggerGrayscaleFrame(const RefreshMode refreshMode, const bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  lastRefreshMode = refreshMode;
  lastDisplayModeByte = refreshModeToByte(refreshMode);
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG(
      "DISP", "#%lu triggerGrayscaleFrame mode=%s", seq,
      refreshMode == RefreshMode::FAST_REFRESH ? "FAST" : (refreshMode == RefreshMode::HALF_REFRESH ? "HALF" : "FULL"));
  einkDisplay.triggerGrayscaleFrame(convertRefreshMode(refreshMode), turnOffScreen);
}

void HalDisplay::displayGrayscaleFrame(const RefreshMode refreshMode, const bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  nextPanelSeq(einkDisplay);
  einkDisplay.displayGrayscaleFrame(convertRefreshMode(refreshMode), turnOffScreen);
  // Record it like every other display path does. Without this the reader's page
  // summary reports whatever mode the last B/W push used — which on a device log
  // read "refresh=half" for pages the driver had just traced as going out on the
  // fast bank, and cost a round of chasing the wrong thing.
  lastRefreshMode = refreshMode;
  lastDisplayModeByte = refreshModeToByte(refreshMode);
}

uint8_t HalDisplay::getGrayLevels() const { return einkDisplay.grayLevels(); }

uint8_t* HalDisplay::borrowGray8Canvas(uint16_t* stride) {
  HalSpiBus::Lock spiLock;
  return einkDisplay.borrowGray8Canvas(stride);
}

bool HalDisplay::displayGray8Canvas(RefreshMode refreshMode, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG("DISP", "#%lu displayGray8Canvas levels=%u", seq, static_cast<unsigned>(einkDisplay.grayLevels()));
  if (!einkDisplay.displayGray8Canvas(convertRefreshMode(refreshMode), turnOffScreen)) return false;
  // Record it like every other display path: the driver substitutes a clean-bank
  // refresh, so the page summary must not claim whatever mode the caller asked
  // for. See the note on displayGrayscaleFrame().
  lastRefreshMode = RefreshMode::FULL_REFRESH;
  lastDisplayModeByte = refreshModeToByte(RefreshMode::FULL_REFRESH);
  return true;
}

size_t HalDisplay::gray16StateSize() const { return einkDisplay.gray16StateSize(); }

size_t HalDisplay::exportGray16State(uint8_t* out, const size_t len) const {
  return einkDisplay.exportGray16State(out, len);
}

bool HalDisplay::importGray16State(const uint8_t* in, const size_t len) {
  HalSpiBus::Lock spiLock;  // a refresh still running is waited out
  return einkDisplay.importGray16State(in, len);
}

const gray_levels::Plan* HalDisplay::grayLevelPlan() const { return nullptr; }

bool HalDisplay::displayGrayLevelBase(const uint8_t* frame, RefreshMode refreshMode) {
  (void)frame;
  (void)refreshMode;
  LOG_ERR("DISP", "displayGrayLevelBase: this panel has no gray-level plan");
  return false;
}

bool HalDisplay::displayGrayLevelPass(const uint8_t pass, const bool turnOffScreen) {
  (void)turnOffScreen;
  LOG_ERR("DISP", "displayGrayLevelPass %u: this panel has no gray-level plan", static_cast<unsigned>(pass));
  return false;
}

void HalDisplay::displayGrayBuffer(bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  // Give the driver a real BW base when it actually reads one.
  //
  // displayGrayBuffer() hands the driver `frameBuffer`, and the plane dance in
  // GfxRenderer::renderGrayscalePlanesSequential() leaves the LAST PLANE there:
  // it clears to 0x00, renders text-only, copies the plane out, and calls this.
  // Ssd1677Driver::displayGray() opens with `(void)fb` -- the planes are already
  // in controller RAM and the BW page is retained by the panel -- so nothing ever
  // noticed that the buffer holds a plane rather than a page.
  //
  // LgfxEpdDriver USED TO have no controller-side image to fall back on:
  // fillCanvasGray() rebuilt every pixel from the base, mapping a clear base bit to
  // kGrayBlack, so a text-only plane painted the whole background black and left
  // only the AA marks standing -- the inversion first seen on the T5S3.
  //
  // Reseed the write buffer from the on-screen frame first, so the base is the BW
  // page the panel is actually showing. Gated on the controller so the panels that
  // ignore the argument do not pay a full-buffer copy per AA pass.
  //
  // NOTE (Free-Ink/freeink-sdk#47, merged): the driver no longer reads `fb` at all
  // -- displayGray() is now `(void)fb; overlayCanvasGray();`, composing onto LGFX's
  // live canvas. So this reseed no longer serves the purpose it was written for and
  // is a candidate for deletion.
  //
  // Kept for now deliberately, not by oversight. The reseed touches the HOST write
  // framebuffer, which is a different object from the LGFX canvas the overlay
  // composes onto, and whether the plane-restore step in
  // GfxRenderer::renderGrayscalePlanesSequential() leans on it cannot be settled
  // without the panel. The cost is one buffer copy per AA pass on one board; the
  // downside if the reasoning is wrong is the inversion bug coming back. Remove it
  // behind a device test, not behind an argument.
  if (BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::LgfxEpd) {
    einkDisplay.syncWriteBufferFromActive();
  }
  nextPanelSeq(einkDisplay);
  einkDisplay.displayGrayBuffer(turnOffScreen);
}

bool HalDisplay::displayGrayBufferAsync(bool turnOffScreen) {
  if (BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::LgfxEpd) {
    displayGrayBuffer(turnOffScreen);  // with its reseed (above); its panel task runs the waveform anyway
    return false;
  }
  HalSpiBus::Lock spiLock;
  nextPanelSeq(einkDisplay);
  return einkDisplay.displayGrayBufferAsync(turnOffScreen);
}

void HalDisplay::displayWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool turnOffScreen) {
  HalSpiBus::Lock spiLock;
  [[maybe_unused]] const unsigned long seq = nextPanelSeq(einkDisplay);
  LOG_DBG("DISP", "#%lu displayWindow x=%u y=%u w=%u h=%u", seq, x, y, w, h);
  einkDisplay.displayWindow(x, y, w, h, turnOffScreen);
}

bool HalDisplay::fastRefreshNeedsHostFrame() const { return einkDisplay.fastRefreshNeedsHostFrame(); }

bool HalDisplay::asyncRefreshHoldsFrameBuffer() const { return einkDisplay.asyncRefreshHoldsFrameBuffer(); }

bool HalDisplay::refreshLeavesBusToCard() const { return HalCapabilities::sdUsesSpi(); }

bool HalDisplay::cardReadableDuringRefresh() const { return einkDisplay.supportsAsyncRefresh(); }

// A waveform is 0.5 to 1.7 s; the finish that follows is up to this much later than the BUSY edge.
static constexpr uint32_t REFRESH_OFF_BUS_POLL_MS = 5;

void HalDisplay::waitRefreshOffBus() {
  // Polled, not the driver's wait on the BUSY edge: that one runs inside the finish, under the lock, and so would the
  // settle after it. The poll reads the BUSY pin (on the T5S3 its panel task's own flag) and no bus. A task that
  // finishes the refresh meanwhile (any display call drains it first, under the lock) ends this wait as well: nothing
  // is pending then.
  // A clean page whose gray follows it in a waveform of its own (the EEGO A4) has that started here, with the lock for
  // its planes alone: left to the finish, the card would wait for the whole of it.
  bool more = true;
  while (more) {
    while (einkDisplay.refreshBusy()) {
      vTaskDelay(pdMS_TO_TICKS(REFRESH_OFF_BUS_POLL_MS));
    }
    HalSpiBus::Lock spiLock;
    more = einkDisplay.startNextWaveform();
  }
}

uint16_t HalDisplay::getDisplayWidth() const { return einkDisplay.getDisplayWidth(); }

uint16_t HalDisplay::getDisplayHeight() const { return einkDisplay.getDisplayHeight(); }

uint16_t HalDisplay::getDisplayWidthBytes() const { return einkDisplay.getDisplayWidthBytes(); }

uint32_t HalDisplay::getBufferSize() const { return einkDisplay.getBufferSize(); }
