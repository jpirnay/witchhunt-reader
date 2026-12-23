#include "BookmarkLabel.h"

#include <Epub/BookMetadataCache.h>
#include <I18n.h>

namespace BookmarkLabel {

std::string chapterTitle(BookMetadataCache& book, const int spineIndex) {
  // A bookmark can outlive the book it was made in, replaced by another at the same path.
  if (!book.isLoaded() || spineIndex < 0 || spineIndex >= book.getSpineCount()) return {};
  const int tocIndex = book.getSpineEntry(spineIndex).tocIndex;
  if (tocIndex < 0 || tocIndex >= book.getTocCount()) return {};
  return book.getTocEntry(tocIndex).title;
}

std::string inChapter(const std::string& chapterTitle, const Bookmark& bookmark) {
  if (!chapterTitle.empty()) return chapterTitle + " - " + pageOnly(bookmark);
  return tr(STR_SECTION_PREFIX) + std::to_string(bookmark.spineIndex + 1) + ", " + pageOnly(bookmark);
}

std::string pageOnly(const Bookmark& bookmark) { return tr(STR_PAGE_PREFIX) + std::to_string(bookmark.pageNumber + 1); }

}  // namespace BookmarkLabel
