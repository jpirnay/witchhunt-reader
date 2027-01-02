// Display simulator (Witch Reader #1067): the harness. One Sim is one booted device: a Board, the real FreeInkDisplay
// facade over the real driver, and the board's panel model fed from the recording bus.
//
// The harness stands where HalDisplay, GfxRenderer and the app's call sites stand. Each method below restates one of
// them and cites it; nothing here decides anything the firmware does not.
//
// The checks, run after every operation (README "The checker"):
//  C1 Glass     after a push, the glass is the frame the host pushed (in Dark Mode: its complement). Pixels on a gray
//               tone are not judged here; C5 counts them.
//  C2 Baseline  at a differential refresh, the plane the controller diffs against is what the glass shows.
//  C3 Overlay   after syncWriteBufferFromDisplayed() copied the secondary, the write buffer is the frame on glass.
//  C4 Record    whenever the facade answers displayedFrame() != nullptr, that buffer is the frame on glass.
//  C5 GrayLeft  (soft) after a B/W push, no pixel is left on a gray tone.
//  Chip         a panel the chip scans and powers itself (the SDK's Model.h, ChipDriven: the T5S3 with SQUID): the
//               driver did what that panel does not take, or panelNeedsChip() says no while it is at work or powered,
//               which HalPowerManager's light sleep goes by.
#pragma once
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "Model.h"

#define private public
#define protected public
#include "FreeInkDisplay.h"
#include "KeptBuffers.h"  // the SDK simulator's: what rebuildDriver() frees
#include "src/driver/PanelDriver.h"
#undef private
#undef protected

#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
#define SIM_DUAL 1
#else
#define SIM_DUAL 0
#endif

