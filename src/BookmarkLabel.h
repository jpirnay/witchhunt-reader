#pragma once

#include <string>

#include "Bookmark.h"

class BookMetadataCache;

// What a list shows for a bookmark with no name of its own: its chapter as the title, its page as the value.
namespace BookmarkLabel {

// The title of the chapter a spine item belongs to, from the book's loaded cache. Empty when there is none, and with
// `sectionsForPoorToc` (the setting syntheticTocFallback) when the TOC names too little of the book to go by, which
// is when Epub lists sections.
std::string chapterTitle(BookMetadataCache& book, int spineIndex, bool sectionsForPoorToc);

// The title, or "Section 3", the spine item's number, without one.
std::string chapter(const std::string& chapterTitle, const Bookmark& bookmark);

// "p12". Empty while its chapter is not laid out (Bookmark::hasPage).
std::string page(const Bookmark& bookmark);

// "Chapter - p12", what a rename starts from. The chapter is shortened where the whole would be longer than a name may
// be, so that the page stays. The chapter alone when there is no page to show.
std::string asName(std::string chapter, const Bookmark& bookmark);

}  // namespace BookmarkLabel
