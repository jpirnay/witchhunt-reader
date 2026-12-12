#pragma once

#include <cstdint>

// Whether Background-B may build the next chapter through page turns (BG_BUILD_THROUGH_PAGES in
// EpubReaderActivity.cpp): the pages of a build-through draw while B holds the framebuffer it borrowed, so the panel
// has to keep its FAST refreshes without that buffer. And what the page it left in black and white gets afterwards
// (owedGray). EpubReaderActivity asks with what its renderer and B's borrow say.
namespace BuildThroughGate {

struct Panel {
  // GfxRenderer::fastRefreshNeedsHostFrame(): an X4 whose RED the host loads; not the X3's DTM1, nor an X4's RED kept
  // by RAM ping-pong
  bool fastRefreshNeedsHostFrame = false;
  bool lendsPsramArena = false;  // GfxRenderer::lendsPsramArena(): B's lend is PSRAM, not the framebuffer
};

// The X3 diffs its FAST refresh against its controller's copy of the frame on screen. The X4 diffs against RED, which
// B's borrow seeds from the frame on screen (seedsRed) and a build-through then keeps (single-buffer fast
// differential). A board that lends a PSRAM arena keeps its framebuffer and is left out: there a build-through would
// give up AA and the pre-render on its pages for a buffer the display does not lose.
constexpr bool keepsFastRefresh(const Panel& panel) {
  return !panel.fastRefreshNeedsHostFrame || !panel.lendsPsramArena;
}

// B's borrow seeds RED from the secondary buffer: on a panel that needs the host frame, when the lend is that buffer
// and it still holds the frame on screen (FreeInkDisplay::secondaryHoldsFrameOnScreen; after an image decode has lent
// it and given it back, it holds the write buffer's contents).
constexpr bool seedsRed(const Panel& panel, const bool secondaryHoldsFrameOnScreen) {
  return panel.fastRefreshNeedsHostFrame && !panel.lendsPsramArena && secondaryHoldsFrameOnScreen;
}

// B's build may go on through page turns now. Where the panel needs the host frame, RED has to be the frame on screen
// still: seeded by the borrow, with no frame shipped since (framesShipped is HalDisplay::framesShipped()).
constexpr bool mayBegin(const Panel& panel, const bool redSeeded, const uint32_t seedFrame,
                        const uint32_t framesShipped) {
  return keepsFastRefresh(panel) && (!panel.fastRefreshNeedsHostFrame || (redSeeded && framesShipped == seedFrame));
}

// A page turned to while a build-through runs goes out in black and white: its gray needs the buffer the build holds.
// What the page still on the panel gets once the build no longer holds it (it finished, stopped, or gave the buffer to
// a picture). Until 2026-12 it got nothing and stayed black and white until the next turn.
enum class OwedGray : uint8_t {
  Drop,    // nothing: the panel no longer shows the page as drawn, AA is off, or something is over the page
  Later,   // not yet: the buffer is still lent, or a refresh, a gray pass, a render or a press is in the way
  Pass,    // the deferred gray pass over the page as it is: a page of text
  Redraw,  // drawn again, with its gray: a page with pictures, whose gray the pass would leave out
};

struct OwedGrayState {
  bool stillOnScreen = false;  // the page drawn, at its spine and page: no frame shipped, nothing drawn since
  bool antiAliasing = false;   // the setting, now
  bool overPage = false;       // the bars, a search's strip, a live overlay
  bool bufferLent = false;     // a borrow still holds the secondary buffer (the build, or a picture's decode)
  bool busy = false;           // a refresh still running, a gray pass owed, a render asked for, or a press waiting
  bool hasImages = false;
  bool placeholders = false;  // the page shows placeholders: the image lane draws it again once they are cached
};

constexpr OwedGray owedGray(const OwedGrayState& s) {
  if (!s.stillOnScreen || !s.antiAliasing || s.overPage) return OwedGray::Drop;
  // The image lane's redraw brings the pictures and the gray with them.
  if (s.hasImages && s.placeholders) return OwedGray::Drop;
  if (s.bufferLent || s.busy) return OwedGray::Later;
  return s.hasImages ? OwedGray::Redraw : OwedGray::Pass;
}

}  // namespace BuildThroughGate