namespace sim {

enum class Mode { Fast, Half, Full };
inline freeink::FreeInkDisplay::RefreshMode toSdk(Mode m) {
  return m == Mode::Fast   ? freeink::FreeInkDisplay::FAST_REFRESH
         : m == Mode::Half ? freeink::FreeInkDisplay::HALF_REFRESH
                           : freeink::FreeInkDisplay::FULL_REFRESH;
}

// Which app the call sequences are taken from: the steps of docs/future_work/display-buffer-refactor.md.
enum class App {
  PreA0,  // master before #1077 (e27b64576): bare lends at armBuildPageGray and Book Search
  A0A1,   // #1077 + #1078: the guarded preamble (seed RED, sync the write buffer) at those two lends
  A2,     // #1083 (dd6c16bdd): ScratchLend. The two lends keep the page (lendScratch(DisplayedFrame)) and end Unknown;
          // the prewarm lends FrameBeingDrawn (lendScratch(WriteBuffer)) after the clear
  A3a,    // perf/reader-keep-lend: the two lends end DisplayedFrame; the prewarm keeps the page and clears after
  A7,     // A3a's lends; overlays ask restoreDisplayedFrame() (S6) and, where it says no, draw over the write buffer as
          // it stands (ActivityManager::ensureWriteBufferShowsPanel, BaseTheme::overlayOnDisplayedFrame)
  A3,  // A7, and the reader's quiet lends keep the page unless a pre-render waits (EpubReaderActivity::quietLendKeeps):
       // the star parses, the image lane, the footnote capture, the page's picture warm (now into the caches alone)
       // and Background-B's borrow, which comes back as the frame on the glass unless a build-through drew pages
  Target,  // the end state (A3-A7): every lend states what it keeps, overlays ask restoreDisplayedFrame() where the SDK
           // has it (S6), and the app makes no seed, sync or fast-diff call of its own
};
inline const char* name(App a) {
  switch (a) {
    case App::PreA0:
      return "pre-A0";
    case App::A0A1:
      return "A0+A1";
    case App::A2:
      return "A2";
    case App::A3a:
      return "A3a";
    case App::A7:
      return "A7";
    case App::A3:
      return "A3";
    case App::Target:
      return "target";
  }
  return "?";
}
// The variants this build can run: A2 and later call lendScratch(), which the SDK has from freeink-sdk #27 on.
inline std::vector<App> appsOfThisBuild() {
#if SIM_HAS_SCRATCH_LEND && SIM_DUAL && SIM_HAS_RESTORE_DISPLAYED_FRAME
  return {App::PreA0, App::A0A1, App::A2, App::A3a, App::A7, App::A3, App::Target};
#elif SIM_HAS_SCRATCH_LEND && SIM_DUAL
  return {App::PreA0, App::A0A1, App::A2, App::A3a, App::Target};
#else
  return {App::PreA0, App::A0A1};
#endif
}

struct Violation {
  enum class Kind { Glass, Baseline, Overlay, Record, GrayLeft, Chip };
  Kind kind;
  int pixels;
  int step;
  std::string where;
};
inline const char* name(Violation::Kind k) {
  switch (k) {
    case Violation::Kind::Glass:
      return "C1 glass";
    case Violation::Kind::Baseline:
      return "C2 baseline";
    case Violation::Kind::Overlay:
      return "C3 overlay base";
    case Violation::Kind::Record:
      return "C4 displayed-frame record";
    case Violation::Kind::GrayLeft:
      return "C5 gray left";
    case Violation::Kind::Chip:
      return "chip-driven panel";
  }
  return "?";
}

// A page of "text": deterministic from its seed, with enough ink that a stale baseline shows.
inline Bytes textPage(int w, int h, unsigned seed) {
  const int wb = w / 8;
  Bytes b(size_t(wb) * h, 0xFF);
  auto ink = [&](int x, int y) {
    if (x >= 0 && x < w && y >= 0 && y < h) b[size_t(y) * wb + x / 8] &= uint8_t(~(0x80 >> (x % 8)));
  };
  std::mt19937 r(seed * 2654435761u + 17);
  const int top = 12 + int(r() % 10), bottom = h - 12 - int(r() % (h / 3));
  for (int y = top; y + 16 <= bottom; y += 26) {
    for (int x = 20; x < w - 20;) {
      const int ww = 15 + int(r() % 70);
      if (x + ww > w - 20) break;
      for (int gx = x; gx < x + ww; gx += 5 + int(r() % 3)) {
        const int t = y + 16 - (10 + int(r() % 6));
        for (int yy = t; yy < y + 16; ++yy)
          for (int k = 0; k < 2 && gx + k < x + ww; ++k) ink(gx + k, yy);
        const int by = y + 6 + int(r() % 8);
        for (int k = 0; k < 4 && gx + k < x + ww; ++k) ink(gx + k, by);
      }
      x += ww + 10;
    }
  }
  return b;
}

class Sim {
 public:
  Board& board;
  PanelModel& m;
  App app;
  freeink::FreeInkDisplay d{12, 11, 13, 18, 14, 6};
  int W = 0, H = 0, WB = 0;
  size_t N = 0;

  // What the host last pushed, as it drew it, and the polarity it went out in.
  Bytes shown;
  bool shownInverted = false;
  bool shownKnown = false;

  std::vector<Violation> violations;
  int step = 0;
  struct Stats {
    unsigned fastAsked = 0, differential = 0, clean = 0, gray = 0, promoted = 0, planeWrites = 0;
  } stats;
  bool trace = false;
  bool turnOff = false;  // every refresh asks for the panel's power-down (GfxRenderer's fadingFix)
  std::function<uint8_t(uint8_t, int)> boardRead_;  // the board's register answer, wrapped while this Sim lives

