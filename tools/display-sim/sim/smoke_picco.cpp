// Smoke test of the Picco family (flavour picco): every panel's board through the paths the app takes, then the two
// negative cases and the arena case of the family's brief. A case is one cold device.
//   SIM_PICCO_PROBE=yrd|depg|opm|se  which panel the driver's one probe of the process reads (boards/Picco.h).
#include "Sim.h"
#include "boards/Picco.h"
using namespace sim;

static int hardFailures = 0;

template <class Body>
static void run(const BoardFactory& make, const char* what, bool expectClean, Body body) {
  auto board = make();
  board->prepare();
  Sim s(*board, App::PreA0);
  s.trace = true;
  std::printf("== %s | %s | driver %s\n", board->id.c_str(), what,
              s.d._driver ? s.d._driver->controllerName() : "none");
  body(s);
  int k[5] = {};
  for (const auto& v : s.violations) ++k[int(v.kind)];
  for (const auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
  // The model's documented guesses (Picco.md's A-PICCO-1 and A-PICCO-3): named once, no longer counted as guessed.
  for (const auto& a : s.m.assumed) std::printf("   model assumes: %s\n", a.c_str());
  std::printf(
      "-- %s | %s | C1 %d C2 %d C3 %d C4 %d C5(soft) %d | diff %u clean %u gray %u promoted %u of %u FAST | plane "
      "writes %u | guessed waveforms %u\n",
      board->id.c_str(), what, k[0], k[1], k[2], k[3], k[4], s.stats.differential, s.stats.clean, s.stats.gray,
      s.stats.promoted, s.stats.fastAsked, s.stats.planeWrites, s.m.unknownWaveforms);
  if (expectClean && s.failed(false)) ++hardFailures;
}

static void push(Sim& s, unsigned seed, Mode mode) {
  s.draw(s.page(seed));
  s.displayBuffer(mode);
}

// GfxRenderer::renderGrayscalePlanesSequential up to its displayGrayBuffer(), as Sim::grayPassSequential sends it.
static void grayUpToDisplay(Sim& s) {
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

int main() {
  for (const auto& make : boardRegistry()) {
    // 1a. The acceptance sequence.
    run(make, "1a pages", true, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      s.draw(s.page(3));
      s.triggerAsync(Mode::Fast);
      s.finishAsync();
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      push(s, 4, Mode::Fast);
      push(s, 5, Mode::Fast);
      s.halSetInverted(true);
      push(s, 6, Mode::Fast);
      push(s, 7, Mode::Fast);  // a dark-background FAST over a dark page
      std::printf("   inverted: gray overlay %s\n", s.grayOverlaySupported() ? "offered" : "refused");
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      push(s, 11, Mode::Fast);
      s.halSetInverted(false);
      push(s, 8, Mode::Fast);
      push(s, 9, Mode::Full);
      push(s, 10, Mode::Fast);
    });
    // 1b. The reader: ReaderRefreshScope (ReaderUtils.h:94-95), its gray paths, then a menu over the page.
    run(make, "1b reader", true, [](Sim& s) {
      push(s, 1, Mode::Half);
      s.d.setReaderRefresh(true);
      push(s, 2, Mode::Fast);
      push(s, 3, Mode::Fast);
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      push(s, 4, Mode::Fast);
      if (s.grayOverlaySupported()) s.grayPassOverFrame(false);
      push(s, 5, Mode::Fast);
      s.d.setOnePassText(true);  // HalDisplay::setOnePassText: the reader's one-pass text setting
      std::printf("   one-pass text on: supportsGrayFrame %d composesOnePassText %d\n", int(s.d.supportsGrayFrame()),
                  int(s.d.composesOnePassText()));
      if (s.d.supportsGrayFrame()) {
        s.grayFramePage(s.page(6), Mode::Fast, false);
        s.grayFramePage(s.page(7), Mode::Fast, true);
        s.finishAsync();
        s.grayFramePage(s.page(8), Mode::Half, false);
        s.grayFramePage(s.page(9), Mode::Fast, false);
      }
      if (s.d.composesOnePassText()) {
        const bool one = s.onePassPage(s.page(10), Mode::Fast);
        std::printf("   onePassPage %d\n", int(one));
      }
      push(s, 11, Mode::Fast);
      s.d.setOnePassText(false);
      s.d.setReaderRefresh(false);
      push(s, 12, Mode::Fast);  // the first frame after a book page
      push(s, 13, Mode::Fast);
    });
    // 1c. displayWindow over a popup's box, and an aborted gray pass.
    run(make, "1c window, aborted gray", true, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      s.syncWriteFromDisplayed("popup");
      s.drawBox(3);
      s.shown = s.writeBuffer();
      s.shownInverted = false;
      s.d.displayWindow(0, 32, uint16_t(s.W), 160, false);
      s.settle("displayWindow", true);
      push(s, 3, Mode::Fast);
      if (s.grayOverlaySupported()) s.grayPassSequential(1);
      push(s, 4, Mode::Fast);
      if (s.grayOverlaySupported()) s.grayPassSequential(2);
      push(s, 5, Mode::Fast);
      push(s, 6, Mode::Fast);
    });
    // 1d. Absolute planes (HalDisplay::beginAbsoluteGrayPass, BmpViewerActivity.cpp:175-215): a picture whose two
    // planes are one B/W page, so every pixel is black (00) or white (11).
    run(make, "1d absolute planes", true, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      const Bytes picture = s.page(20);
      const bool began =
          s.d.displayGrayscaleBase(freeink::GrayscaleMode::Absolute, freeink::FreeInkDisplay::HALF_REFRESH, false);
      s.settle("beginAbsoluteGrayPass", false);
      std::printf("   absolute pass taken %d\n", int(began));
      if (began) {
        s.draw(picture);
        s.d.copyGrayscaleLsbBuffers(s.fb());
        s.settle("copyGrayscaleLsbBuffers", false);
        s.draw(picture);
        s.d.copyGrayscaleMsbBuffers(s.fb());
        s.settle("copyGrayscaleMsbBuffers", false);
        s.d.displayGrayBuffer(false);
        s.settle("displayGrayBuffer", false);
        s.shown = picture;
        s.shownInverted = false;
        s.checkGlass("absolute picture", false);
      }
      push(s, 3, Mode::Fast);
      push(s, 4, Mode::Fast);
    });
    // 2. The negative cases: the gray pass ends with a cleanup that names another page, or no page.
    run(make, "2a cleanup(stale page)", false, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      if (!s.grayOverlaySupported()) return;
      grayUpToDisplay(s);
      Bytes stale = s.page(1);
      s.d.cleanupGrayscaleBuffers(stale.data());
      s.settle("cleanupGrayscaleBuffers(stale)", false);
      push(s, 3, Mode::Fast);
      push(s, 4, Mode::Fast);
    });
    run(make, "2b cleanup(nullptr)", false, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      if (!s.grayOverlaySupported()) return;
      grayUpToDisplay(s);
      s.d.cleanupGrayscaleBuffers(nullptr);
      s.settle("cleanupGrayscaleBuffers(nullptr)", false);
      push(s, 3, Mode::Fast);
      push(s, 4, Mode::Fast);
    });
    // 2c. Is the SSD2677 model able to see a poisoned history at all? No facade call reaches the driver's old plane
    // (Ssd2677Driver.cpp:847-855 ignores `bw`), so this case writes it by hand. Not a path the firmware has.
    if (make()->id == "picco-se0400nqw47") {
      run(make, "2c model self-test: driver old plane overwritten by hand", false, [](Sim& s) {
        push(s, 1, Mode::Half);
        push(s, 2, Mode::Fast);
        const Bytes stale = s.page(1);
        auto* driver = static_cast<freeink::Ssd2677Driver*>(s.d._driver);
        if (driver->_old) std::memcpy(driver->_old, stale.data(), s.N);
        push(s, 3, Mode::Fast);
      });
    }
    // 3. The arena allocation failed, so the lend takes the facade's own secondary buffer.
    run(make, "3 secondary lent and scribbled", false, [](Sim& s) {
      push(s, 1, Mode::Half);
      push(s, 2, Mode::Fast);
      size_t size = 0;
      uint8_t* lent = s.d.borrowSecondaryBuffer(&size);
      s.settle("borrowSecondaryBuffer", false);
      std::printf("   borrowSecondaryBuffer %s, %u bytes; displayedFrame %s\n", lent ? "lent" : "refused",
                  unsigned(size), s.d.displayedFrame() ? "answered" : "null");
      if (lent) std::memset(lent, 0x5A, size);
      const bool back = s.d.returnSecondaryBuffer();
      s.settle("returnSecondaryBuffer", false);
      std::printf("   returnSecondaryBuffer %d; displayedFrame %s\n", int(back),
                  s.d.displayedFrame() ? "answered" : "null");
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      push(s, 3, Mode::Fast);
      push(s, 4, Mode::Fast);
    });
  }
  std::printf("%d of the 1x cases failed\n", hardFailures);
  return hardFailures != 0;
}
