#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

// Which page of a chapter laid out anew stands where a page laid out alone (LayoutPreview) does. That page starts at
// the text the reader had at the top, and the chapter's own pages start elsewhere, so it lies across two of them. The
// answers come from the page of three offsets in the chapter's visible text; a run of pages can share one offset (a
// picture's page, and the text after it), and the lookup answers its last page (Section::getPageForVisibleTextOffset).
namespace LayoutPreviewPages {

// The page the page laid out alone counts as: the one before the first text, or the picture, after it. `last`: the page
// of the last character on it, and for a picture's, which has none, of the one before it, -1 at the chapter's start.
// `next`: the page of the text after it.
constexpr int standsFor(const int last, const int next, const bool picture) {
  return std::max(0, std::min(next - 1, last + (picture ? 1 : 0)));
}

// Where a turn goes when what comes next is no text of the chapter's (a picture, a rule, a list item's marker, a
// table): it has the offset of the text after it, and can be on any page with that offset, or on the one before them.
// It is right after the element the page laid out alone ends with, or for a turn back right before its first, and the
// chapter has that element too. These are the pages to look for it on, in order; no more, for they are read from the
// card under the render lock.
struct Pages {
  static constexpr int kInARow = 3;
  int page[kInARow + 2] = {};
  int count = 0;
  constexpr void add(const int number) { page[count++] = number; }
};
// The first of them that has the element, and whether it is the page's first or last.
struct Found {
  int page = 0;
  bool first = false;
  bool last = false;
};

// Forward. `last`, `next`: the pages of the characters before and after the turn, `last` 0 where there is none before.
// Not on `next` for a page with text: its last line may be broken otherwise than the chapter's, and one like it there
// comes after what is looked for.
constexpr Pages pagesForward(const int last, const int next, const bool hasText) {
  Pages pages;
  if (last >= next) return pages;
  const int end = std::min(hasText ? next - 1 : next, last + Pages::kInARow - 1);
  for (int page = last; page <= end; ++page) pages.add(page);
  return pages;
}
// Not found, or not read: `last`, which has some of it again, and passes nothing over.
constexpr int pageForward(const int last, const int next, const std::optional<Found>& found) {
  if (!found) return last;
  return found->last ? std::min(found->page + 1, next) : found->page;
}

// Back. `before`: the page of the character before the page laid out alone, -1 where there is none. `at`: the page of
// its own first one, or for a page without text of the one after it. `before` is looked on last, and only when no page
// between the two was left out; nor is `at` then without text, for what is like the element there can be past the page.
constexpr Pages pagesBack(const int before, const int at, const bool hasText) {
  Pages pages;
  if (before >= at) return pages;
  const int end = std::min(at - 1, before + Pages::kInARow);
  for (int page = before + 1; page <= end; ++page) pages.add(page);
  if (hasText || end == at - 1) pages.add(at);
  if (before >= 0 && end == at - 1) pages.add(before);
  return pages;
}
// -1: the page is the chapter's first. Not found, or not read: `at`, which has some of it again. Without text that can
// be past the page, and what is between would not be shown by a turn on either: `before`, however far back that is.
constexpr int pageBack(const int before, const int at, const bool hasText, const std::optional<Found>& found) {
  if (!found) return hasText ? at : std::max(before, 0);
  return found->first ? std::max(found->page - 1, before) : found->page;
}

// Whether the place found for the page after one laid out alone is another page's. Text ends at a later offset than it
// starts at. A picture's page does not: the text after it has the picture's own offset, and its place has to come after
// a picture (PagePreview::pastPicture). It does not where the two are in one paragraph, <p><img/>Text</p>, which the
// text is laid out from: that is the picture's page again.
constexpr bool movesOn(const uint32_t offset, const uint32_t nextOffset, const bool pastPicture) {
  return nextOffset > offset || pastPicture;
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
