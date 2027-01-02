// Display simulator (Witch Reader #1067): the operations the app performs, as sequences of harness calls, each
// restating one call site; a generator of bounded random walks over them; and a shrinker.
//
// An operation starts and ends with no lend outstanding. Between operations the write buffer is whatever the real
// site leaves in it. What is NOT in the alphabet: the reader's pre-rendered next page sitting in the write buffer
// while something else lends (EpubReaderActivity's lanes B and C guard that with their own flags), window refreshes
// (GfxRenderer::displayWindow has no caller in src/), the 16-level image paths, sleep.
#pragma once
#include "Sim.h"

namespace sim {

enum class OpKind : uint8_t {
  PageFast,       // a full draw, displayBuffer(FAST): a pre-rendered reader page (EpubReaderActivity.cpp:7760), any UI
  PageHalf,       // displayBuffer(HALF)
  PageFull,       // displayBuffer(FULL)
  PageFastAsync,  // triggerDisplayAsync(FAST) and the wait
  PageFastDeferred,   // triggerDisplayAsync(FAST); the next operation's first facade call finishes it
  RenderedPage,       // the reader's rendered page: prewarm lend and clear (Runner::prewarmLend), draw, async FAST
  GrayPass,           // the deferred AA pass on the page shown (GfxRenderer.h:1045-1082)
  GrayAbortLsb,       // ... abandoned before the LSB copy (:994-1002)
  GrayAbortMsb,       // ... abandoned before the MSB copy
  GrayOverFrame,      // the pass that names its baseline (:1084-1130)
  OnePassPage,        // composed one-pass text (EpubReaderActivity.cpp:4164-4176); two passes where the mask is refused
  GrayFramePage,      // the single-push gray page (:7245-7248)
  Overlay,            // a draw over what is shown: syncWriteBufferFromDisplayed, a box, FAST (BaseTheme::drawPopup)
  LendBuildPageGray,  // EpubReaderActivity::armBuildPageGray's lend (:3120-3131): the page stays, nothing is drawn. A0
  LendSearchStep,     // BookSearchActivity::searchStep's lend (BookSearchActivity.cpp:131-145). A1
  LendScreen,         // a screen's lend with pushes while it is out (HomeActivity.cpp:172-193, :470-478, and 6 more)
  GlyphLendPage,      // a non-reader render whose glyph miss lends (SdCardFontSystem.cpp:106-128, :72-77), then FAST
  ReleaseSession,     // seed, release, pushes, realloc (NetworkMemoryTrim.cpp:27-30; EpubReaderActivity.cpp:5990-6014)
  LendDuringRefresh,  // first-open indexing while the popup paints (ReaderActivity.cpp:1004-1082)
  StandingLend,       // BLE's standing lend with pushes while it is out (BleRadio.cpp:186-203, :234-241)
  SeedRed,            // HalDisplay::syncRedRamFromFrameBuffer alone
  InvertToggle,       // Dark Mode on or off (ActivityManager::applyOutputPolarity), then the screen's redraw, HALF
  ReaderLend,         // a reader lend that draws nothing: a star parse, an image-lane decode, a note's capture
               // (EpubReaderActivity::quietLendKeeps); with an odd arg a pre-render waits in the write buffer and
               // the turn shows it after the lend
  BackgroundBorrow,  // Background-B's borrow (beginBackgroundBorrow, endBackgroundBorrow): quiet, or with build-through
                     // pages pushed while it is out (arg % 3 == 0, where BuildThroughGate::mayBegin lets it)
  ImagePage,         // a rendered page with a picture to warm (renderContents): the warm's lend, then RenderedPage
  PowerDownOn,   // Sunlight Fading Fix on: every later refresh asks for turnOff (GfxRenderer.cpp:2956). Only in hand
                 // cases and under --power-down, so the walks of record stay as they are
  RestedFrame,   // refreshRestedPanel() on a menu (main.cpp): the frame shown again, HALF with the full sync asked for
  RestedPage,    // ... in the reader: its page drawn again and pushed the same way through triggerDisplayAsync
  QuietRelease,  // Background-B's second try (beginBackgroundRelease, endBackgroundBorrow): released behind the page on
                 // screen with nothing drawn; with an odd arg the buffer stays away for the page turned to after it
  PictureGray,   // a page with a book's picture in gray: pushed FAST, then the deferred gray pass with the picture's
                 // 4-level cache in it (EpubReaderActivity::renderContents, runDeferredGrayscalePass)
  // Only where the chip drives the panel itself (Sim.h, checkChip()), so the other boards' walks stay as they are:
  IdlePowerOff,  // the device idles until the panel is off (main.cpp, powerOffPanelWhenIdle)
  TurnPowered,   // a turn whose panel is powered when the button goes down (ReaderUtils::powerPanelForTurn), then
                 // RenderedPage; with an odd arg the turn comes to nothing (the last page) and no refresh follows
  LostScan,      // a page whose scan breaks off on the way; the driver tries it again by itself
  Count
};
// Whether the random walks draw it. The rest are in hand cases only, so the walks of record stay as they are.
inline bool inWalks(OpKind k) {
  return k != OpKind::PowerDownOn && k != OpKind::RestedFrame && k != OpKind::RestedPage && k != OpKind::QuietRelease &&
         k != OpKind::PictureGray;
}
inline const char* name(OpKind k) {
  static const char* const names[] = {
      "PageFast",     "PageHalf",      "PageFull",       "PageFastAsync",     "PageFastDeferred",
      "RenderedPage", "GrayPass",      "GrayAbortLsb",   "GrayAbortMsb",      "GrayOverFrame",
      "OnePassPage",  "GrayFramePage", "Overlay",        "LendBuildPageGray", "LendSearchStep",
      "LendScreen",   "GlyphLendPage", "ReleaseSession", "LendDuringRefresh", "StandingLend",
      "SeedRed",      "InvertToggle",  "ReaderLend",     "BackgroundBorrow",  "ImagePage",
      "PowerDownOn",  "RestedFrame",   "RestedPage",     "QuietRelease",      "PictureGray",
      "IdlePowerOff", "TurnPowered",   "LostScan"};
  return names[int(k)];
}
struct Op {
  OpKind kind;
  uint8_t arg;  // a page seed, or a small count
};
using Seq = std::vector<Op>;
inline std::string describe(const Seq& s) {
  std::string out;
  for (const auto& op : s) out += (out.empty() ? "" : " > ") + std::string(name(op.kind));
  return out;
}

class Runner {
 public:
  Sim& s;
  unsigned nextPage = 100;
  explicit Runner(Sim& sim) : s(sim) {}

