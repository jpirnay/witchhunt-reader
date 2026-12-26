#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// How big the button hint boxes are and where they sit once a label needs more than the tuned box.
//
// Both kinds of hint box used to be a fixed size: 80/106 px along the bottom strip, 78/80 px up
// the side. That is room for "Up" and "Right", not for "Вверх / Вкладка" or "Вправо / Вкладка":
// the side labels ran out of both ends of their boxes and over each other, the bottom ones were
// clipped to "Вправо ..." with room to spare on the strip (issue #446).
//
// So a box now grows to fit its label, by one rule for both kinds -- as far as the label needs,
// never smaller than the tuned box, never past the room it has (grow()) -- and only a label that
// still does not fit is shrunk and then clipped (BaseTheme::fitHintLabel()). Along the bottom a long
// label may also take what its neighbours do not need (shareBottom()): on the Murphy's 60 px boxes
// "Abbrechen" was clipped beside two empty ones. Labels that fit the
// tuned boxes leave every box exactly where it was measured to sit.
//
// Everything here is in the PANEL coordinates (the Portrait draw frame) the themes draw the
// hints in, whatever the orientation, and is pure arithmetic so it is host-testable.
namespace HintLayout {

// As long as `needed`, never shorter than the theme's tuned `base`, never longer than `room`.
// When even `base` does not fit the room, base wins: that is the size the box always had.
constexpr int grow(const int base, const int needed, const int room) { return std::max(base, std::min(needed, room)); }

// ---- Bottom strip ------------------------------------------------------------------------------
//
// A grown box may take an equal share of the panel (all four at that width still fit). It stays
// centred on its tuned position where it can, and the boxes are pushed apart only as far as they
// must be to keep clear of each other and of the panel edges: the least-squares placement under
// those constraints. A long label moves its neighbours a few pixels at most.

inline constexpr int BOTTOM_COUNT = 4;
// Text margin inside a bottom box, both ends together.
inline constexpr int BOTTOM_LABEL_PADDING = 4;
// Closest a grown box may come to its neighbour and to the panel edge. A tuned layout that
// already sits closer than this keeps its own spacing.
inline constexpr int BOTTOM_MIN_GAP = 4;
inline constexpr int BOTTOM_EDGE_MARGIN = 4;

// The tuned box, unless four of them would not fit the panel: then an equal share of it. Without
// this a 240 px panel kept 80 px boxes, and the last one started off-screen.
constexpr int bottomBase(const int screenWidth, const int tuned) { return std::min(tuned, screenWidth / BOTTOM_COUNT); }

namespace detail {
inline int gapAfter(const int base, const int (&tuned)[BOTTOM_COUNT], const int i) {
  return std::min(BOTTOM_MIN_GAP, tuned[i + 1] - tuned[i] - base);
}
inline int leftMargin(const int (&tuned)[BOTTOM_COUNT]) { return std::min(BOTTOM_EDGE_MARGIN, tuned[0]); }
inline int rightMargin(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT]) {
  return std::min(BOTTOM_EDGE_MARGIN, screenWidth - tuned[BOTTOM_COUNT - 1] - base);
}
// What is left of the panel for the boxes once the gaps and margins are taken out.
inline int bottomRoom(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT]) {
  int room = screenWidth - leftMargin(tuned) - rightMargin(screenWidth, base, tuned);
  for (int i = 0; i + 1 < BOTTOM_COUNT; ++i) room -= gapAfter(base, tuned, i);
  return room;
}
}  // namespace detail

// The widest a bottom box may grow while no neighbour gives way: an equal share of the room, and never
// more than a quarter of the panel. Never less than `base`.
inline int bottomMaxWidth(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT]) {
  const int room = detail::bottomRoom(screenWidth, base, tuned);
  return std::max(base, std::min(room / BOTTOM_COUNT, screenWidth / BOTTOM_COUNT));
}

// The width of each bottom box, given what its label needs with its margin (0: no label). While every label fits a
// fair quarter this is grow(). Otherwise the boxes with room to spare give it up, down to two thirds of `base` with a
// label, so that a finger still finds it, and a third without. Returns whether every label got what it needs; where
// not, the widest boxes are the ones cut.
inline bool shareBottom(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT],
                        const int (&needed)[BOTTOM_COUNT], int (&out)[BOTTOM_COUNT]) {
  const int fair = bottomMaxWidth(screenWidth, base, tuned);
  if (*std::max_element(needed, needed + BOTTOM_COUNT) <= fair) {
    for (int i = 0; i < BOTTOM_COUNT; ++i) out[i] = grow(base, needed[i], fair);
    return true;
  }
  int least[BOTTOM_COUNT];
  int spare = detail::bottomRoom(screenWidth, base, tuned);
  for (int i = 0; i < BOTTOM_COUNT; ++i) {
    least[i] = needed[i] > 0 ? std::max(needed[i], base * 2 / 3) : base / 3;
    out[i] = std::max(base, needed[i]);
    spare -= out[i];
  }
  for (; spare < 0; ++spare) {
    int from = 0;
    for (int i = 1; i < BOTTOM_COUNT; ++i) {
      if (out[i] - least[i] > out[from] - least[from]) from = i;
    }
    if (out[from] <= least[from]) from = static_cast<int>(std::max_element(out, out + BOTTOM_COUNT) - out);
    --out[from];
  }
  return std::equal(out, out + BOTTOM_COUNT, needed, [](const int width, const int need) { return width >= need; });
}

