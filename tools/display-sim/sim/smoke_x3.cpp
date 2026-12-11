// X3 family smoke and acceptance run: both X3 boards, four cases each on a cold device.
//  1 the reader's ordinary calls: HALF, FAST, FAST async, gray overlay, FAST, FAST, one-pass page, inversion on/off
//  2 negative: cleanupGrayscaleBuffers() told a frame that is not on the glass (2a), and told nothing (2b)
//  3 the facade's displayed-frame copy after a bare lend: borrow, scribble, return, sync, FAST
//  4 extras: FULL, HALF, FAST, gray pass with the caller's own frame (cleanup(bw) with the true frame), FAST
// The exit status is case 1's (and case 4's) hard violations; cases 2 and 3 are expected to show what goes wrong.
#include "Sim.h"
#include "boards/X3.h"
using namespace sim;

static int report(Sim& s, const char* label) {
  int n[5] = {0, 0, 0, 0, 0};
  for (const auto& v : s.violations) ++n[int(v.kind)];
  for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
  std::printf(
      "   %s: C1 %d  C2 %d  C3 %d  C4 %d  C5(soft) %d | diff %u clean %u gray %u promoted %u of %u FAST, plane writes "
      "%u, unknown waveforms %u\n",
      label, n[0], n[1], n[2], n[3], n[4], s.stats.differential, s.stats.clean, s.stats.gray, s.stats.promoted,
      s.stats.fastAsked, s.stats.planeWrites, s.m.unknownWaveforms);
  return n[0] + n[1] + n[2] + n[3];
}

int main() {
  int bad = 0;
  for (auto& make : boardRegistry()) {
    {
      auto board = make();
      board->prepare();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("== %s (%s) %dx%d, model %s\n-- case 1\n", board->id.c_str(), board->title.c_str(), s.W, s.H,
                  s.m.name());
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(3));
      s.triggerAsync(Mode::Fast);
      s.finishAsync();
      std::printf("   gray overlay supported: %d\n", int(s.grayOverlaySupported()));
      if (s.grayOverlaySupported()) s.grayPassSequential(0);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      s.draw(s.page(5));
      s.displayBuffer(Mode::Fast);
      const bool onePass = s.onePassPage(s.page(6), Mode::Fast);
      std::printf("   one-pass page taken: %d\n", int(onePass));
      s.draw(s.page(7));
      s.displayBuffer(Mode::Fast);
      s.halSetInverted(true);
      s.draw(s.page(8));
      s.displayBuffer(Mode::Fast);
      s.halSetInverted(false);
      s.draw(s.page(9));
      s.displayBuffer(Mode::Fast);
      bad += report(s, "case 1");
    }
    for (int variant = 0; variant < 2; ++variant) {
      auto board = make();
      board->prepare();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("-- case 2%c: cleanupGrayscaleBuffers(%s)\n", 'a' + variant,
                  variant == 0 ? "a different page" : "nullptr");
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
      if (s.grayOverlaySupported()) {
        Bytes lsb, msb;
        s.grayPlanes(s.shown, lsb, msb);
        s.d.copyGrayscaleLsbBuffers(lsb.data());
        s.d.copyGrayscaleMsbBuffers(msb.data());
        s.d.displayGrayBuffer(false);
        s.settle("displayGrayBuffer", false);
        const Bytes other = s.page(40);
        s.d.cleanupGrayscaleBuffers(variant == 0 ? other.data() : nullptr);
        s.settle(variant == 0 ? "cleanupGrayscaleBuffers(other)" : "cleanupGrayscaleBuffers(nullptr)", false);
      }
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast, "FAST after the cleanup");
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast, "second FAST after the cleanup");
      report(s, variant == 0 ? "case 2a" : "case 2b");
    }
    {
      auto board = make();
      board->prepare();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("-- case 3: bare lend, then sync and FAST\n");
      s.draw(s.page(1));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
#if SIM_DUAL
      size_t size = 0;
      uint8_t* lent = s.halBorrow(&size);
      std::printf("   borrowed %u bytes at %p\n", unsigned(size), static_cast<void*>(lent));
      if (lent) std::memset(lent, 0x5A, size);
      s.halReturn();
#endif
      s.syncWriteFromDisplayed("overlay");
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast, "FAST after the lend");
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast, "second FAST after the lend");
      report(s, "case 3");
    }
    {
      auto board = make();
      board->prepare();
      Sim s(*board, App::PreA0);
      s.trace = true;
      std::printf("-- case 4: FULL, HALF, FAST, gray pass over the caller's frame, FAST\n");
      s.draw(s.page(1));
      s.displayBuffer(Mode::Full);
      s.draw(s.page(2));
      s.displayBuffer(Mode::Half);
      s.draw(s.page(3));
      s.displayBuffer(Mode::Fast);
      if (s.grayOverlaySupported()) s.grayPassOverFrame(false);
      s.draw(s.page(4));
      s.displayBuffer(Mode::Fast);
      bad += report(s, "case 4");
    }
  }
  return bad != 0;
}
