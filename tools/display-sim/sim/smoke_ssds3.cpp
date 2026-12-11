// Smoke and acceptance runs for the Solomon controllers on the S3 boards other than the Picco (boards/SsdS3.h).
// Per board:
//  1  HALF page, FAST, FAST async + finish, gray pass, FAST, FAST, inversion on + page + inversion off + page
//  2a after the gray waveform, cleanupGrayscaleBuffers(bytes of another page), then a FAST page   (negative test)
//  2b the same with cleanupGrayscaleBuffers(nullptr)                                              (negative test)
//  3  the arena-allocation-failure fallback: A HALF, B FAST, the facade's secondary borrowed, scribbled on and
//     returned, gray pass, C FAST; 3n is the same without the gray pass
//  4  FULL, syncRedRamFromFrameBuffer, the reader's refresh flag around pages and the app's gray pass
//  5  (no app call site reaches it) the on-panel text pass that only displayGrayscaleBase(Overlay) starts
//  6  (no app call site reaches it) displayWindow
// The exit status counts C1..C4 in runs 1 and 3. On the sticky flavour the program runs itself a second time with
// SIM_STICKY=ssd2677 (boards/SsdS3.h).
#include <cstdlib>
#include <string>

#include "Sim.h"
#include "boards/SsdS3.h"
using namespace sim;

static std::string counts(const Sim& s) {
  int n[5] = {};
  for (const auto& v : s.violations) ++n[int(v.kind)];
  char b[96];
  std::snprintf(b, sizeof b, "C1 %d C2 %d C3 %d C4 %d C5 %d", n[0], n[1], n[2], n[3], n[4]);
  return b;
}
static int report(const char* run, Sim& s) {
  for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
  std::printf("RESULT %-22s run %-3s %s | diff %u clean %u gray %u promoted %u plane writes %u unknown %u\n",
              s.board.id.c_str(), run, counts(s).c_str(), s.stats.differential, s.stats.clean, s.stats.gray,
              s.stats.promoted, s.stats.planeWrites, s.m.unknownWaveforms);
  return s.failed(false) ? 1 : 0;
}
// The gray pass up to the waveform: renderGrayscalePlanesSequential without its cleanup.
static void grayUpToWaveform(Sim& s) {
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

int main(int, char** argv) {
  int bad = 0;
  for (size_t b = 0; b < boardRegistry().size(); ++b) {
    auto make = [&] {
      auto board = boardRegistry()[b]();
      board->prepare();
      return board;
    };
    {
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s (%s) %dx%d, driver %s, run 1\n", board->id.c_str(), board->title.c_str(), s.W, s.H,
                  s.d._driver->controllerName());
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(3));
      s.triggerAsync(Mode::Fast);
      s.finishAsync();
      if (s.grayOverlaySupported())
        s.grayPassSequential(0);
      else
        std::printf("   no overlay gray on this board\n");
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(5));
      s.displayBuffer(Mode::Fast);
      s.halSetInverted(true);
      s.draw(s.page(6));
      s.displayBuffer(Mode::Fast);
      s.halSetInverted(false);
      s.draw(s.page(7));
      s.displayBuffer(Mode::Fast);
      bad += report("1", s);
    }
    for (int variant = 0; variant < 2; ++variant) {
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s run 2%c: cleanupGrayscaleBuffers(%s)\n", board->id.c_str(), variant ? 'b' : 'a',
                  variant ? "nullptr" : "another page");
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      if (s.grayOverlaySupported()) {
        grayUpToWaveform(s);
        const Bytes other = s.page(99);
        s.d.cleanupGrayscaleBuffers(variant ? nullptr : other.data());
        s.settle("cleanupGrayscaleBuffers", false);
      }
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      report(variant ? "2b" : "2a", s);
    }
    for (int variant = 0; variant < 2; ++variant) {
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s run 3%s: the facade's secondary lent and scribbled on%s\n", board->id.c_str(),
                  variant ? "n" : "", variant ? ", no gray pass" : "");
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      const Bytes onGlass = s.shown;
#if SIM_DUAL
      size_t size = 0;
      uint8_t* lent = s.d.borrowSecondaryBuffer(&size);
      s.settle("borrowSecondaryBuffer", false);
      if (lent) std::memset(lent, 0x5A, size);
      const bool back = s.d.returnSecondaryBuffer();
      s.settle("returnSecondaryBuffer", false);
      std::printf("   borrowed %s, %u bytes, returned %d; displayedFrame() %s\n", lent ? "a block" : "nothing",
                  unsigned(size), int(back), s.d.displayedFrame() ? "non-null" : "null");