  Bytes fresh(uint8_t arg) { return s.page(1000u + arg * 7u + nextPage++); }

  // ---- the lends, by what the app says at each site -------------------------------------------------------------
  // A scratch lend while the page stays on glass and nothing is drawn: armBuildPageGray and Book Search's chapter
  // parse. `fixedSite`: A0 and A1 put the guarded preamble there (c95d1eb5a, dda5c9830): "if
  // (!lendsPsramArena() && secondaryHoldsDisplayedFrame()) { seed RED; sync the write buffer }"; A2 made both sites
  // ScratchLend(PageStaysOnGlass), and A3a ends that lend with "the write buffer is the frame on the glass".
  void lendPageStays(bool fixedSite, uint8_t scribble) {
#if SIM_DUAL
#if SIM_HAS_SCRATCH_LEND
    if (fixedSite && s.app != App::PreA0 && s.app != App::A0A1) {
      size_t size = 0;
      uint8_t* lent = s.halLendScratch(true, &size);
      if (!lent) return;
      std::memset(lent, scribble, size);
      s.halEndScratchLend(s.app != App::A2);
      return;
    }
#endif
    if (s.app == App::A0A1 && fixedSite && !s.lendsPsramArena() && s.d.displayedFrame() != nullptr) {
      s.halSyncRed();
      s.syncWriteFromDisplayed("lend preamble");
    }
    size_t size = 0;
    uint8_t* lent = s.halBorrow(&size);
    if (!lent) return;
    std::memset(lent, scribble, size);
    s.halReturn();
#endif
  }
  // The reader's page prewarm lend, before the page is drawn (EpubReaderActivity::renderContents). Before A3a the
  // framebuffer is cleared first and the lend is bare (A2: FrameBeingDrawn); from A3a on the lend keeps the page on the
  // glass and the clear comes after it.
  void prewarmLend() {
#if SIM_DUAL
#if SIM_HAS_SCRATCH_LEND
    if (s.app != App::PreA0 && s.app != App::A0A1) {
      const bool keeps = s.app != App::A2;
      if (!keeps) s.clear();
      size_t size = 0;
      uint8_t* lent = s.halLendScratch(keeps, &size);
      if (lent) {
        std::memset(lent, 0x33, size);
        s.halEndScratchLend(keeps);
      }
      if (keeps) s.clear();
      return;
    }
#endif
    s.clear();
    size_t size = 0;
    uint8_t* lent = s.halBorrow(&size);
    if (lent) {
      std::memset(lent, 0x33, size);
      s.halReturn();
    }
#else
    s.clear();
#endif
  }