  Sim(Board& b, App a) : board(b), m(b.model()), app(a) {
    for (int i = 0; i < 64; ++i) fakeLevels[i] = 1, fakeModes[i] = 0;
    fakePanelCommand = -1;
    fakeMillis = 0;
    // A register read answers from the panel as it stands after every write the driver has sent, as the device does.
    // settle() feeds the model only after a whole call, so a read inside one (enableRamPingPong()'s check after its
    // 0x37 write, in begin()) would see the panel from before that call: the driver logged "setting it failed" while
    // the model swapped its planes.
    boardRead_ = simRegisterRead;
    if (boardRead_)
      simRegisterRead = [this](uint8_t command, int index) {
        feedPending();
        return boardRead_(command, index);
      };
    board.select(d);
    d.begin();
    W = d.displayWidth;
    H = d.displayHeight;
    WB = d.displayWidthBytes;
    N = d.bufferSize;
    if (!(int(N) == WB * H && m.planeBytes() == N)) {
      std::printf("geometry: facade %dx%d wb %d n %u, model %u, driver %s\n", W, H, WB, unsigned(N),
                  unsigned(m.planeBytes()), d._driver ? d._driver->controllerName() : "none");
      std::abort();
    }
    settle("begin", false);
    violations.clear();  // nothing is on the glass yet
  }
  ~Sim() {
    simRegisterRead = boardRead_;
#if SIM_DUAL
    if (arenaLent_) arenaLent_ = false;
#endif
    d.releaseBuffers();
  }

  // ---------------------------------------------------------------- pages
  Bytes page(unsigned seed) const { return textPage(W, H, seed); }
  uint8_t* fb() { return d.getFrameBuffer(); }
  // A single-buffer build has no second buffer to draw into while a refresh runs: where the pending refresh's finish
  // reads the framebuffer itself, "the caller keeps the framebuffer untouched until the refresh completes"
  // (FreeInkDisplay.cpp, displayAsyncImpl's shadow-free contract; the same holds after triggerDisplay()).
  void beforeDrawing() {
#if !SIM_DUAL
    if (d._refreshPending && d._pendingSingleBufferFrame == d.frameBuffer) finishAsync();
#endif
  }
  void draw(const Bytes& p) {
    beforeDrawing();
    if (fb()) std::memcpy(fb(), p.data(), N);
  }
  void clear(uint8_t v = 0xFF) {
    beforeDrawing();
    d.clearScreen(v);
  }
  Bytes writeBuffer() { return fb() ? Bytes(fb(), fb() + N) : Bytes(); }
  // A small box an overlay draws (BaseTheme::drawPopup, ToggleNotice): black frame, white inside.
  void drawBox(unsigned seed) {
    if (!fb()) return;
    const int bx = 8 * (2 + int(seed % 5)), by = 40 + int(seed % 7) * 12, bw = 8 * 14, bh = 36;
    for (int y = by; y < by + bh && y < H; ++y)
      for (int x = bx; x < bx + bw && x < W; ++x) {
        const bool edge = y < by + 3 || y >= by + bh - 3 || x < bx + 3 || x >= bx + bw - 3;
        uint8_t& c = fb()[size_t(y) * WB + x / 8];
        const uint8_t bit = uint8_t(0x80 >> (x % 8));
        c = edge ? uint8_t(c & ~bit) : uint8_t(c | bit);
      }
  }

