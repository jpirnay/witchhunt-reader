// Smoke test: every board of this flavour shows three pages (HALF, FAST, FAST), a gray pass, and a fourth page.
#include "Sim.h"
#include "boards/All.h"
using namespace sim;
int main() {
  int bad = 0;
  for (auto& make : boardRegistry()) {
    auto board = make();
    board->prepare();
    Sim s(*board, App::PreA0);
    s.trace = true;
    std::printf("== %s (%s) %dx%d\n", board->id.c_str(), board->title.c_str(), s.W, s.H);
    s.draw(s.page(1));
    s.displayBuffer(Mode::Half);
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(3));
    s.triggerAsync(Mode::Fast);
    s.finishAsync();
    if (s.grayOverlaySupported()) s.grayPassSequential(0);
    s.draw(s.page(4));
    s.displayBuffer(Mode::Fast);
    s.draw(s.page(5));
    s.displayBuffer(Mode::Fast);
    for (auto& w : s.m.warnings) std::printf("   model warning: %s\n", w.c_str());
    // C5 (gray left after a B/W push) is soft: the SSD1677 and X3 waveforms leave it by design.
    std::printf("   %s: %zu violations (C5 included), diff %u clean %u gray %u promoted %u plane writes %u\n",
                s.failed() ? "FAIL" : "ok", s.violations.size(), s.stats.differential, s.stats.clean, s.stats.gray,
                s.stats.promoted, s.stats.planeWrites);
    bad += s.failed();
  }
  return bad != 0;
}