  // The reader's lends that draw nothing: from A3 on they keep the page unless a pre-render waits in the write buffer
  // (quietLendKeeps), and come back saying so; before, the frame being drawn and Unknown (LentSecondary before A2).
  bool keepsQuietLends() const { return s.app == App::A3 || s.app == App::Target; }
  void readerLend(uint8_t arg) {
#if SIM_DUAL
    const bool staged = (arg & 1) != 0;
    Bytes pre;
    if (staged) {
      pre = fresh(arg);
      s.draw(pre);  // the pre-render: drawn, not shown
    }
    quietLend(!staged, 0x66);
    if (staged) {
      const int lost = countDiff(s.writeBuffer(), pre);
      if (lost) s.flag(Violation::Kind::Overlay, lost, "pre-render under a lend");
      s.displayBuffer(Mode::Fast, "pre-rendered turn");
    }
#endif
  }
  void quietLend(bool mayKeepPage, uint8_t scribble) {
#if SIM_DUAL
    size_t size = 0;
#if SIM_HAS_SCRATCH_LEND
    if (s.app != App::PreA0 && s.app != App::A0A1) {
      const bool keeps = keepsQuietLends() && mayKeepPage;
      uint8_t* lent = s.halLendScratch(keeps, &size);
      if (!lent) return;
      std::memset(lent, scribble, size);
      s.halEndScratchLend(keeps);
      return;
    }
#endif
    uint8_t* lent = s.halBorrow(&size);
    if (!lent) return;
    std::memset(lent, scribble, size);
    s.halReturn();
#endif
  }
  // renderContents' picture warm, before the prewarm. Before A3 the decode drew into the framebuffer, which was cleared
  // before the lend went back; from A3 it writes the caches alone and the lend keeps the page.
  void imageWarmLend() {
#if SIM_DUAL
    if (keepsQuietLends()) {
      quietLend(true, 0x99);
      return;
    }
    size_t size = 0;
#if SIM_HAS_SCRATCH_LEND
    const bool scratch = s.app != App::PreA0 && s.app != App::A0A1;
    uint8_t* lent = scratch ? s.halLendScratch(false, &size) : s.halBorrow(&size);
#else
    uint8_t* lent = s.halBorrow(&size);
#endif
    if (!lent) return;
    std::memset(lent, 0x99, size);
    s.drawBox(0x99);  // the decode's pixels
    s.clear();
#if SIM_HAS_SCRATCH_LEND
    if (scratch) {
      s.halEndScratchLend(false);
      return;
    }
#endif
    s.halReturn();
#endif
  }
  // EpubReaderActivity::beginBackgroundBorrow / beginBuildThrough / endBackgroundBorrow. Before A3: seed RED where the
  // gate says (BuildThroughGate::seedsRed), borrow, return. From A3: lendScratch keeping the page, and back as the
  // frame on the glass unless a build-through drew pages. The target makes no fast-diff call of its own.
  void backgroundBorrow(uint8_t arg) {
#if SIM_DUAL
    // B starts only under the render lock with no refresh pending (lookAheadMayRun, stepBackgroundSectionBuild): it
    // waits for the one in flight to finish.
    s.finishAsync();
    const bool needsHost = s.d.fastRefreshNeedsHostFrame();
    const bool seedRed = needsHost && !s.lendsPsramArena() && s.d.secondaryHoldsFrameOnScreen();
    const bool through = arg % 3 == 0 && (!needsHost || (!s.lendsPsramArena() && seedRed));
    const bool a3 = keepsQuietLends();
    size_t size = 0;
    uint8_t* lent = nullptr;
#if SIM_HAS_SCRATCH_LEND
    if (a3) lent = s.halLendScratch(true, &size);
#endif
    if (!a3) {
      if (seedRed) s.halSyncRed();
      lent = s.halBorrow(&size);
    }
    if (!lent) return;
    std::memset(lent, 0x55, size);
    const bool fastDiff = through && needsHost && s.app != App::Target;
    // A build-through draws the pages turned to while it runs: none when it finishes before the next turn, as it often
    // does on a chapter's last page (backgroundDrewWhileLent_).
    const int pages = through ? (arg / 3) % 3 : 0;
    if (through) {
      if (fastDiff) s.d.setSingleBufferFastDiff(true);
      for (int i = 0; i < pages; ++i) {
        s.draw(fresh(arg));
        s.displayBuffer(Mode::Fast, "build-through page");
      }
    }
#if SIM_HAS_SCRATCH_LEND
    if (a3) s.halEndScratchLend(pages == 0);
#endif
    if (!a3) s.halReturn();
    if (fastDiff) s.d.setSingleBufferFastDiff(false);
#endif
  }