// What is left of a hint label without the arrow in front of its word, for one that has no room for both: "Back" of
// "« Back". The arrow of "» / Options" is a label of its own and stays.
inline const char* withoutArrow(const char* label) {
  for (const char* arrow : {"\xC2\xAB ", "\xC2\xBB ", ">> "}) {
    const size_t length = strlen(arrow);
    if (strncmp(label, arrow, length) == 0 && label[length] != '/' && label[length] != '\0') return label + length;
  }
  return label;
}

// Left edge of each bottom box, given each box's width (as shareBottom() has them).
inline void placeBottom(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT],
                        const int (&widths)[BOTTOM_COUNT], int (&out)[BOTTOM_COUNT]) {
  // Shift each box's wanted left edge by the room the boxes before it need. The constraint
  // "box i+1 starts after box i plus the gap" then becomes "the shifted values never decrease",
  // which pool-adjacent-violators solves exactly: pool any run that decreases into its mean.
  int offset[BOTTOM_COUNT];
  int target[BOTTOM_COUNT];
  for (int i = 0; i < BOTTOM_COUNT; ++i) {
    offset[i] = i == 0 ? 0 : offset[i - 1] + widths[i - 1] + detail::gapAfter(base, tuned, i - 1);
    target[i] = tuned[i] + (base - widths[i]) / 2 - offset[i];  // centred on the tuned box
  }

  int sum[BOTTOM_COUNT];
  int count[BOTTOM_COUNT];
  int blocks = 0;
  for (int i = 0; i < BOTTOM_COUNT; ++i) {
    sum[blocks] = target[i];
    count[blocks] = 1;
    ++blocks;
    while (blocks > 1 && sum[blocks - 2] * count[blocks - 1] > sum[blocks - 1] * count[blocks - 2]) {
      sum[blocks - 2] += sum[blocks - 1];
      count[blocks - 2] += count[blocks - 1];
      --blocks;
    }
  }

  // Keep the whole run on the panel. Clamping a non-decreasing sequence keeps it
  // non-decreasing, so the gaps survive.
  const int lo = detail::leftMargin(tuned);
  const int hi =
      screenWidth - detail::rightMargin(screenWidth, base, tuned) - widths[BOTTOM_COUNT - 1] - offset[BOTTOM_COUNT - 1];
  if (hi < lo) {  // widths beyond bottomMaxWidth(): nothing sensible to do but the tuned layout
    std::copy(tuned, tuned + BOTTOM_COUNT, out);
    return;
  }
  for (int b = 0, i = 0; b < blocks; ++b) {
    const int value = std::clamp(sum[b] / count[b], lo, hi);
    for (int k = 0; k < count[b]; ++k, ++i) out[i] = value + offset[i];
  }
}

// Whether every label stands over its own key: its middle nearer to its tuned box than to another. `needed` is 0 for
// a box without a label, `x` as placeBottom() has it.
inline bool atOwnKeys(const int base, const int (&tuned)[BOTTOM_COUNT], const int (&needed)[BOTTOM_COUNT],
                      const int (&widths)[BOTTOM_COUNT], const int (&x)[BOTTOM_COUNT]) {
  for (int i = 0; i < BOTTOM_COUNT; ++i) {
    if (needed[i] == 0) continue;
    const auto offKey = [&](const int key) { return std::abs(2 * x[i] + widths[i] - 2 * tuned[key] - base); };
    for (int key = 0; key < BOTTOM_COUNT; ++key) {
      if (offKey(key) < offKey(i)) return false;
    }
  }
  return true;
}

// How a label is drawn, from the first choice to the last before it is cut: in the strip's face, in the smaller one,
// and in that without its arrow.
enum class LabelForm : uint8_t { Full, Small, Bare };

// shareBottom() for labels `labelWidth(i, form)` wide, 0 for none: all in full if they fit, else the long ones small,
// else all of them, else bare. `overKeys`: the boxes stand over the four keys, so a step that pushes a label next to
// another one's key counts only when no step leaves every label at its own.
template <typename LabelWidth>
void fitBottom(const int screenWidth, const int base, const int (&tuned)[BOTTOM_COUNT], const bool overKeys,
               const LabelWidth& labelWidth, int (&out)[BOTTOM_COUNT]) {
  const int fair = bottomMaxWidth(screenWidth, base, tuned);
  constexpr LabelForm steps[][2] = {{LabelForm::Full, LabelForm::Full},  // {those within a quarter, the longer ones}
                                    {LabelForm::Full, LabelForm::Small},
                                    {LabelForm::Small, LabelForm::Small},
                                    {LabelForm::Bare, LabelForm::Bare}};
  int firstWhole[BOTTOM_COUNT];
  bool anyWhole = false;
  for (const auto& [within, longer] : steps) {
    int needed[BOTTOM_COUNT];
    for (int i = 0; i < BOTTOM_COUNT; ++i) {
      const bool fits = labelWidth(i, LabelForm::Full) + BOTTOM_LABEL_PADDING <= fair;
      const int width = labelWidth(i, fits ? within : longer);
      needed[i] = width > 0 ? width + BOTTOM_LABEL_PADDING : 0;
    }
    if (!shareBottom(screenWidth, base, tuned, needed, out)) continue;
    if (!overKeys) return;
    int x[BOTTOM_COUNT];
    placeBottom(screenWidth, base, tuned, out, x);
    if (atOwnKeys(base, tuned, needed, out, x)) return;
    if (!anyWhole) std::copy(out, out + BOTTOM_COUNT, firstWhole);
    anyWhole = true;
  }
  if (anyWhole) std::copy(firstWhole, firstWhole + BOTTOM_COUNT, out);
}

