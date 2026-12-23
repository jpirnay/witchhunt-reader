#pragma once

#include <string>

#include "Bookmark.h"

class BookMetadataCache;

// What a list shows for a bookmark with no name of its own: its chapter and page.
namespace BookmarkLabel {

// The title of the chapter a spine item belongs to, from the book's loaded cache. Empty when there is none.
std::string chapterTitle(BookMetadataCache& book, int spineIndex);

// "Chapter - p12"; without a title "Section 3, p12", the spine item's number.
std::string inChapter(const std::string& chapterTitle, const Bookmark& bookmark);

// "p12", for a book whose pages are counted through.
std::string pageOnly(const Bookmark& bookmark);

}  // namespace BookmarkLabel
