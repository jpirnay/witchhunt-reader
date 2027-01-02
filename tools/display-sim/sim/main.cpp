// Display simulator (Witch Reader #1067): the runner. For every board of this flavour and every app variant of this
// build: the hand-written cases (L1-L4 of docs/future_work/display-buffer-refactor.md, and controls), the A3a
// acceptance rows, and seeded random walks with a shrunk sequence per distinct failure.
//
// usage: sim [--board SUBSTR] [--app pre-A0|A0+A1|A2|A3a|A7|A3|target] [--walks N] [--len L] [--seed S] [--no-cases]
//            [--power-down] [--trace CASE] [--replay Op[:arg],Op,...]
// Output: one line per result, "CASE|A3A|WALK|SHRUNK|BOARD ...", made to be grepped and tabulated (run_all.py).
#include <cstdlib>
#include <cstring>
#include <map>

#include "DarkPicture.h"
#include "Ops.h"
#include "boards/All.h"
using namespace sim;

namespace {

struct NamedSeq {
  const char* id;
  const char* what;
  Seq seq;
};
using K = OpKind;

// The hand-written cases. Each is the shape the handover names, as operations of Ops.h; every one starts from a
// shown page (runSeq). An operation a board does not have is skipped, so a case is the same text on every board.
std::vector<NamedSeq> handCases() {
  return {
      // L1, #1067: resident build. Popup and build page go out dual-buffered; the build page is kept; the lend for
      // its gray; the deferred pass; the next turns.
      {"L1-gray",
       "popup, build page, armBuildPageGray lend, gray pass, 2 turns",
       {{K::Overlay, 1},
        {K::PageFast, 2},
        {K::LendBuildPageGray, 0},
        {K::GrayPass, 0},
        {K::PageFast, 3},
        {K::PageFast, 4}}},
      {"L1-abort-lsb",
       "... the pass abandoned before the LSB copy",
       {{K::Overlay, 1},
        {K::PageFast, 2},
        {K::LendBuildPageGray, 0},
        {K::GrayAbortLsb, 0},
        {K::PageFast, 3},
        {K::PageFast, 4}}},
      {"L1-abort-msb",
       "... the pass abandoned before the MSB copy",
       {{K::Overlay, 1},
        {K::PageFast, 2},
        {K::LendBuildPageGray, 0},
        {K::GrayAbortMsb, 0},
        {K::PageFast, 3},
        {K::PageFast, 4}}},
      {"L1-no-gray",
       "... no pass (AA off)",
       {{K::Overlay, 1}, {K::PageFast, 2}, {K::LendBuildPageGray, 0}, {K::PageFast, 3}, {K::PageFast, 4}}},
      {"L1-async",
       "... the turn after the pass deferred",
       {{K::Overlay, 1},
        {K::PageFast, 2},
        {K::LendBuildPageGray, 0},
        {K::GrayPass, 0},
        {K::PageFastDeferred, 3},
        {K::PageFast, 4}}},
      // The X3's shape of the same crossing: it builds with the secondary released (EpubReaderActivity.cpp:5344-5345).
      {"L1-released",
       "build page pushed with the secondary released, then the lend, gray pass, 2 turns",
       {{K::ReleaseSession, 0}, {K::LendBuildPageGray, 0}, {K::GrayPass, 0}, {K::PageFast, 3}, {K::PageFast, 4}}},
      // L2: Book Search's lend, then a draw over what is shown.
      {"L2",
       "list, list, searchStep lend, overlay",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::LendSearchStep, 0}, {K::Overlay, 3}}},
      // L3: ... then the list redrawn with a glyph miss that lends.
      {"L3",
       "list, list, searchStep lend, glyph-lend redraw, redraw",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::LendSearchStep, 0}, {K::GlyphLendPage, 3}, {K::PageFast, 4}}},
      // L4: a bare lend after a dual-buffer FAST, then a FAST: the reader's prewarm lend.
      {"L4",
       "pre-rendered page FAST, rendered page (prewarm lend, FAST), turn",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::RenderedPage, 3}, {K::PageFast, 4}}},
      {"L4-search",
       "list, list, searchStep lend, redraw, redraw",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::LendSearchStep, 0}, {K::PageFast, 3}, {K::PageFast, 4}}},
      // Controls: the correct patterns of today.
      {"ctl-screen-lend",
       "a screen's synced and seeded lend with pushes",
       {{K::PageFast, 1}, {K::LendScreen, 1}, {K::PageFast, 2}}},
      {"ctl-release", "a released session", {{K::PageFast, 1}, {K::ReleaseSession, 1}, {K::PageFast, 2}}},
      // The reader's second try at a chapter behind its page, with the secondary released.
      {"ctl-quiet-release",
       "a release behind the page, 2 turns",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::QuietRelease, 0}, {K::RenderedPage, 3}, {K::RenderedPage, 4}}},
      {"ctl-quiet-release-gray",
       "... behind a page with its gray, turn with gray, turn",
       {{K::RenderedPage, 1},
        {K::GrayPass, 0},
        {K::QuietRelease, 0},
        {K::RenderedPage, 3},
        {K::GrayPass, 0},
        {K::RenderedPage, 4}}},
      {"ctl-quiet-release-away",
       "... the buffer away for one page, 2 turns",
       {{K::RenderedPage, 1},
        {K::GrayPass, 0},
        {K::QuietRelease, 1},
        {K::RenderedPage, 3},
        {K::GrayPass, 0},
        {K::RenderedPage, 4}}},
      {"ctl-quiet-release-overlay",
       "... then an overlay over the page, turn",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::QuietRelease, 0}, {K::Overlay, 3}, {K::RenderedPage, 4}}},
      {"ctl-first-open",
       "first-open indexing while the popup paints",
       {{K::PageFast, 1}, {K::LendDuringRefresh, 1}, {K::PageFast, 2}}},
      {"ctl-standing", "BLE's standing lend", {{K::PageFast, 1}, {K::StandingLend, 2}, {K::PageFast, 2}}},
      {"ctl-dark",
       "Dark Mode on, pages, gray pass, off",
       {{K::InvertToggle, 1},
        {K::PageFast, 2},
        {K::GrayPass, 0},
        {K::PageFast, 3},
        {K::InvertToggle, 4},
        {K::PageFast, 5}}},
      {"ctl-dark-lend",
       "Dark Mode on, the L1 shape",
       {{K::InvertToggle, 1},
        {K::Overlay, 1},
        {K::PageFast, 2},
        {K::LendBuildPageGray, 0},
        {K::GrayPass, 0},
        {K::PageFast, 3},
        {K::PageFast, 4}}},
      {"ctl-onepass",
       "one-pass pages, or the gray frame, where the board has them",
       {{K::OnePassPage, 1}, {K::OnePassPage, 2}, {K::GrayFramePage, 3}, {K::GrayFramePage, 4}, {K::PageFast, 5}}},
      // A book's picture in gray with "Refresh After Image Pages" off: no HALF follows it.
      {"picture-turn",
       "a page with a dithered picture and its gray, 2 turns",
       {{K::RenderedPage, 1}, {K::PictureGray, 2}, {K::RenderedPage, 3}, {K::PageFast, 4}}},
      {"picture-overlay",
       "... a popup over the picture, a turn",
       {{K::RenderedPage, 1}, {K::PictureGray, 2}, {K::Overlay, 3}, {K::RenderedPage, 4}}},
      // #1115: Sunlight Fading Fix, a power-down after every refresh.
      {"fade-menu",
       "power-down after every refresh: a menu's moves",
       {{K::PowerDownOn, 0}, {K::PageFast, 1}, {K::PageFast, 2}, {K::Overlay, 3}, {K::PageFastAsync, 4}}},
      {"fade-lend",
       "... a lend with pushes, a gray pass, 2 turns",
       {{K::PowerDownOn, 0},
        {K::PageFast, 1},
        {K::LendScreen, 1},
        {K::PageFast, 2},
        {K::GrayPass, 0},
        {K::PageFast, 3},
        {K::PageFast, 4}}},
      // #1180: the full sync of an X3 that has come to rest, and what the reader does next.
      {"rest-menu",
       "a menu's frame shown again with the full sync, a popup, 2 moves",
       {{K::PageFast, 1}, {K::PageFast, 2}, {K::RestedFrame, 0}, {K::Overlay, 3}, {K::PageFast, 4}, {K::PageFast, 5}}},
      {"rest-page",
       "a page with its gray, drawn again with the full sync, its gray, 2 turns",
       {{K::RenderedPage, 1},
        {K::GrayPass, 0},
        {K::RestedPage, 2},
        {K::GrayPass, 0},
        {K::RenderedPage, 3},
        {K::PageFast, 4}}},
      {"rest-onepass",
       "one-pass pages, a page with the full sync, a one-pass turn",
       {{K::OnePassPage, 1}, {K::OnePassPage, 2}, {K::RestedPage, 3}, {K::OnePassPage, 4}, {K::PageFast, 5}}},
  };
}