// The tuned positions of a strip whose keys are measured on the case: each box centred over its key, `keyPermille` of
// the way across. The keys are two pairs; a pair whose boxes are wider than its keys lie apart shares the border
// between them, over the middle of the pair.
inline void bottomAtKeys(const int screenWidth, const int boxWidth, const int (&keyPermille)[BOTTOM_COUNT],
                         int (&out)[BOTTOM_COUNT]) {
  for (int pair = 0; pair < BOTTOM_COUNT; pair += 2) {
    const int first = screenWidth * keyPermille[pair] / 1000;
    const int second = screenWidth * keyPermille[pair + 1] / 1000;
    const int apart = std::max(second - first, boxWidth - 1);
    out[pair] = (first + second - apart - boxWidth) / 2;
    out[pair + 1] = out[pair] + apart;
  }
}

// ---- Side (Up/Down) boxes ----------------------------------------------------------------------
//
// The column they stand in is reserved along the panel's whole edge -- getContentRect() takes
// sideButtonHintsWidth off it from end to end -- so a box can simply be longer, within the
// stretch of the column nothing else is drawn in.

// Text margin inside a side box, both ends together.
inline constexpr int SIDE_LABEL_PADDING = 8;

// The stretch of the column the boxes may occupy, as [top, bottom).
struct Span {
  int top;
  int bottom;
};

// Which panel end the screen header (the logical top) lies across, if it crosses the side
// column at all: Portrait puts it at the panel top, PortraitInverted at the panel bottom, and
// in landscape the logical top runs along a different panel edge entirely.
enum class HeaderEdge : uint8_t { None, PanelTop, PanelBottom };

// The bottom hint strip always sits on the panel's bottom edge (drawButtonHints() draws in
// panel coordinates too), so that end is always taken. In PortraitInverted the header lies
// beyond it, since getContentRect() puts the strip at the logical top there.
constexpr Span sideFreeSpan(const int screenHeight, const int bottomStripHeight, const int headerBand,
                            const HeaderEdge header) {
  Span span{0, screenHeight - bottomStripHeight};
  if (header == HeaderEdge::PanelTop) span.top = headerBand;
  if (header == HeaderEdge::PanelBottom) span.bottom -= headerBand;
  return span;
}

struct Box {
  int y;
  int height;
};

struct Stack {
  Box up;
  Box down;
};

// X4: both boxes in one column, Up above Down. `junction` is the bottom edge of Up's tuned box
// and Down starts `gap` below it. Up grows upwards and Down downwards, so the pair stays centred
// on the two buttons; both take the same length, the longer label's, so they read as a pair.
constexpr Stack sideStacked(const int junction, const int gap, const int base, const int needed, const Span span) {
  const int room = std::min(junction - span.top, span.bottom - (junction + gap));
  const int length = grow(base, needed, room);
  return {{junction - length, length}, {junction + gap, length}};
}

// X3: one box on each side edge, level with its button. Grows equally both ways from `centre`.
constexpr Box sideCentred(const int centre, const int base, const int needed, const Span span) {
  const int room = 2 * std::min(centre - span.top, span.bottom - centre);
  const int length = grow(base, needed, room);
  return {centre - length / 2, length};
}

// Keys whose heights are measured on the case (ButtonGeometry::Layout::sideKeysMeasured): each box centred on its
// own key, moved along the column where that would take it out of the free stretch -- a key beside the header gets
// its box right under the header.

// A box alone on its edge.
constexpr Box sideAtKey(const int centre, const int base, const int needed, const Span span) {
  const int length = grow(base, needed, span.bottom - span.top);
  return {std::max(span.top, std::min(centre - length / 2, span.bottom - length)), length};
}

// Up and Down on the same edge, Up the higher one: of one length, so they read as a pair, and `gap` apart at the least.
constexpr Stack sideAtKeys(const int upCentre, const int downCentre, const int gap, const int base, const int needed,
                           const Span span) {
  const int length = grow(base, needed, (span.bottom - span.top - gap) / 2);
  const Box up = sideAtKey(upCentre, length, length, Span{span.top, span.bottom - length - gap});
  return {up, sideAtKey(downCentre, length, length, Span{up.y + length + gap, span.bottom})};
}

}  // namespace HintLayout