  bool supported(OpKind k) {
    switch (k) {
      case OpKind::GrayPass:
      case OpKind::PictureGray:
      case OpKind::GrayAbortLsb:
      case OpKind::GrayAbortMsb:
      case OpKind::GrayOverFrame:
        return s.grayOverlaySupported();
      case OpKind::OnePassPage:
        return s.d.composesOnePassText();
      case OpKind::GrayFramePage:
        return s.d.supportsGrayFrame();
      case OpKind::IdlePowerOff:
      case OpKind::TurnPowered:
      case OpKind::LostScan:
        return s.m.chipDriven() != nullptr;
#if !SIM_DUAL
      case OpKind::LendBuildPageGray:
      case OpKind::LendSearchStep:
      case OpKind::LendScreen:
      case OpKind::GlyphLendPage:
      case OpKind::ReleaseSession:
      case OpKind::QuietRelease:
      case OpKind::LendDuringRefresh:
      case OpKind::StandingLend:
      case OpKind::ReaderLend:
      case OpKind::BackgroundBorrow:
        return false;
#endif
      default:
        return true;
    }
  }

  void run(const Op& op) {
    ++s.step;
    if (s.trace) std::printf("    [%d] %s\n", s.step, name(op.kind));
    if (!supported(op.kind)) return;
    switch (op.kind) {
      case OpKind::PowerDownOn:
        s.turnOff = true;
        break;
      case OpKind::PageFast:
        s.draw(fresh(op.arg));
        s.displayBuffer(Mode::Fast);
        break;
      case OpKind::PageHalf:
        s.draw(fresh(op.arg));
        s.displayBuffer(Mode::Half);
        break;
      case OpKind::PageFull:
        s.draw(fresh(op.arg));
        s.displayBuffer(Mode::Full);
        break;
      case OpKind::PageFastAsync:
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast);
        s.finishAsync();
        break;
      case OpKind::PageFastDeferred:
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast);
        break;
      case OpKind::RenderedPage:
        prewarmLend();
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast);
        s.finishAsync();
        break;
      case OpKind::GrayPass:
        s.grayPassSequential(0);
        break;
      case OpKind::PictureGray: {
        Bytes p = fresh(op.arg), lsb, msb;
        s.grayPlanes(p, lsb, msb);
        s.addPicture(p, lsb, msb, op.arg);
        s.draw(p);
        s.triggerAsync(Mode::Fast);
        s.finishAsync();
        s.grayPassWith(lsb, msb, 0);
        break;
      }
      case OpKind::GrayAbortLsb:
        s.grayPassSequential(1);
        break;
      case OpKind::GrayAbortMsb:
        s.grayPassSequential(2);
        break;
      case OpKind::GrayOverFrame:
        s.grayPassOverFrame(false);
        break;
      case OpKind::OnePassPage: {
        const Bytes p = fresh(op.arg);
        s.clear();
        if (!s.onePassPage(p, Mode::Fast)) {  // "the caller then shows the page and its gray the two-pass way"
          s.draw(p);
          s.triggerAsync(Mode::Fast);
          s.finishAsync();
          if (s.grayOverlaySupported()) s.grayPassSequential(0);
        }
        break;
      }
      case OpKind::GrayFramePage:
        s.grayFramePage(fresh(op.arg), Mode::Fast, (op.arg & 1) != 0);
        break;
      case OpKind::Overlay:
        if (!s.shownKnown) break;
        overlayBase("overlay base");
        s.drawBox(op.arg);
        s.displayBuffer(Mode::Fast, "overlay push");
        break;
      case OpKind::LendBuildPageGray:
      case OpKind::LendSearchStep:
        lendPageStays(true, 0x5A);
        break;
      case OpKind::LendScreen:
        lendScreen(op.arg);
        break;
      case OpKind::GlyphLendPage:
        glyphLendPage(op.arg);
        break;
      case OpKind::ReleaseSession:
        releaseSession(op.arg);
        break;
      case OpKind::QuietRelease:
        quietRelease(op.arg);
        break;
      case OpKind::LendDuringRefresh:
        lendDuringRefresh(op.arg);
        break;
      case OpKind::StandingLend:
        standingLend(op.arg);
        break;
      case OpKind::SeedRed:
        s.halSyncRed();
        break;
      case OpKind::InvertToggle:
        s.halSetInverted(!s.d.isInverted());
        s.draw(fresh(op.arg));
        s.displayBuffer(Mode::Half);
        break;
      case OpKind::ReaderLend:
        readerLend(op.arg);
        break;
      case OpKind::BackgroundBorrow:
        backgroundBorrow(op.arg);
        break;
      case OpKind::ImagePage:
        imageWarmLend();
        prewarmLend();
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast);
        s.finishAsync();
        break;
      case OpKind::RestedFrame:
        if (!s.shownKnown) break;
        overlayBase("rested base");
        s.requestPanelSync();
        s.displayBuffer(Mode::Half, "rested push");
        break;
      case OpKind::RestedPage:
        s.requestPanelSync();
        prewarmLend();
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Half, "rested page");
        s.finishAsync();
        break;
      case OpKind::IdlePowerOff:
        s.idlePowerOff();
        break;
      case OpKind::TurnPowered:
        s.beginPanelPowerOn();
        if (op.arg % 2 != 0) break;
        prewarmLend();
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast);
        s.finishAsync();
        break;
      case OpKind::LostScan:
        s.finishAsync();
        s.m.chipDriven()->finish();  // what is still under way is not the scan that fails
        s.m.chipDriven()->fail(ChipDriven::Fault::Scan, 1);
        s.draw(fresh(op.arg));
        s.triggerAsync(Mode::Fast, "a page whose first scan broke off");
        s.finishAsync();
        s.m.chipDriven()->fail(ChipDriven::Fault::Scan, 0);
        break;
      case OpKind::Count:
        break;
    }
  }

 private:
  // The base of a draw over what is shown. Before A7: syncWriteBufferFromDisplayed(), and where there is no secondary
  // the caller's redraw (the old prepareFramebufferForCapture hook, idealised: the reader's redrew only a pre-render).
  // A7: restoreDisplayedFrame(), and where it says no the write buffer as it stands, which is wrong only where it is
  // not the frame on the glass. The target: "if (!restoreDisplayedFrame()) redraw", where the SDK has it.
  void overlayBase(const char* where) {
#if SIM_HAS_RESTORE_DISPLAYED_FRAME && SIM_DUAL
    if (s.app == App::A7 || s.app == App::A3) {
      s.d.restoreDisplayedFrame();
      const int wrong = countDiff(s.writeBuffer(), s.shown);
      if (wrong) s.flag(Violation::Kind::Overlay, wrong, where);
      return;
    }
    if (s.app == App::Target) {
      if (s.d.restoreDisplayedFrame()) {
        const int wrong = countDiff(s.writeBuffer(), s.shown);
        if (wrong) s.flag(Violation::Kind::Overlay, wrong, where);
      } else {
        s.draw(s.shown);
      }
      return;
    }
#endif
    s.syncWriteFromDisplayed(where);
    if (s.fb() && !s.halHasSecondaryOrSingle()) s.draw(s.shown);
  }
  // HomeActivity.cpp:172-193 and :470-478 (and FileBrowser, FinishedBook, Dictionary, FontSelection): sync, seed,
  // borrow, fast-diff on; redraws while lent; return, fast-diff off.
  void lendScreen(uint8_t arg) {
#if SIM_DUAL
#if SIM_HAS_SCRATCH_LEND
    if (s.app == App::Target) {
      size_t size = 0;
      uint8_t* lent = s.halLendScratch(true, &size);
      if (!lent) return;
      for (int i = 0; i < 1 + arg % 2; ++i) {
        s.draw(fresh(arg));
        s.displayBuffer(Mode::Fast, "push while lent");
      }
      s.halEndScratchLend(true);
      return;
    }
#endif
    s.syncWriteFromDisplayed("lend preamble");
    s.halSyncRed();
    size_t size = 0;
    uint8_t* lent = s.halBorrow(&size);
    if (!lent) return;
    s.d.setSingleBufferFastDiff(true);
    std::memset(lent, 0x11, size);
    for (int i = 0; i < 1 + arg % 2; ++i) {
      s.draw(fresh(arg));
      s.displayBuffer(Mode::Fast, "push while lent");
    }
    s.halReturn();
    s.d.setSingleBufferFastDiff(false);
#endif
  }
  // ActivityManager.cpp:200-205 opens the scope; the first glyph miss lends (SdCardFontSystem.cpp:106-128: seed,
  // borrow, fast-diff on); GfxRenderer's before-push hook gives it back (:72-77, :768); then the push.
  void glyphLendPage(uint8_t arg) {
#if SIM_DUAL
    s.clear();
#if SIM_HAS_SCRATCH_LEND
    if (s.app == App::Target) {
      size_t size = 0;
      uint8_t* lent = s.halLendScratch(false, &size);
      if (lent) std::memset(lent, 0x77, size);
      s.draw(fresh(arg));
      if (lent) s.halEndScratchLend(false);
      s.displayBuffer(Mode::Fast, "glyph-lend push");
      return;
    }
#endif
    if (s.halHasSecondary()) {
      s.halSyncRed();
      size_t size = 0;
      uint8_t* lent = s.halBorrow(&size);
      if (lent) {
        s.d.setSingleBufferFastDiff(true);
        std::memset(lent, 0x77, size);
        s.draw(fresh(arg));
        s.halReturn();
        s.d.setSingleBufferFastDiff(false);
        s.displayBuffer(Mode::Fast, "glyph-lend push");
        return;
      }
    }
    s.draw(fresh(arg));
    s.displayBuffer(Mode::Fast, "glyph-lend push");
#endif
  }
  // NetworkMemoryTrim.cpp:27-30 / SerialTransferActivity.cpp:78-80: seed, release, fast-diff on; pushes; realloc.
  void releaseSession(uint8_t arg) {
#if SIM_DUAL
    if (s.app != App::Target) s.halSyncRed();
    if (!s.halRelease()) return;
    if (s.app != App::Target) s.d.setSingleBufferFastDiff(true);
    for (int i = 0; i < 1 + arg % 2; ++i) {
      s.draw(fresh(arg));
      s.displayBuffer(Mode::Fast, "push while released");
    }
    s.halRealloc();
    if (s.app != App::Target) s.d.setSingleBufferFastDiff(false);
#endif
  }
  // EpubReaderActivity's second try with the buffer released: no seed from the app, as the HAL and the SDK keep the
  // frame on the glass (HalDisplay::releaseSecondaryBuffer). A page staged in the write buffer before it is given up.
  void quietRelease(uint8_t arg) {
#if SIM_DUAL
    if (!s.halRelease()) return;
    if (s.app != App::Target) s.d.setSingleBufferFastDiff(true);
    if (arg % 2 != 0) {  // it did not come back at once: asked for again at each render
      s.draw(fresh(arg));
      s.displayBuffer(Mode::Fast, "page without the buffer");
    }
    s.halRealloc();
    if (s.app != App::Target) s.d.setSingleBufferFastDiff(false);
#endif
  }
  // ReaderActivity.cpp:1004-1082 with indexWhilePopupPaints: the popup goes out async; the write buffer is synced
  // and the block lent during the refresh; at the first progress step the refresh is finished, RED seeded from the
  // popup, the write buffer synced, the bar drawn, FAST; at the end the lend goes back.
  void lendDuringRefresh(uint8_t arg) {
#if SIM_DUAL
    if (!s.shownKnown || !s.fb()) return;
    s.syncWriteFromDisplayed("popup base");
    if (s.writeBuffer() != s.shown) s.draw(s.shown);
    s.drawBox(arg);
    // IndexingPopupGate::firstOpenLend (IndexingPopupGate.h:97-103): Blocking without an async refresh (Dark Mode,
    // FreeInkDisplay::supportsAsyncRefresh) or without a secondary; else the arena, else the lend during the refresh.
    const bool whilePainting = s.d.supportsAsyncRefresh() && s.halHasSecondary();
    const bool duringRefresh = whilePainting && !s.lendsPsramArena();
    if (whilePainting)
      s.triggerAsync(Mode::Fast, "popup async");
    else
      s.displayBuffer(Mode::Fast, "popup");
    size_t size = 0;
    uint8_t* lent = nullptr;
    if (s.halHasSecondary()) {  // :1043
      s.syncWriteFromDisplayed("first-open sync");
      if (!whilePainting) s.halSyncRed();  // :1053
      lent = duringRefresh ? s.halBorrowDuringRefresh(&size) : s.halBorrow(&size);
      if (lent) {
        s.d.setSingleBufferFastDiff(true);
        std::memset(lent, 0x44, size);
      }
    }
    // onBuildProgress (:1002-1013)
    const bool painting = s.d.isRefreshPending();
    s.finishAsync();
    if (painting && duringRefresh) s.halSyncRed();
    s.syncWriteFromDisplayed("progress base");
    s.drawBox(uint8_t(arg + 1));
    s.displayBuffer(Mode::Fast, "progress push");
    // :1074-1082
    if (whilePainting) {
      s.finishAsync();
      s.halSyncRed();
    }
    if (lent) {
      s.halReturn();
      s.d.setSingleBufferFastDiff(false);
    }
#endif
  }
  // BleRadio.cpp:186-203 and :234-241.
  void standingLend(uint8_t arg) {
#if SIM_DUAL
    s.syncWriteFromDisplayed("standing lend base");
    s.halSyncRed();
    size_t size = 0;
    uint8_t* lent = s.halLendStanding(&size);
    if (!lent) return;
    s.d.setSingleBufferFastDiff(true);
    std::memset(lent, 0x22, size);
    for (int i = 0; i < 1 + arg % 3; ++i) {
      s.draw(fresh(arg));
      s.displayBuffer(Mode::Fast, "push while lent");
    }
    s.d.setSingleBufferFastDiff(false);
    s.halEndStanding();
#endif
  }
};