// For a panel the chip drives itself (the T5S3 with SQUID): what the app does between two pages.
std::vector<NamedSeq> chipCases() {
  return {
      {"chip-idle",
       "a turn, the device idles until the panel is off, 2 turns",
       {{K::RenderedPage, 1}, {K::IdlePowerOff, 0}, {K::RenderedPage, 2}, {K::PageFast, 3}}},
      {"chip-idle-gray",
       "... after a page with its gray",
       {{K::RenderedPage, 1}, {K::GrayPass, 0}, {K::IdlePowerOff, 0}, {K::RenderedPage, 2}, {K::GrayPass, 0}}},
      {"chip-turn",
       "from idle, a turn with the panel powered ahead, one that comes to nothing, idle again",
       {{K::IdlePowerOff, 0}, {K::TurnPowered, 2}, {K::TurnPowered, 1}, {K::IdlePowerOff, 0}, {K::PageFast, 3}}},
      {"chip-lost-scan",
       "a page whose scan breaks off, its gray, a popup, a turn",
       {{K::RenderedPage, 1}, {K::LostScan, 2}, {K::GrayPass, 0}, {K::Overlay, 3}, {K::RenderedPage, 4}}},
  };
}

std::string firstText(const Outcome& o) {
  if (!o.failed) return "-";
  char buf[256];
  std::snprintf(buf, sizeof buf, "%s %d px at op %d (%s)", name(o.first.kind), o.first.pixels, o.first.step,
                o.first.where.c_str());
  return buf;
}