  // ---------------------------------------------------------------- HalDisplay (lib/hal/HalDisplay.cpp)
  // :122-124 HalCapabilities::panelNeedsHalfRefreshSettle; HalDisplay::armSettleFor (HalDisplay.cpp, before every
  // displayBuffer/refreshDisplay) with lib/hal/HalfSettlePlan.h.
  void armSettleFor(Mode mode) {
    if (!board.needsHalfRefreshSettle) return;
    const uint8_t own = (mode == Mode::Half && framesShipped_ == 0) ? 1 : 0;
    const uint8_t passes = pendingSettle_ > own ? pendingSettle_ : own;
    pendingSettle_ = 0;
    armSync(passes);
  }
  // HalDisplay::armRequestedSync, before every trigger path: only a sync asked for.
  void armRequestedSync() {
    const uint8_t passes = pendingSettle_;
    pendingSettle_ = 0;
    armSync(passes);
  }
  void armSync(uint8_t passes) {
    if (passes == 0) return;
    d.finishDisplayAsync();
    d.requestResync(passes);
  }
  // GfxRenderer::requestPanelSync: HalDisplay::requestResync(1).
  void requestPanelSync() {
    if (board.needsHalfRefreshSettle) pendingSettle_ = 1;
  }
  // HalDisplay::setInverted.
  void halSetInverted(bool inv) {
    if (d.isInverted() == inv) return;
    d.setInverted(inv);
    if (board.needsHalfRefreshSettle) d.requestResync(1);
    settle("setInverted", false);
  }
  // HalDisplay::syncRedRamFromFrameBuffer: returns at once where the FAST needs no host frame.
  void halSyncRed() {
    if (!d.fastRefreshNeedsHostFrame()) return;
    d.syncRedRamFromFrameBuffer();
    settle("syncRedRamFromFrameBuffer", false);
  }
  bool lendsPsramArena() const { return board.keepsSecondaryBuffer; }
#if SIM_DUAL
  // HalDisplay::borrowSecondaryBuffer: the PSRAM arena where the board keeps its secondary, else the facade's block.
  uint8_t* halBorrow(size_t* size) {
    if (board.keepsSecondaryBuffer) {
      if (arenaLent_) return nullptr;
      arenaLent_ = true;
      arena_.resize(256 * 1024);
      *size = arena_.size();
      return arena_.data();
    }
    uint8_t* p = d.borrowSecondaryBuffer(size);
    settle("borrowSecondaryBuffer", false);
    return p;
  }
  // HalDisplay::borrowSecondaryBufferDuringRefresh: lendsDuringRefresh() == !keepsSecondaryBuffer().
  uint8_t* halBorrowDuringRefresh(size_t* size) {
    if (board.keepsSecondaryBuffer) return halBorrow(size);
    uint8_t* p = d.borrowSecondaryBufferDuringRefresh(size);
    settle("borrowSecondaryBufferDuringRefresh", false);
    return p;
  }
  bool halReturn() {
    if (arenaLent_) {
      arenaLent_ = false;
      return true;
    }
    if (standing_) return false;
    const bool ok = d.returnSecondaryBuffer();
    settle("returnSecondaryBuffer", false);
    return ok;
  }
  // HalDisplay::releaseSecondaryBuffer: refused on a board that keeps it; else the write buffer is made the secondary's
  // frame first.
  bool halRelease() {
    if (board.keepsSecondaryBuffer) return false;
    if (!d.hasSecondaryBuffer()) return false;
    d.syncWriteBufferFromActive();
    const bool ok = d.releaseSecondaryBuffer();
    settle("releaseSecondaryBuffer", false);
    return ok;
  }
  bool halRealloc() {
    const bool ok = d.reallocSecondaryBuffer();
    settle("reallocSecondaryBuffer", false);
    return ok;
  }
  uint8_t* halLendStanding(size_t* size) {
    if (board.keepsSecondaryBuffer) return nullptr;
    uint8_t* p = d.borrowSecondaryBuffer(size);
    if (p) standing_ = true;
    settle("lendSecondaryBufferStanding", false);
    return p;
  }
  bool halEndStanding() {
    if (!standing_) return false;
    standing_ = false;
    const bool ok = d.returnSecondaryBuffer();
    settle("endStandingLend", false);
    return ok;
  }
  bool halHasSecondary() const { return d.hasSecondaryBuffer() && !arenaLent_; }
#if SIM_HAS_SCRATCH_LEND
  // HalDisplay::lendScratch / endScratchLend: the PSRAM arena where the board keeps its secondary (the host's word does
  // not matter there), else the facade's scratch lend.
  uint8_t* halLendScratch(bool keepsDisplayedFrame, size_t* size) {
    if (board.keepsSecondaryBuffer) return halBorrow(size);
    using F = freeink::FreeInkDisplay;
    uint8_t* p = d.lendScratch(keepsDisplayedFrame ? F::LendKeeps::DisplayedFrame : F::LendKeeps::WriteBuffer, size);
    settle(keepsDisplayedFrame ? "lendScratch(DisplayedFrame)" : "lendScratch(WriteBuffer)", false);
    return p;
  }
  bool halEndScratchLend(bool writeBufferIsDisplayedFrame) {
    if (arenaLent_) return halReturn();
    if (standing_) return false;
    using F = freeink::FreeInkDisplay;
    const bool ok = d.endScratchLend(writeBufferIsDisplayedFrame ? F::WriteBufferHolds::DisplayedFrame
                                                                 : F::WriteBufferHolds::Unknown);
    settle(writeBufferIsDisplayedFrame ? "endScratchLend(DisplayedFrame)" : "endScratchLend(Unknown)", false);
    return ok;
  }
#endif
#endif
  // True where syncWriteBufferFromDisplayed() copies: a secondary is there. Without one the caller redraws.
  bool halHasSecondaryOrSingle() {
#if SIM_DUAL
    return d.hasSecondaryBuffer();
#else
    return false;
#endif
  }
  // GfxRenderer::syncWriteBufferFromDisplayed (GfxRenderer.h:548), with C3: where the secondary was copied, the write
  // buffer has to be the frame on glass now. With no secondary the call is a no-op and the caller redraws
  // (ActivityManager::prepareFramebufferForCapture), so nothing is judged.
  void syncWriteFromDisplayed(const char* where) {
#if SIM_DUAL
    const bool copies = d.hasSecondaryBuffer();
#else
    const bool copies = false;
#endif
    d.syncWriteBufferFromActive();
    if (copies && shownKnown && fb()) {
      const int wrong = countDiff(writeBuffer(), shown);
      if (wrong) flag(Violation::Kind::Overlay, wrong, where);
    }
  }

