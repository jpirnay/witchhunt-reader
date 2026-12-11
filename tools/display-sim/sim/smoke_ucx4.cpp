// Smoke and acceptance runs for the UltraChip X4-family boards (boards/X4UltraChip.h). Three cases per board, each
// on a cold driver:
//  1  the reader's ordinary sequence: HALF, FAST, FAST async, a gray pass, FASTs, a one-pass page where the driver
//     has one, Dark Mode on and off. Expected clean.
//  2  the stale-baseline negative test (a driver takes a non-null bw as the glass): after a gray pass,
//  cleanupGrayscaleBuffers() is told a page
//     that is not on the glass, then a FAST follows. 2n is the same with nullptr.
//  3  the #1067 shape, boards that lend the secondary buffer only: a lend scribbles the displayed-frame copy, a gray
//     pass cleans up from it, a FAST follows.
#include "Sim.h"
#include "boards/X4UltraChip.h"
using namespace sim;

namespace {
struct Counts {
  int n[5] = {};
  long px[5] = {};
};
Counts countFrom(const Sim& s, size_t from) {
  Counts c;
  for (size_t i = from; i < s.violations.size(); ++i) {
    ++c.n[int(s.violations[i].kind)];
    c.px[int(s.violations[i].kind)] += s.violations[i].pixels;
  }
  return c;
}
void report(const char* what, const Sim& s, size_t from = 0) {
  const Counts c = countFrom(s, from);
  std::printf(
      "   %-28s C1 %d (%ld px)  C2 %d (%ld px)  C3 %d  C4 %d  C5 %d (%ld px) | diff %u clean %u gray %u promoted %u "
      "plane writes %u unknown waveforms %u\n",
      what, c.n[0], c.px[0], c.n[1], c.px[1], c.n[2], c.n[3], c.n[4], c.px[4], s.stats.differential, s.stats.clean,
      s.stats.gray, s.stats.promoted, s.stats.planeWrites, s.m.unknownWaveforms);
  for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
}
// The planes of the page on glass, sent and shown; the cleanup is left to the caller.
void grayWithoutCleanup(Sim& s) {
  Bytes lsb, msb;
  s.grayPlanes(s.shown, lsb, msb);
  s.clear(0x00);
  s.draw(lsb);
  s.d.copyGrayscaleLsbBuffers(s.fb());
  s.settle("copyGrayscaleLsbBuffers", false);
  s.clear(0x00);
  s.draw(msb);
  s.d.copyGrayscaleMsbBuffers(s.fb());
  s.settle("copyGrayscaleMsbBuffers", false);
  s.d.displayGrayBuffer(false);
  s.settle("displayGrayBuffer", false);
}

bool ordinary(Board& board, bool trace) {
  board.prepare();
  Sim s(board, App::PreA0);
  s.trace = trace;
  std::printf(" 1 ordinary sequence\n");
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  s.draw(s.page(2));
  s.displayBuffer(Mode::Fast);
  s.draw(s.page(3));
  s.triggerAsync(Mode::Fast);
  s.finishAsync();
  const bool gray = s.grayOverlaySupported();
  if (gray) s.grayPassSequential(0);
  s.draw(s.page(4));
  s.displayBuffer(Mode::Fast);
  s.draw(s.page(5));
  s.displayBuffer(Mode::Fast);
  // EpubReaderActivity: ReaderRefreshScope and OnePassTextScope (ReaderUtils.h:84-95) around the page.
  s.d.setReaderRefresh(true);
  s.d.setOnePassText(true);
  const bool onePass = s.onePassPage(s.page(6), Mode::Fast);
  bool grayFrame = false;
  if (!onePass && s.d.supportsGrayFrame()) {
    s.grayFramePage(s.page(6), Mode::Fast, false);
    grayFrame = true;
  }
  if (onePass || grayFrame) {
    s.draw(s.page(7));
    s.displayBuffer(Mode::Fast);
    if (s.d.supportsGrayFrame()) {
      s.grayFramePage(s.page(8), Mode::Fast, true);
      s.finishAsync();
    }
    s.draw(s.page(9));
    s.displayBuffer(Mode::Fast);
  }
  s.d.setOnePassText(false);
  s.d.setReaderRefresh(false);
  s.draw(s.page(10));
  s.displayBuffer(Mode::Fast);
  s.halSetInverted(true);
  s.draw(s.page(11));
  s.displayBuffer(Mode::Fast);
  s.draw(s.page(12));
  s.displayBuffer(Mode::Fast);
  s.halSetInverted(false);
  s.draw(s.page(13));
  s.displayBuffer(Mode::Fast);
  s.draw(s.page(14));
  s.displayBuffer(Mode::Fast);
  std::printf("   gray overlay %s, one-pass mask %s, single-push gray frame %s\n", gray ? "yes" : "no",
              onePass ? "yes" : "no", grayFrame || (onePass && s.d.supportsGrayFrame()) ? "yes" : "no");
  report("1 ordinary", s);
  return s.failed(false);
}

void staleCleanup(Board& board, bool trace, bool withNull) {
  board.prepare();
  Sim s(board, App::PreA0);
  s.trace = trace;
  std::printf(" %s\n",
              withNull ? "2n gray pass, cleanup(nullptr), FAST" : "2 gray pass, cleanup(a page not on glass), FAST");
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  s.draw(s.page(2));
  s.displayBuffer(Mode::Fast);
  if (!s.grayOverlaySupported()) {
    std::printf("   no gray overlay\n");
    return;
  }
  grayWithoutCleanup(s);
  const size_t mark = s.violations.size();
  const Bytes stale = s.page(77);
  s.d.cleanupGrayscaleBuffers(withNull ? nullptr : stale.data());
  s.settle("cleanupGrayscaleBuffers", false);
  s.draw(s.page(3));
  s.displayBuffer(Mode::Fast);
  report(withNull ? "2n after cleanup(nullptr)" : "2 after cleanup(stale)", s, mark);
  const size_t mark2 = s.violations.size();
  s.draw(s.page(4));
  s.displayBuffer(Mode::Fast);
  report("  the FAST after that", s, mark2);
}

void lendThenGray(Board& board, bool trace) {
#if SIM_DUAL
  if (board.keepsSecondaryBuffer) {
    std::printf(" 3 not run: the board lends its PSRAM arena, never the secondary buffer\n");
    return;
  }
  board.prepare();
  Sim s(board, App::PreA0);
  s.trace = trace;
  std::printf(" 3 #1067 shape: HALF, FAST, lend + scribble + return, gray pass, FAST\n");
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  s.draw(s.page(2));
  s.displayBuffer(Mode::Fast);
  size_t size = 0;
  uint8_t* lent = s.halBorrow(&size);
  if (lent) std::memset(lent, 0x5A, size);
  const bool back = s.halReturn();
  std::printf("   lend %s (%u bytes), return %s\n", lent ? "granted" : "refused", unsigned(size),
              back ? "ok" : "refused");
  const size_t mark = s.violations.size();
  if (s.grayOverlaySupported()) s.grayPassSequential(0);
  report("3 gray pass after the lend", s, mark);
  const size_t mark2 = s.violations.size();
  s.draw(s.page(3));
  s.displayBuffer(Mode::Fast);
  report("3 the FAST after it", s, mark2);
  const size_t mark3 = s.violations.size();
  s.draw(s.page(4));
  s.displayBuffer(Mode::Fast);
  report("3 the FAST after that", s, mark3);
#else
  (void)board;
  (void)trace;
#endif
}
// 4  beyond the acceptance list: FULL, a window over a popup box (GfxRenderer::displayWindow), the gray pass under
//    ReaderRefreshScope, and the UC8279's on-panel text pass where the build carries it. Only
//    displayGrayscaleBase(Overlay) starts that pass and no app call site makes it (lib/hal/HalDisplay.cpp:719 passes
//    Absolute), so it is driven by hand to see what it would leave, with a cleanup that names another page.
void extras(Board& board, bool trace) {
  board.prepare();
  Sim s(board, App::PreA0);
  s.trace = trace;
  std::printf(" 4 extra: FULL, window, reader-refresh gray pass, on-panel text pass by hand\n");
  s.draw(s.page(1));
  s.displayBuffer(Mode::Full);
  s.draw(s.page(2));
  s.displayBuffer(Mode::Fast);
  s.draw(s.page(2));  // after the swap the write buffer holds the frame from two refreshes ago
  s.drawBox(3);
  s.shown = s.writeBuffer();
  s.d.displayWindow(0, 32, 240, 160, false);
  s.settle("displayWindow", false);
  s.checkGlass("displayWindow", false);
  s.draw(s.page(3));
  s.displayBuffer(Mode::Fast);
  report("4 window", s);
  size_t mark = s.violations.size();
  s.d.setReaderRefresh(true);
  s.draw(s.page(4));
  s.displayBuffer(Mode::Fast);
  const bool combined = s.d.grayscaleCapabilities().base == freeink::GrayscaleBase::Combined;
  std::printf("   reader refresh on: overlay base %s\n", combined ? "combined" : "separate");
  if (s.grayOverlaySupported()) s.grayPassSequential(0);
  s.draw(s.page(5));
  s.displayBuffer(Mode::Fast);
  report("4 reader-refresh gray pass", s, mark);
  mark = s.violations.size();
  if (combined) {
    const Bytes p6 = s.page(6);
    s.draw(p6);
    s.shown = p6;
    s.d.displayGrayscaleBase(freeink::FreeInkDisplay::FAST_REFRESH, false);
    s.settle("displayGrayscaleBase(Overlay)", false);
    Bytes lsb, msb;
    s.grayPlanes(p6, lsb, msb);
    s.d.copyGrayscaleLsbBuffers(lsb.data());
    s.d.copyGrayscaleMsbBuffers(msb.data());
    s.settle("copyGrayscale planes", false);
    s.d.displayGrayBuffer(false);
    s.settle("displayGrayBuffer (text pass)", false);
    s.checkGlass("text pass", false);
    const Bytes other = s.page(98);
    s.d.cleanupGrayscaleBuffers(other.data());
    s.settle("cleanupGrayscaleBuffers(another page)", false);
    s.draw(s.page(7));
    s.displayBuffer(Mode::Fast);
    s.d.setReaderRefresh(false);
    s.draw(s.page(8));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(9));
    s.displayBuffer(Mode::Fast);
    report("4 on-panel text pass", s, mark);
  }
}
}  // namespace

int main(int argc, char** argv) {
  const bool trace = !(argc > 1 && std::string(argv[1]) == "--quiet");
  int bad = 0;
  for (auto& make : boardRegistry()) {
    {
      auto board = make();
      std::printf("== %s (%s)%s\n", board->id.c_str(), board->title.c_str(), board->hasRun ? "" : " [never run here]");
      bad += ordinary(*board, trace);
    }
    {
      auto board = make();
      staleCleanup(*board, trace, false);
    }
    {
      auto board = make();
      staleCleanup(*board, trace, true);
    }
    {
      auto board = make();
      lendThenGray(*board, trace);
    }
    {
      auto board = make();
      extras(*board, trace);
    }
  }
  return bad != 0;
}
