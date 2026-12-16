#pragma once

#include <algorithm>

// Which page of a chapter laid out anew stands where a page laid out alone (LayoutPreview) does. That page starts at
// the text the reader had at the top, and the chapter's own pages start elsewhere, so it lies across two of them. The
// answers come from the page of three offsets in the chapter's visible text; a run of pages can share one offset (a
// picture's page, and the text after it), and the lookup answers its last page (Section::getPageForVisibleTextOffset).
namespace LayoutPreviewPages {

// The page a turn forward goes to: the one holding the first text, or the picture, after the page laid out alone.
// `last`: the page of the last character on that page, and for a picture's, which has none, of the one before it, -1 at
// the chapter's start. `next`: the page of the text after it. Never the chapter's first: the page laid out alone stands
// for the one before.
constexpr int pageAfter(const int last, const int next, const bool picture) {
  return std::max(1, std::min(next, last + (picture ? 2 : 1)));
}

// The page a turn back goes to: the one holding the last text, or the picture, before the page laid out alone.
// `before`: the page of the character before it. `at`: the page of its own first character. `picture`: it starts with
// one.
constexpr int pageBefore(const int before, const int at, const bool picture) {
  return before == at || picture ? before : at - 1;
}

}  // namespace LayoutPreviewPages