struct Outcome {
  bool failed = false;
  Violation first{Violation::Kind::Glass, 0, 0, ""};
  int hard = 0, soft = 0;
  Sim::Stats stats;
};

inline Outcome runSeq(const BoardFactory& make, App app, const Seq& seq, bool trace = false) {
  auto board = make();
  board->prepare();
  Sim s(*board, app);
  s.trace = trace;
  Runner r(s);
  // Every walk starts from a shown page, as a device does after boot.
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  for (const auto& op : seq) r.run(op);
  s.finishAsync();
  Outcome o;
  for (const auto& v : s.violations) {
    if (v.kind == Violation::Kind::GrayLeft) {
      ++o.soft;
      continue;
    }
    if (!o.hard) o.first = v;
    ++o.hard;
  }
  o.failed = o.hard > 0;
  o.stats = s.stats;
  return o;
}

inline Seq randomSeq(Runner& probe, std::mt19937& rng, int length) {
  std::vector<OpKind> kinds;
  for (int k = 0; k < int(OpKind::Count); ++k)
    if (inWalks(OpKind(k)) && probe.supported(OpKind(k))) kinds.push_back(OpKind(k));
  Seq seq;
  for (int i = 0; i < length; ++i) seq.push_back({kinds[rng() % kinds.size()], uint8_t(rng() % 251)});
  return seq;
}

// Greedy shrink: drop operations while the walk still fails with the same kind of first violation.
inline Seq shrink(const BoardFactory& make, App app, Seq seq, Violation::Kind kind) {
  auto stillFails = [&](const Seq& candidate) {
    const Outcome o = runSeq(make, app, candidate);
    return o.failed && o.first.kind == kind;
  };
  // Nothing after the first violation matters.
  {
    const Outcome o = runSeq(make, app, seq);
    if (o.failed && o.first.step > 0 && size_t(o.first.step) < seq.size()) seq.resize(size_t(o.first.step));
  }
  for (size_t chunk = seq.size() / 2; chunk >= 1; chunk /= 2) {
    for (size_t at = 0; at + chunk <= seq.size();) {
      Seq candidate(seq.begin(), seq.begin() + at);
      candidate.insert(candidate.end(), seq.begin() + at + chunk, seq.end());
      if (stillFails(candidate))
        seq = candidate;
      else
        at += chunk;
    }
    if (chunk == 1) break;
  }
  return seq;
}

}  // namespace sim
