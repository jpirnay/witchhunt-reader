#pragma once

#include <algorithm>

// Where the finished-book mark goes on a cover: a black band across the foot of the cover, holding a
// tick and the word for finished. It replaces an 18 px folded corner that did not read as anything at
// a glance, beside cover art or on a whole page of covers. The band sits where a book in progress
// has its progress bar (BookProgressPresentation::drawIndicator), so the bar fills up into the band.
//
// Pure arithmetic, so the host tests can check it: the caller measures the font and draws.
namespace FinishedCoverMark {

struct Box {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

// The word's font, as GfxRenderer measures it.
struct Word {
  int lineHeight = 0;  // getLineHeight: the band is one line tall, its leading the band's margin
  int ascender = 0;    // getFontAscenderSize: drawText puts the baseline this far below y
  int width = 0;       // getTextWidth of the word
};

struct Layout {
  Box band;  // filled black, with a 1 px white line above it against dark art
  Box tick;  // drawn white, in `stroke` px strokes; width 0 = no room for it
  int stroke = 0;
  int wordX = 0;  // the word's top-left, as drawText takes it
  int wordY = 0;
  bool showWord = false;  // false = the band holds the tick alone
};

// The band with the word is at most this share of the cover's height; a cover too short for that
// gets a thinner band, the same share of it, with the tick alone.
inline constexpr int kMaxShareOfHeight = 6;
inline constexpr int kMinBandHeight = 12;
inline constexpr int kMinTickHeight = 6;
inline constexpr int kMaxTickHeight = 16;
// Clear space beside the band's content, left and right each.
inline constexpr int kSidePadding = 4;

// `cover` is the cover's frame, its 1 px border included (what drawIndicator is given); the band stays
// inside the border.
constexpr Layout place(const Box& cover, const Word& word) {
  Layout l;
  const Box inner{cover.x + 1, cover.y + 1, cover.width - 2, cover.height - 2};
  if (inner.width <= 0 || inner.height <= 0) return l;

  const bool tallEnough = word.lineHeight > 0 && inner.height >= kMaxShareOfHeight * word.lineHeight;
  const int bandH =
      std::min(inner.height, tallEnough ? word.lineHeight : std::max(kMinBandHeight, inner.height / kMaxShareOfHeight));
  l.band = Box{inner.x, inner.y + inner.height - bandH, inner.width, bandH};

  // Beside the word the tick is about its capitals' height and stands on its baseline; alone it is
  // centred in the band.
  const int wordY = l.band.y;
  const int baseline = wordY + word.ascender;
  const int tickBeside = std::max(kMinTickHeight, std::min(kMaxTickHeight, word.ascender * 2 / 3));
  const int tickAlone = std::max(kMinTickHeight, std::min(kMaxTickHeight, bandH - 6));
  const int besideW = tickBeside * 4 / 3;
  const int gap = tickBeside / 2;
  const int both = besideW + gap + word.width;
  l.showWord = tallEnough && word.width > 0 && baseline <= l.band.y + bandH && both + 2 * kSidePadding <= inner.width;

  const int tickH = l.showWord ? tickBeside : tickAlone;
  const int tickW = tickH * 4 / 3;
  if (tickH > bandH || tickW + 2 * kSidePadding > inner.width) return l;  // the band alone
  // drawLine thickens a stroke downwards only, so across a 45 degree arm it is about 0.7 of this: 4
  // gives the full-size tick the weight of the bold word beside it.
  l.stroke = std::max(2, std::min(4, tickH / 4 + 1));

  const int startX = inner.x + (inner.width - (l.showWord ? both : tickW)) / 2;
  const int tickY = l.showWord ? baseline - tickH : l.band.y + (bandH - tickH) / 2;
  l.tick = Box{startX, tickY, tickW, tickH};
  if (l.showWord) {
    l.wordX = startX + tickW + gap;
    l.wordY = wordY;
  }
  return l;
}

}  // namespace FinishedCoverMark