// ---- A3a: one-pass text through the reader's scratch lends ------------------------------------------------------
// Rows: a-ref   no lend: build page, deferred gray pass, one-pass turn (what the lend should not change)
//       a       the armBuildPageGray lend as this app variant writes it, the deferred gray pass, a one-pass turn
//       b       a page turn bound for one-pass whose prewarm lends, as this variant lends it (before A3a a page bound
//               for one-pass took its glyph scratch from the heap instead; the row is then a glyph-starved page)
//       lend    a reader lend that draws nothing (a star parse, an image-lane decode), then a one-pass turn (A3)
//       bb      Background-B's quiet borrow, then a one-pass turn (A3)
//       img     row b with the page's picture warm before the prewarm (A3)
//       bbt     Background-B's borrow with a build-through that finished before a page was turned, then a one-pass
//               turn (A3)
// For pre-A0 the "a" row is the bare lend, for A0+A1 the #1077 sequence, for A2 the keep-lend that ends Unknown.
struct A3aResult {
  bool applicable = false, tracked = false, accepted = false;
  int hard = 0, soft = 0, strayGray = 0, popupInk = 0;
  std::string first;
};
A3aResult a3a(const BoardFactory& make, App app, char row, bool trace) {
  auto board = make();
  board->prepare();
  Sim s(*board, app);
  s.trace = trace;
  Runner r(s);
  A3aResult out;
  out.applicable = s.d.composesOnePassText();
  if (!out.applicable) return out;
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  Bytes popupFrame;
  if (row == 'b' || row == 'c' || row == 'd' || row == 'e' || row == 'f') {
    // A reader page shown the composed way, then the lend the row is about.
    s.clear();
    if (!s.onePassPage(s.page(2), Mode::Fast)) {
      s.draw(s.page(2));
      s.displayBuffer(Mode::Fast);
    }
    ++s.step;
    if (row == 'c') {
      r.readerLend(2);  // even: no pre-render waits
    } else if (row == 'd') {
      r.backgroundBorrow(1);  // 1 % 3 != 0: quiet
    } else if (row == 'f') {
      r.backgroundBorrow(0);  // 0 % 3 == 0: a build-through, (0 / 3) % 3 == 0: no page turned while it runs
    } else {
      if (row == 'e') r.imageWarmLend();
      r.prewarmLend();
    }
  } else {
    // The indexing popup over the page, then the build page: both dual-buffered FASTs (the resident build).
    s.syncWriteFromDisplayed("popup base");
    s.drawBox(3);
    s.displayBuffer(Mode::Fast, "popup");
    popupFrame = s.shown;
    s.draw(s.page(2));
    s.displayBuffer(Mode::Fast, "build page");
    ++s.step;
    if (row == 'a') r.lendPageStays(true, 0x5A);
    ++s.step;
    if (s.grayOverlaySupported()) s.grayPassSequential(0);  // the deferred classic pass on the build page
  }
  out.tracked = s.d.displayedFrame() != nullptr;
  ++s.step;
  const Bytes next = s.page(7);
  const Bytes buildPage = s.shown;
  s.clear();
  out.accepted = s.onePassPage(next, Mode::Fast);
  if (!out.accepted) {  // the two-pass way
    s.draw(next);
    s.triggerAsync(Mode::Fast);
    s.finishAsync();
    if (s.grayOverlaySupported()) s.grayPassSequential(0);
  }
  // Ink that is not the new page's: wrong resting pixels are C1 (in the violations). Gray tones outside the new
  // page's own AA pixels are the build page's gray left standing.
  Bytes lsb, msb;
  s.grayPlanes(next, lsb, msb);
  for (size_t i = 0; i < s.N; ++i) {
    out.strayGray += popcount8(uint8_t(s.m.grayMask[i] & ~msb[i]));
    if (!popupFrame.empty()) {
      // pixels only the popup inked (not the build page, not the new page) that the glass still shows as ink
      const uint8_t popupOnly = uint8_t(~popupFrame[i] & buildPage[i] & next[i]);
      const uint8_t glassInk = s.shownInverted ? s.m.glass[i] : uint8_t(~s.m.glass[i]);
      out.popupInk += popcount8(uint8_t(popupOnly & glassInk & ~s.m.grayMask[i]));
    }
  }
  // One more plain turn: whatever the one-pass left has to carry a FAST.
  ++s.step;
  s.draw(s.page(8));
  s.displayBuffer(Mode::Fast, "turn after");
  for (const auto& v : s.violations) {
    if (v.kind == Violation::Kind::GrayLeft) {
      ++out.soft;
      continue;
    }
    if (!out.hard) {
      char buf[200];
      std::snprintf(buf, sizeof buf, "%s %d px (%s)", name(v.kind), v.pixels, v.where.c_str());
      out.first = buf;
    }
    ++out.hard;
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  std::string onlyBoard, onlyApp, traceCase, replay;
  int walks = 200, length = 14;
  unsigned seed = 1067;
  bool cases = true, powerDown = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
    if (a == "--board")
      onlyBoard = next();
    else if (a == "--app")
      onlyApp = next();
    else if (a == "--walks")
      walks = std::atoi(next().c_str());
    else if (a == "--len")
      length = std::atoi(next().c_str());
    else if (a == "--seed")
      seed = unsigned(std::atoi(next().c_str()));
    else if (a == "--no-cases")
      cases = false;
    else if (a == "--power-down")
      powerDown = true;
    else if (a == "--trace")
      traceCase = next();
    else if (a == "--replay")
      replay = next();
  }
  setvbuf(stdout, nullptr, _IOLBF, 1 << 16);
  const std::vector<App> apps = appsOfThisBuild();
#if SIM_DUAL
  const char* buffers = "dual";
#else
  const char* buffers = "single";
#endif
  int ran = 0;
  for (auto& make : boardRegistry()) {
    std::string id, title;
    std::vector<OpKind> kinds;
    std::vector<NamedSeq> sequences = handCases();
    {
      auto board = make();
      id = board->id;
      if (!onlyBoard.empty() && id.find(onlyBoard) == std::string::npos) continue;
      board->prepare();
      Sim s(*board, apps[0]);
      Runner probe(s);
      if (s.m.chipDriven())
        for (auto& c : chipCases()) sequences.push_back(std::move(c));
      std::printf(
          "BOARD %s | %s | env %s | %dx%d | driver %s | model %s | psram-arena %d | settle %d | has-run %d | "
          "buffers %s | gray-overlay %d | composes-one-pass %d | gray-frame %d | fast-needs-host-frame %d\n",
          id.c_str(), board->title.c_str(), board->env.c_str(), s.W, s.H,
          s.d._driver ? s.d._driver->controllerName() : "none", s.m.name(), board->keepsSecondaryBuffer,
          board->needsHalfRefreshSettle, board->hasRun, buffers, s.grayOverlaySupported(), s.d.composesOnePassText(),
          s.d.supportsGrayFrame(), s.d.fastRefreshNeedsHostFrame());
      for (int k = 0; k < int(OpKind::Count); ++k)
        if (inWalks(OpKind(k)) && probe.supported(OpKind(k))) kinds.push_back(OpKind(k));
    }
    ++ran;
    for (App app : apps) {
      const std::string an = name(app);
      if (!onlyApp.empty() && an != onlyApp) continue;
      if (!replay.empty()) {
        // "--replay Overlay,RenderedPage:3": one sequence, traced. An operation's argument follows a colon.
        Seq seq;
        for (size_t at = 0; at < replay.size();) {
          size_t end = replay.find(',', at);
          if (end == std::string::npos) end = replay.size();
          std::string item = replay.substr(at, end - at);
          at = end + 1;
          int arg = int(seq.size()) + 1;
          const size_t colon = item.find(':');
          if (colon != std::string::npos) {
            arg = std::atoi(item.c_str() + colon + 1);
            item.resize(colon);
          }
          bool known = false;
          for (int k = 0; k < int(OpKind::Count); ++k)
            if (item == name(OpKind(k))) {
              seq.push_back({OpKind(k), uint8_t(arg)});
              known = true;
            }
          if (!known) std::printf("unknown operation %s\n", item.c_str());
        }
        std::printf("REPLAY %s | %s | %s\n", id.c_str(), an.c_str(), describe(seq).c_str());
        const Outcome o = runSeq(make, app, seq, true);
        std::printf("REPLAY %s | %s | %s | hard %d soft %d | %s\n", id.c_str(), an.c_str(), o.failed ? "FAIL" : "ok",
                    o.hard, o.soft, firstText(o).c_str());
        continue;
      }
      if (cases) {
        for (const auto& c : sequences) {
          const bool trace = traceCase == c.id;
          if (trace) std::printf("  trace %s on %s, %s: %s\n", c.id, id.c_str(), an.c_str(), describe(c.seq).c_str());
          const Outcome o = runSeq(make, app, c.seq, trace);
          std::printf(
              "CASE %s | %s | %s | %s | hard %d soft %d | %s | fast %u diff %u clean %u gray %u promoted %u planes "
              "%u\n",
              id.c_str(), an.c_str(), c.id, o.failed ? "FAIL" : "ok", o.hard, o.soft, firstText(o).c_str(),
              o.stats.fastAsked, o.stats.differential, o.stats.clean, o.stats.gray, o.stats.promoted,
              o.stats.planeWrites);
        }
        // A page with a picture, which no operation draws (DarkPicture.h). --trace picture shows both.
        const PictureCases pictures = pictureCases(make, app, traceCase == "picture");
        for (const bool dark : {false, true}) {
          const PictureCase& c = dark ? pictures.darkPicture : pictures.picture;
          std::printf("CASE %s | %s | %s | %s | hard %d soft %d | %s | %s\n", id.c_str(), an.c_str(),
                      dark ? "dark-picture" : "picture", c.failed ? "FAIL" : "ok", c.hard, c.soft, c.first.c_str(),
                      c.what.c_str());
        }
#if SIM_DUAL
        for (char row : {'r', 'a', 'b', 'c', 'd', 'e', 'f'}) {
          const std::string rid = row == 'r'   ? "a-ref"
                                  : row == 'c' ? "lend"
                                  : row == 'd' ? "bb"
                                  : row == 'e' ? "img"
                                  : row == 'f' ? "bbt"
                                               : std::string(1, row);
          const A3aResult res = a3a(make, app, row, traceCase == "a3a-" + rid);
          if (!res.applicable) {
            std::printf("A3A %s | %s | %s | n/a (the driver does not compose one-pass text)\n", id.c_str(), an.c_str(),
                        rid.c_str());
            continue;
          }
          std::printf(
              "A3A %s | %s | %s | displayedFrame %s | beginOnePassMask %s | hard %d soft %d | stray-gray %d | "
              "popup-ink %d | %s\n",
              id.c_str(), an.c_str(), rid.c_str(), res.tracked ? "set" : "null",
              res.accepted ? "accepted (one-pass)" : "refused (two-pass)", res.hard, res.soft, res.strayGray,
              res.popupInk, res.hard ? res.first.c_str() : "-");
        }
#endif
      }
      if (walks > 0) {
        int failed = 0;
        std::map<std::string, std::pair<int, std::string>> shrunk;  // sequence -> (count, first violation)
        std::map<std::string, int> byKind;
        int shrinks = 0;
        for (int w = 0; w < walks; ++w) {
          std::mt19937 rng(seed * 7919u + unsigned(w));
          Seq seq;
          if (powerDown) seq.push_back({K::PowerDownOn, 0});
          for (int i = 0; i < length; ++i) seq.push_back({kinds[rng() % kinds.size()], uint8_t(rng() % 251)});
          const Outcome o = runSeq(make, app, seq);
          if (!o.failed) continue;
          ++failed;
          ++byKind[name(o.first.kind)];
          if (shrinks >= 40) continue;
          ++shrinks;
          const Seq small = shrink(make, app, seq, o.first.kind);
          const Outcome so = runSeq(make, app, small);
          auto& slot = shrunk[describe(small)];
          if (slot.first++ == 0) slot.second = firstText(so);
        }
        std::string kindsText;
        for (const auto& kv : byKind) kindsText += kv.first + " " + std::to_string(kv.second) + "; ";
        std::printf("WALK %s | %s | walks %d len %d seed %u | failed %d | %s\n", id.c_str(), an.c_str(), walks, length,
                    seed, failed, kindsText.empty() ? "-" : kindsText.c_str());
        for (const auto& kv : shrunk)
          std::printf("SHRUNK %s | %s | x%d | %s | %s\n", id.c_str(), an.c_str(), kv.second.first, kv.first.c_str(),
                      kv.second.second.c_str());
      }
    }
  }
  if (!ran) std::printf("no board of this flavour matches\n");
  return 0;
}
