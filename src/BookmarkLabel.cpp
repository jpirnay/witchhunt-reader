#include "BookmarkLabel.h"

#include <Epub/BookMetadataCache.h>
#include <I18n.h>
#include <Utf8.h>

#include "BookmarkFile.h"

namespace BookmarkLabel {

std::string chapterTitle(BookMetadataCache& book, const int spineIndex, const bool sectionsForPoorToc) {
  // A bookmark can outlive the book it was made in, replaced by another at the same path.
  if (!book.isLoaded() || spineIndex < 0 || spineIndex >= book.getSpineCount()) return {};
  if (sectionsForPoorToc && !book.isTocReliable()) return {};
  const int tocIndex = book.getSpineEntry(spineIndex).tocIndex;
  if (tocIndex < 0 || tocIndex >= book.getTocCount()) return {};
  return book.getTocEntry(tocIndex).title;
}

std::string chapter(const std::string& chapterTitle, const Bookmark& bookmark) {
  if (!chapterTitle.empty()) return chapterTitle;
  return tr(STR_SECTION_PREFIX) + std::to_string(bookmark.spineIndex + 1);
}

std::string page(const Bookmark& bookmark) {
  if (!bookmark.hasPage()) return {};
  return tr(STR_PAGE_PREFIX) + std::to_string(bookmark.pageNumber + 1);
}

std::string asName(std::string chapter, const Bookmark& bookmark) {
  std::string suffix = page(bookmark);
  if (!suffix.empty()) suffix.insert(0, " - ");
  const size_t room = bookmark_file::kMaxNameBytes - suffix.size();
  if (chapter.size() > room) chapter.resize(utf8SafeTruncateBuffer(chapter.data(), static_cast<int>(room)));
  return chapter + suffix;
}

}  // namespace BookmarkLabel
