#pragma once

#include <algorithm>
#include <cstdint>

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

// How a page laid out alone after such a page ends, so that the pages come back to the chapter's own with nothing read
// twice and no page much shorter than the rest.
enum class Ending : uint8_t {
  Full,        // where its text runs out of room
  AtNextPage,  // where the chapter's next page begins, which the reader goes on with
  Shorter,     // a little early (PagePreview::shorter): the chapter's next page begins too soon to end there
};

// The page begins at the offset `from`, inside the chapter's page that starts at `pageStart`; `nextStart`: where the
// one after that does. Three quarters of a page are enough to end there; each shorter page brings that nearer by an
// eighth.
constexpr Ending endingFrom(const uint32_t from, const uint32_t pageStart, const uint32_t nextStart) {
  if (nextStart <= from || from < pageStart) return Ending::Full;
  return uint64_t{nextStart - from} * 4 >= uint64_t{nextStart - pageStart} * 3 ? Ending::AtNextPage : Ending::Shorter;
}

}  // namespace LayoutPreviewPages
