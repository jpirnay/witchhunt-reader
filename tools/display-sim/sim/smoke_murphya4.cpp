// Murphy M3 and EEGO A4: the family's acceptance run. Each scenario starts from a cold board.
//  1  HALF, FAST, FAST async + finish, gray pass, FAST, FAST, Dark Mode on + page, Dark Mode off + page.
//  2  the #1067 negative test: gray pass up to displayGrayBuffer, then cleanupGrayscaleBuffers with a page that is not
//     on the glass (2a) or with nullptr (2b), then a FAST page.
//  3  the facade's secondary lent and scribbled (the PSRAM arena unavailable), then a FAST page (3a); the same with a
//     gray pass before that page (3b).
#include <map>

#include "Sim.h"
#include "boards/MurphyA4.h"
using namespace sim;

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

static void lendAndScribble(Sim& s) {
#if SIM_DUAL
  size_t size = 0;
  uint8_t* p = s.d.borrowSecondaryBuffer(&size);
  s.settle("borrowSecondaryBuffer", false);
  std::printf("      borrowSecondaryBuffer -> %s, %u bytes\n", p ? "block" : "nullptr", unsigned(size));
  if (p) std::memset(p, 0x5A, size);
  const bool ok = s.d.returnSecondaryBuffer();
  s.settle("returnSecondaryBuffer", false);
  std::printf("      returnSecondaryBuffer -> %d\n", int(ok));
#else
  std::printf("      single-buffer build: nothing to lend\n");
#endif
}

static void scenario(Sim& s, int which) {
  switch (which) {
    case 1:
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
        std::printf("      no gray overlay\n");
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
      s.draw(s.page(8));
      s.displayBuffer(Mode::Fast);
      break;
    case 2:
    case 3: {
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      grayUpToDisplay(s);
      const Bytes other = s.page(77);
      s.d.cleanupGrayscaleBuffers(which == 2 ? other.data() : nullptr);
      s.settle(which == 2 ? "cleanupGrayscaleBuffers(other page)" : "cleanupGrayscaleBuffers(nullptr)", false);
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      break;
    }
    case 4:
    case 5:
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      lendAndScribble(s);
      if (which == 5 && s.grayOverlaySupported()) s.grayPassSequential(0);
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      break;
    case 6: {  // FreeInkDisplay::displayWindow: neither driver overrides it (PanelDriver.h:64-67: a FAST display)
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.syncWriteFromDisplayed("before the box");
      s.drawBox(3);
      s.shown = s.writeBuffer();
      s.shownInverted = s.d.isInverted();
      s.d.displayWindow(40, 76, 8 * 14, 36, false);  // drawBox(3): x 40, y 76, 112 x 36
      s.settle("displayWindow", true);
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      break;
    }
    case 7: {  // NOT a firmware path: the controller's old plane is made wrong behind the driver's back.
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      const Bytes wrong = s.page(77), next = s.page(3);
      s.shown = next;
      s.shownInverted = false;
      if (std::string(s.d._driver->controllerName()) == "UC8253") {
        // The Murphy takes its old plane from the caller at every FAST.
        s.d._driver->display(s.d._bus, next.data(), wrong.data(), freeink::RefreshMode::Fast, false);
      } else {
        // The A4 leaves its old plane in the controller between refreshes.
        s.d._bus.fillPlane(0x10, 0xFF, 600, 96);
        s.d._driver->display(s.d._bus, next.data(), nullptr, freeink::RefreshMode::Fast, false);
      }
      s.settle("self-test: wrong old plane", true);
      break;
    }
  }
}

int main() {
  static const char* const kNames[] = {"",
                                       "1 acceptance sequence",
                                       "2a cleanup(other page) after gray",
                                       "2b cleanup(nullptr) after gray",
                                       "3a lend + scribble, FAST",
                                       "3b lend + scribble, gray, FAST",
                                       "displayWindow",
                                       "checker self-test (not a firmware path; must flag C2 and C1)"};
  int bad = 0;
  for (size_t b = 0; b < boardRegistry().size(); ++b) {
    for (int which = 1; which <= 7; ++which) {
      auto board = boardRegistry()[b]();
      board->prepare();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s (%s) %dx%d: scenario %s\n", board->id.c_str(), board->title.c_str(), s.W, s.H, kNames[which]);
      scenario(s, which);
      for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
      std::map<std::string, int> byKind;
      for (const auto& v : s.violations) ++byKind[name(v.kind)];
      std::printf("   %s: %zu violations", s.failed(true) ? "FAIL" : "ok", s.violations.size());
      for (const auto& k : byKind) std::printf(", %s x%d", k.first.c_str(), k.second);
      std::printf("; fast asked %u diff %u clean %u gray %u promoted %u plane writes %u unknown waveforms %u\n",
                  s.stats.fastAsked, s.stats.differential, s.stats.clean, s.stats.gray, s.stats.promoted,
                  s.stats.planeWrites, s.m.unknownWaveforms);
      if (which == 1) bad += s.failed(true);
    }
  }
  return bad != 0;
}