  // ---------------------------------------------------------------- pushes
  // GfxRenderer::displayBuffer (GfxRenderer.cpp:2935-2970) over HalDisplay::displayBuffer.
  void displayBuffer(Mode mode, const char* where = "displayBuffer") {
    if (!fb()) return;  // "displayBuffer with released framebuffer ignored"
    noteShown(mode);
    armSettleFor(mode);
    d.displayBuffer(toSdk(mode), turnOff);
    ++framesShipped_;
    settle(where, true);
  }
  // The reader's deferred push: HalDisplay::triggerDisplayAsync, and the wait that ends it.
  void triggerAsync(Mode mode, const char* where = "triggerDisplayAsync") {
    if (!fb()) return;
    noteShown(mode);
    armRequestedSync();
    d.triggerDisplayAsync(toSdk(mode), turnOff);
    ++framesShipped_;
    settle(where, true);
  }
  void triggerBlockingStart(Mode mode, const char* where = "triggerDisplay") {
    if (!fb()) return;
    noteShown(mode);
    armRequestedSync();
    d.triggerDisplay(toSdk(mode), turnOff);
    ++framesShipped_;
    settle(where, true);
  }
  void finishAsync() {
    d.finishDisplayAsync();
    settle("finishDisplayAsync", false);
  }
  // main.cpp, powerOffPanelWhenIdle(): every pass of an idle loop asks for the power-off until the panel no longer
  // needs the chip, which it does while it rests after some refreshes. Light sleep waits for the same answer. A refresh
  // on its way out holds the loop off (ActivityManager::busyReason()); the render pass that started it collects it.
  void idlePowerOff() {
#if SIM_HAS_PANEL_NEEDS_CHIP
    if (!m.chipDriven()) return;
    if (d.isRefreshPending()) completeDisplay();
    for (int pass = 0; pass < 200; ++pass) {
      d.powerOffBetweenFrames();
      settle("powerOffBetweenFrames", false);
      if (!d.panelNeedsChip()) return;
    }
    flag(Violation::Kind::Chip, 0, "the idle loop never gets the panel off");
#endif
  }
  // HalDisplay::beginPanelPowerOn, from ReaderUtils::powerPanelForTurn().
  void beginPanelPowerOn() {
    if (d.isRefreshPending()) return;
    d.beginPowerOn();
    settle("beginPowerOn", false);
  }
  void completeDisplay() {
    d.completeDisplay();
    settle("completeDisplay", false);
  }

