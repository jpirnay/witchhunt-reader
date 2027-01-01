#pragma once

#include "ReaderImageMode.h"

// What a page's gray pass draws: the refresh that follows the page's black-and-white one, over it (EpubReaderActivity:
// inline, deferred, or the replay of a pre-rendered page). Apart from the reader so the host can test it.
//
// Two planes say which pixels it grays, and every other pixel rests. In normal polarity text and pictures share the
// pass, and Text Anti-Aliasing decides for both. With the output inverted (Dark Mode) they part:
//  - A picture is drawn inverted, so the glass shows it as in normal polarity (GfxRenderer::keepsImagePolarity), and
//    the same planes give it the same grays.
//  - A glyph's edge, drawn black, is white on the glass already, where the pass has nothing to lighten.
// So a panel whose gray waveform is good over an inverted page (HalDisplay::graysPicturesWhileInverted) gets a pass of
// the pictures alone. After CrossInk 21362974 (Julia Nguyen, @uxjulia), which keeps a page's picture grays in the
// X4 Pro's Dark Mode.
namespace PageGrayPass {

struct Covers {
  bool text = false;
  bool pictures = false;

  constexpr bool any() const { return text || pictures; }
};

// Whether pictures keep their grays with the output inverted: the panel's answer
// (HalDisplay::graysPicturesWhileInverted, false in normal polarity) and the reader's, who has Text Anti-Aliasing on.
// Off, pictures are black and white in either polarity.
constexpr bool graysInverted(const bool graysWanted, const bool panelGraysPicturesInverted) {
  return graysWanted && panelGraysPicturesInverted;
}

// textAntiAliasing: text edges show in gray, in the polarity the output has now (DarkMode::showsTextAntiAliasing).
// picturesInverted: graysInverted(). mode: how the page's images are drawn (ReaderImageMode::forOutput).
constexpr Covers covers(const bool textAntiAliasing, const bool picturesInverted, const bool pageHasPictures,
                        const uint8_t mode) {
  return {textAntiAliasing,
          (textAntiAliasing || picturesInverted) && ReaderImageMode::imagesTakeGrayPass(pageHasPictures, mode)};
}

// Whether the deferred pass is worth its refresh once the page is drawn. Text always has edges for it; without text it
// needs a picture on the panel, not the box of one.
constexpr bool worthRunning(const Covers covers, const bool pictureDrawn) {
  return covers.text || (covers.pictures && pictureDrawn);
}

// Whether the reader leaves the screen after it a HALF: a FAST diffs against the page in black and white, and the grays
// a pass left on the glass show through it. textAntiAliasing and grayFrame (GfxRenderer::supportsGrayFrame): see
// EpubReaderActivity::onExit(). Inverted, no text was grayed, so only a picture's gray owes it.
constexpr bool exitOwesHalf(const bool textAntiAliasing, const bool grayFrame, const bool graysPicturesWhileInverted,
                            const bool pictureGrayOnGlass) {
  return textAntiAliasing || grayFrame || (graysPicturesWhileInverted && pictureGrayOnGlass);
}

// Draws one of the pass's two planes, in the mode the renderer is in (Page, GfxRenderer; templates for the host's
// recording page). False when input stopped the text midway: a plane drawn in part must not reach the panel.
template <typename PageT, typename RendererT>
bool drawPlane(const PageT& page, RendererT& renderer, const int fontId, const int x, const int y,
               const Covers covers) {
  if (covers.text && !page.renderTextOnly(renderer, fontId, x, y, /*abortable=*/true)) return false;
  if (covers.pictures) page.renderImagesFromGrayscaleCache(renderer, x, y);
  return true;
}

}  // namespace PageGrayPass