#endif
      if (!variant && s.grayOverlaySupported()) s.grayPassSequential(0);
      if (auto* ssd = dynamic_cast<Ssd1677Model*>(&s.m))
        std::printf("   before page 3: RED differs from the page on glass in %d px\n",
                    countDiff(ssd->redRam(), onGlass));
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      if (!variant)
        bad += report("3", s);
      else
        report("3n", s);
    }
    {
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s run 4: FULL, seeded RED, the reader's refresh flag around pages and a gray pass\n",
                  board->id.c_str());
      s.draw(s.page(1));
      s.displayBuffer(Mode::Full);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.halSyncRed();  // HalDisplay::syncRedRamFromFrameBuffer -> seedPreviousFrame where the FAST needs the host frame
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      // ReaderRefreshScope (ReaderUtils.h:94-95) around reader pages, with the app's gray pass.
      s.d.setReaderRefresh(true);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      std::printf("   reader refresh on: overlay base %s\n",
                  s.d.grayscaleCapabilities().base == freeink::GrayscaleBase::Combined ? "combined" : "separate");
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      s.draw(s.page(5));
      s.displayBuffer(Mode::Fast);
      s.d.setReaderRefresh(false);
      s.draw(s.page(6));
      s.displayBuffer(Mode::Fast);
      report("4", s);
    }
    {
      // The on-panel text pass: only displayGrayscaleBase(Overlay) starts it, which no app call site does
      // (lib/hal/HalDisplay.cpp:719 passes Absolute). Driven by hand, so the facade's buffers follow no app protocol:
      // what is read here is the stream (which planes cleanupGrayscaleBuffers(bw) writes), not the later pages.
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s run 5 (not reachable from the app): on-panel text pass\n", board->id.c_str());
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.d.setReaderRefresh(true);
      if (s.grayOverlaySupported()) {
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
        const unsigned before = s.m.planeWrites;
        s.d.cleanupGrayscaleBuffers(other.data());
        s.settle("cleanupGrayscaleBuffers(another page)", false);
        std::printf("   cleanupGrayscaleBuffers(another page) wrote %u planes\n", s.m.planeWrites - before);
        s.draw(s.page(7));
        s.displayBuffer(Mode::Fast);
        s.d.setReaderRefresh(false);
        s.draw(s.page(8));
        s.displayBuffer(Mode::Fast);
      }
      report("5", s);
    }
    {
      // GfxRenderer::displayWindow (GfxRenderer.cpp:2801-2839) has no caller in src/: the driver path alone.
      auto board = make();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s run 6 (not reachable from the app): displayWindow over a popup box\n", board->id.c_str());
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(2));  // after the swap the write buffer holds the frame from two refreshes ago
      s.drawBox(3);
      s.shown = s.writeBuffer();
      s.d.displayWindow(0, 32, 240, 160, false);
      s.settle("displayWindow", false);
      s.checkGlass("displayWindow", false);
      report("6", s);
    }
  }
#if SIM_FLAVOUR_STICKY
  if (!std::getenv("SIM_STICKY")) {
    std::fflush(stdout);
    putenv(const_cast<char*>("SIM_STICKY=ssd2677"));
    std::string self = argv[0];
    for (auto& c : self)
      if (c == '/') c = '\\';
    bad += std::system(("\"" + self + "\"").c_str()) != 0;
  }
#endif
  std::printf("exit %d\n", bad != 0);
  return bad != 0;
}