  // ---------------------------------------------------------------- gray passes (lib/GfxRenderer/GfxRenderer.h)
  bool grayOverlaySupported() { return d.grayscaleCapabilities().supported(); }
  // The planes a page's anti-aliased text gives. The B/W pass draws a glyph's two AA shades as ink
  // (drawMaskFor2BitMode, GfxRenderer.cpp:407-422: BW 0x0E), so a gray pixel is an ink pixel of the page: here, ink
  // with paper beside it. GRAYSCALE_MSB marks both shades and GRAYSCALE_LSB the dark one, into a buffer cleared to
  // 0x00 (the default darkness, the table at GfxRenderer.cpp:330-335).
  void grayPlanes(const Bytes& p, Bytes& lsb, Bytes& msb) const {
    lsb.assign(N, 0x00);
    msb.assign(N, 0x00);
    for (int y = 0; y < H; ++y)
      for (int xb = 0; xb < WB; ++xb) {
        const size_t i = size_t(y) * WB + xb;
        const uint8_t inkBits = uint8_t(~p[i]);
        const uint8_t edge = uint8_t(((p[i] << 1) | (p[i] >> 1)) & inkBits);  // ink beside paper
        msb[i] = edge;
        lsb[i] = uint8_t(edge & ((y & 1) ? 0xAA : 0x55));
      }
  }
  // A dithered picture in the middle of page p, and its gray in the planes of p's text. The B/W pass draws a book's
  // picture from its 1-bit cache, a dither of its own, and the gray pass replays the 4-level cache over it
  // (ReaderImageMode.h), so a gray lies on white dots of the page as well as on black ones.
  void addPicture(Bytes& p, Bytes& lsb, Bytes& msb, unsigned seed) const {
    std::mt19937 r(seed * 2654435761u + 29);
    for (int y = H / 4; y < H - H / 4; ++y)
      for (int xb = WB / 4; xb < WB - WB / 4; ++xb) {
        const size_t i = size_t(y) * WB + xb;
        const uint8_t gray = uint8_t(r()), dark = uint8_t(r() & gray);
        p[i] = uint8_t(r());
        msb[i] = gray;
        lsb[i] = dark;
      }
  }
  // GfxRenderer::renderGrayscalePlanesSequential (GfxRenderer.h:1045-1082) and abandonGrayscalePass (:994-1002).
  // abortAt: 0 = runs to the end, 1 = aborted before the LSB copy, 2 = aborted before the MSB copy.
  void grayPassSequential(int abortAt) {
    if (!fb() || !shownKnown) return;
    Bytes lsb, msb;
    grayPlanes(shown, lsb, msb);
    grayPassWith(lsb, msb, abortAt);
  }
  // The same with the planes given, a picture's for one. `sent`: takes what the driver writes up to and with the gray
  // refresh.
  void grayPassWith(const Bytes& lsb, const Bytes& msb, int abortAt,
                    std::vector<freeink::EpdBus::Write>* sent = nullptr) {
    if (!fb() || !shownKnown) return;
    feedPending();
    sent_ = sent;
    clear(0x00);
    draw(lsb);
    if (abortAt == 1) return abandonGray();
    d.copyGrayscaleLsbBuffers(fb());
    settle("copyGrayscaleLsbBuffers", false);
    if (!fb()) return;
    clear(0x00);
    draw(msb);
    if (abortAt == 2) return abandonGray();
    d.copyGrayscaleMsbBuffers(fb());
    settle("copyGrayscaleMsbBuffers", false);
    d.displayGrayBuffer(turnOff);
    settle("displayGrayBuffer", false);
    sent_ = nullptr;
    cleanupWithPrevious();
    checkGlass("gray pass", false);
  }
  void abandonGray() {
    sent_ = nullptr;
    cleanupWithPrevious();
    checkGlass("gray pass abandoned", false);
  }
  void cleanupWithPrevious() {
#if SIM_DUAL
    d.cleanupGrayscaleWithPreviousBuffer();
#else
    d.cleanupGrayscaleBuffers(nullptr);
#endif
    settle("cleanupGrayscaleWithPreviousBuffer", false);
  }
  // GfxRenderer::renderGrayscalePlanesOverFrame (GfxRenderer.h:1084-1130): the caller redraws the page into the write
  // buffer and names it as the baseline.
  void grayPassOverFrame(bool abort) {
    if (!fb() || !shownKnown) return;
    Bytes lsb, msb;
    grayPlanes(shown, lsb, msb);
    bool planeSent = false;
    clear(0x00);
    draw(lsb);
    if (!abort) {
      d.copyGrayscaleLsbBuffers(fb());
      planeSent = true;
      clear(0x00);
      draw(msb);
      d.copyGrayscaleMsbBuffers(fb());
      d.displayGrayBuffer(turnOff);
      settle("displayGrayBuffer", false);
    }
    draw(shown);  // redrawFn(): the page again, true
    if (planeSent) d.cleanupGrayscaleBuffers(fb());
    settle("cleanupGrayscaleBuffers(frame)", false);
    checkGlass("gray pass over frame", false);
  }
  // EpubReaderActivity::displayComposedOnePass (EpubReaderActivity.cpp:4164-4176): the page is in the write buffer;
  // the mask takes the page's gray; page and gray go up in one refresh. False = the caller pushes the two-pass way.
  bool onePassPage(const Bytes& p, Mode mode) {
    if (!fb()) return false;
    draw(p);
    uint8_t* mask = d.beginOnePassMask();
    if (!mask) return false;
    Bytes lsb, msb;
    grayPlanes(p, lsb, msb);
    for (size_t i = 0; i < N; ++i) mask[i] |= msb[i];  // GRAYSCALE_MSB: "only ever sets bits"
    shown = p;
    shownInverted = d.isInverted();
    shownKnown = true;
    if (mode == Mode::Fast) ++stats.fastAsked;
    armRequestedSync();
    d.displayOnePassFrame(toSdk(mode), turnOff);
    ++framesShipped_;
    settle("displayOnePassFrame", false);
    checkGlass("displayOnePassFrame", false);
    return true;
  }
  // The single-push gray page (EpubReaderActivity.cpp:7245-7248, :7743): planes captured during the render, then one
  // waveform.
  void grayFramePage(const Bytes& p, Mode mode, bool async) {
    if (!fb()) return;
    draw(p);
    Bytes lsb, msb;
    grayPlanes(p, lsb, msb);
    shown = p;
    shownInverted = d.isInverted();
    shownKnown = true;
    if (mode == Mode::Fast) ++stats.fastAsked;
    if (async) {
      d.copyGrayscaleLsbBuffers(lsb.data());
      d.copyGrayscaleMsbBuffers(msb.data());
      d.triggerGrayscaleFrame(toSdk(mode), false);
    } else {
      d.copyGrayscaleLsbBuffers(lsb.data());
      d.copyGrayscaleMsbBuffers(msb.data());
      d.displayGrayscaleFrame(toSdk(mode), false);
    }
    ++framesShipped_;
    settle("grayscaleFrame", false);
    checkGlass("grayscaleFrame", false);
  }

