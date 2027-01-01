// Smoke test for the LilyGo T5S3 with LovyanGFX (flavour lilygo_lgfx). Like sim/smoke.cpp, with only this board:
//   python run_sim.py --tag t5s3 --flavour lilygo_lgfx --test sim/smoke_t5s3.cpp
// Case 1 is the acceptance sequence; cases 2a-2c and 3 are the negative tests the family brief asks for.
#include "Sim.h"
#include "boards/T5S3.h"
using namespace sim;

namespace {

int summary(Sim& s, const char* what) {
  int byKind[5] = {0, 0, 0, 0, 0};
  for (const auto& v : s.violations) ++byKind[int(v.kind)];
  for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
  std::printf(
      "   %s: C1 %d  C2 %d  C3 %d  C4 %d  C5(soft) %d | diff %u clean %u gray %u promoted %u canvas pushes %u\n", what,
      byKind[0], byKind[1], byKind[2], byKind[3], byKind[4], s.stats.differential, s.stats.clean, s.stats.gray,
      s.stats.promoted, s.stats.planeWrites);
  return byKind[0] + byKind[1] + byKind[2] + byKind[3];
}

// GfxRenderer::renderGrayscalePlanesSequential up to and including displayGrayBuffer (Sim::grayPassSequential without
// its cleanup), for the page on the glass.
void grayPassUntilDisplayed(Sim& s) {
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
  s.checkGlass("displayGrayBuffer", false);
}

struct Case {
  std::unique_ptr<Board> board;
  std::unique_ptr<Sim> sim;
  explicit Case(const char* name) {
    board = boardRegistry().front()();
    board->prepare();
    sim = std::make_unique<Sim>(*board, App::PreA0);
    sim->trace = true;
    std::printf("== %s: %s (%s) %dx%d, driver %s\n", name, board->id.c_str(), board->title.c_str(), sim->W, sim->H,
                sim->d._driver ? sim->d._driver->controllerName() : "none");
  }
};

}  // namespace

int main() {
  if (boardRegistry().empty()) {
    std::printf("no board registered: build with --flavour lilygo\n");
    return 2;
  }
  int hard = 0;

  {  // 1: the acceptance sequence
    Case c("1 pages, async, gray frame, gray pass, inversion");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(3));
    s.triggerAsync(Mode::Fast);
    s.finishAsync();
    s.grayFramePage(s.page(4), Mode::Fast, false);
    s.draw(s.page(5));
    s.displayBuffer(Mode::Fast);
    if (s.grayOverlaySupported()) s.grayPassSequential(0);
    s.draw(s.page(6));
    s.displayBuffer(Mode::Fast);
    s.halSetInverted(true);
    s.draw(s.page(7));
    s.displayBuffer(Mode::Fast);
    s.halSetInverted(false);
    s.draw(s.page(8));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 1");
  }
  {  // 1b: the same pushes under the clean bank, and the deferred gray frame
    Case c("1b HALF after HALF, gray pass on a HALF base, deferred gray frame, FULL");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Half);
    if (s.grayOverlaySupported()) s.grayPassSequential(0);
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    s.grayFramePage(s.page(4), Mode::Fast, true);
    s.finishAsync();
    s.grayFramePage(s.page(5), Mode::Half, false);
    s.draw(s.page(6));
    s.displayBuffer(Mode::Full);
    s.draw(s.page(7));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 1b");
  }
  {  // 2a: cleanup with another page's bytes after a displayed gray pass
    Case c("2a gray pass, cleanupGrayscaleBuffers(other page), FAST page");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    grayPassUntilDisplayed(s);
    Bytes other = s.page(77);
    s.d.cleanupGrayscaleBuffers(other.data());
    s.settle("cleanupGrayscaleBuffers(other page)", false);
    s.checkGlass("after cleanup(other page)", false);
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(4));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 2a");
  }
  {  // 2b: cleanup with no frame
    Case c("2b gray pass, cleanupGrayscaleBuffers(nullptr), FAST page");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    grayPassUntilDisplayed(s);
    s.d.cleanupGrayscaleBuffers(nullptr);
    s.settle("cleanupGrayscaleBuffers(nullptr)", false);
    s.checkGlass("after cleanup(nullptr)", false);
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(4));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 2b");
  }
  int expected2c = 0;
  {  // 2c: where the canvas does matter: a second gray pass with no base push between (overlayCanvasGray reads the
     // canvas as the base, LgfxEpdDriver.cpp:257-280, :911-935). Violations here are the driver's behaviour.
    Case c("2c gray pass, cleanup(other page), gray pass again with no base push");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    grayPassUntilDisplayed(s);
    Bytes other = s.page(77);
    s.d.cleanupGrayscaleBuffers(other.data());
    s.settle("cleanupGrayscaleBuffers(other page)", false);
    grayPassUntilDisplayed(s);
    expected2c = summary(s, "case 2c (violations expected)");
    s.violations.clear();
    s.d.cleanupGrayscaleBuffers(nullptr);
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 2c, the FAST page after");
  }
  int expected3 = 0;
  {  // 3: the secondary lent although the board keeps it (the arena was not available), then an overlay
    Case c("3 secondary lent and scribbled, overlay sync, FAST page");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    size_t size = 0;
    uint8_t* lent = s.d.borrowSecondaryBuffer(&size);
    s.settle("borrowSecondaryBuffer", false);
    std::printf("      borrowSecondaryBuffer: %s, %u bytes\n", lent ? "lent" : "refused", unsigned(size));
    if (lent) {
      for (size_t i = 0; i < size; ++i) lent[i] = uint8_t(i * 37 + 11);
      const bool back = s.d.returnSecondaryBuffer();
      s.settle("returnSecondaryBuffer", false);
      std::printf("      returnSecondaryBuffer: %s\n", back ? "ok" : "failed");
    }
    s.syncWriteFromDisplayed("overlay");
    expected3 = summary(s, "case 3 up to the overlay sync (C3 expected)");
    s.violations.clear();
    s.drawBox(3);
    s.displayBuffer(Mode::Fast, "overlay push");
    const int overlay = summary(s, "case 3, the overlay push (glass = the frame pushed)");
    s.violations.clear();
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    hard += overlay + summary(s, "case 3, FAST page C");
  }
  {  // 4: the 8-bit gray canvas (a picture), then a page
    Case c("4 gray-8 canvas under the clean bank, FAST page");
    Sim& s = *c.sim;
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    uint16_t stride = 0;
    if (uint8_t* canvas = s.d.borrowGray8Canvas(&stride)) {
      for (int y = 0; y < s.H; ++y)
        for (int x = 0; x < s.W; ++x) canvas[size_t(y) * stride + x] = uint8_t((x * 255) / (s.W - 1));
      const bool shown = s.d.displayGray8Canvas(toSdk(Mode::Half), false);
      s.settle("displayGray8Canvas", false);
      std::printf("      displayGray8Canvas: %s, %d levels\n", shown ? "shown" : "refused", int(s.d.grayLevels()));
    } else {
      std::printf("      borrowGray8Canvas: refused\n");
    }
    s.violations.clear();  // the harness has no expectation for a picture
    s.draw(s.page(3));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(4));
    s.displayBuffer(Mode::Fast);
    hard += summary(s, "case 4, the pages after the picture");
  }
  std::printf("== hard violations outside the expected ones: %d (2c expected %d, 3 expected %d)\n", hard, expected2c,
              expected3);
  return hard != 0;
}
