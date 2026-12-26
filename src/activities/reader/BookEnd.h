#pragma once

#include <Epub/ProgressPpb.h>

// The end of a book in the percent a page reports. 100 % says the book was read to its last page, so the last page
// reports it and no other page does. The EPUB reader counts a page from its top, so without this the last page alone
// read short of 100 % on Home (95 % on the last of 10 pages of a last chapter that is half the book), while rounding
// read a long book's last pages as 100 % before its end. progress.bin's percent (Home, the Library), the plugin events
// and the sleep screen all take it from here.
//
// The same fix upstream: crosspoint-reader PR #4552 (bookPercentAtPageEnd in src/util/BookEnd.h), unmerged.
namespace BookEnd {

// What a turn on from the last page of a chapter leads to.
enum class PastLastPage {
  NextChapter,
  BookFinished,  // the finished-book screen, which records the book as read
  Stay,          // nothing to turn to
};

// That for the last page of spine item `spineIndex`. `textGoesOn`: that page is not the end of its text, only the
// last one that could be laid out (Section::endsBeforeItsText()), so the book is not finished there.
constexpr PastLastPage pastLastPage(const int spineIndex, const int spineCount, const bool textGoesOn) {
  if (spineIndex + 1 < spineCount) return PastLastPage::NextChapter;
  return spineIndex + 1 == spineCount && !textGoesOn ? PastLastPage::BookFinished : PastLastPage::Stay;
}

// The whole percent page `page` of spine item `spineIndex` reports, from `percent`, where the page falls in the book
// rounded as the caller shows it: 100 on the book's last page, the last page of the last spine item, and at most 99 on
// any other. `pageCount` is the chapter's final page count; 0, a page turned while the chapter was still being laid
// out, is no end, nor is a page of a book with no spine items known, nor one whose chapter's text goes on after it.
constexpr int pagePercent(const int percent, const int spineIndex, const int spineCount, const int page,
                          const int pageCount, const bool textGoesOn = false) {
  const bool lastPage =
      spineCount > 0 && pageCount > 0 && spineIndex + 1 >= spineCount && page + 1 >= pageCount && !textGoesOn;
  if (lastPage) return 100;
  return percent < 0 ? 0 : percent > 99 ? 99 : percent;
}

// Where a page falls in the book, as the status bar, the reader's menu and "Go to %" show it, in whole percents: at
// most 99 % in a chapter whose text goes on after its last page, which is as near the end as the reader can come.
constexpr ProgressPpb shownProgress(const ProgressPpb inBook, const bool textGoesOn) {
  constexpr ProgressPpb kMost = ProgressPpb::of(99, 100);
  return textGoesOn && inBook > kMost ? kMost : inBook;
}

// The same for a book of pages alone (XTC): where the bottom of page `page` of `pageCount` falls,
// rounded half up, under the rule above. Rounded alone, the last pages of a book of 200 pages or more read 100, and
// Home and the Library marked it Finished before its end. 0 when the count or the page is unknown.
constexpr int pagesPercent(const int page, const int pageCount) {
  if (pageCount <= 0 || page < 0) return 0;
  if (page + 1 >= pageCount) return 100;
  const long percent = (static_cast<long>(page + 1) * 200L + pageCount) / (2L * pageCount);
  return pagePercent(static_cast<int>(percent), 0, 1, page, pageCount);
}

}  // namespace BookEnd