  // ---------------------------------------------------------------- bookkeeping and checks
  void flag(Violation::Kind k, int pixels, const std::string& where) {
    violations.push_back({k, pixels, step, where});
    if (trace) std::printf("      ! %s: %d px at step %d (%s)\n", name(k), pixels, step, where.c_str());
  }
  bool failed(bool countSoft = false) const {
    for (const auto& v : violations)
      if (countSoft || v.kind != Violation::Kind::GrayLeft) return true;
    return false;
  }
  // Feeds the model what the driver sent since the last call, judges the refreshes it ran, then the glass.
  void feedPending() {
    auto& bus = d._bus;
    for (const auto& w : bus.writes) {
      if (sent_) sent_->push_back(w);
      m.feed(w);
    }
    bus.writes.clear();
  }
  void settle(const char* where, bool pushedBw) {
    feedPending();
    const unsigned before = stats.clean;
    bool anyDiff = false;
    for (const auto& e : m.events) {
      if (trace)
        std::printf("      . %-34s %s%s base!=glass %d left %d gray %d  %s\n", where,
                    e.kind == RefreshEvent::Kind::Clean          ? "clean"
                    : e.kind == RefreshEvent::Kind::Differential ? "diff "
                    : e.kind == RefreshEvent::Kind::Gray         ? "gray "
                                                                 : "other",
                    e.windowed ? " win" : "", e.baselineMismatch, e.leftWrong, e.grayLeft, e.note.c_str());
      switch (e.kind) {
        case RefreshEvent::Kind::Clean:
          ++stats.clean;
          break;
        case RefreshEvent::Kind::Differential:
          ++stats.differential;
          anyDiff = true;
          if (e.baselineMismatch)
            flag(Violation::Kind::Baseline, e.baselineMismatch, std::string(where) + " [" + e.note + "]");
          break;
        case RefreshEvent::Kind::Gray:
          ++stats.gray;
          break;
        case RefreshEvent::Kind::Other:
          break;
      }
    }
    if (pushedBw && askedFast_ && !anyDiff && stats.clean > before) ++stats.promoted;
    const bool ranRefresh = !m.events.empty();
    m.events.clear();
    stats.planeWrites = m.planeWrites;
    if (pushedBw) checkGlass(where, true);
    checkRecord(where);
    checkChip(where, ranRefresh);
  }
  // After it the driver's own task gets a little further, as it does beside the loop on the device.
  void checkChip(const char* where, bool ranRefresh) {
    ChipDriven* const chip = m.chipDriven();
    if (!chip) return;
    for (const auto& what : chip->takeBreaches()) flag(Violation::Kind::Chip, 0, what + " (" + where + ")");
#if SIM_HAS_PANEL_NEEDS_CHIP
    if ((chip->working() || chip->powered()) && !d.panelNeedsChip())
      flag(Violation::Kind::Chip, 0, std::string("panelNeedsChip() says no too early (") + where + ")");
#endif
    if (ranRefresh && chip->edges() >= 0 && chip->edges() != int(d.isInverted()))
      flag(Violation::Kind::Chip, 0, std::string("edges driven for the other background (") + where + ")");
    chip->step();
  }
  void checkGlass(const char* where, bool bwPush) {
    if (!shownKnown) return;
    int wrong = 0, gray = 0;
    for (size_t i = 0; i < N; ++i) {
      const uint8_t expect = shownInverted ? uint8_t(~shown[i]) : shown[i];
      wrong += popcount8(uint8_t((m.glass[i] ^ expect) & ~m.grayMask[i]));
      gray += popcount8(m.grayMask[i]);
    }
    if (wrong) flag(Violation::Kind::Glass, wrong, where);
    if (bwPush && gray) flag(Violation::Kind::GrayLeft, gray, where);
  }
  void checkRecord(const char* where) {
    const uint8_t* rec = d.displayedFrame();
    if (!rec || !shownKnown) return;
    int wrong = 0;
    for (size_t i = 0; i < N; ++i) wrong += popcount8(uint8_t(rec[i] ^ shown[i]));
    if (wrong) flag(Violation::Kind::Record, wrong, where);
  }

 private:
  void noteShown(Mode mode) {
    shown = writeBuffer();
    shownInverted = d.isInverted();
    shownKnown = true;
    askedFast_ = mode == Mode::Fast;
    if (askedFast_) ++stats.fastAsked;
  }
  unsigned framesShipped_ = 0;
  uint8_t pendingSettle_ = 0;
  bool askedFast_ = false;
  std::vector<freeink::EpdBus::Write>* sent_ = nullptr;  // grayPassWith()'s
  bool arenaLent_ = false, standing_ = false;
  Bytes arena_;
};

}  // namespace sim
