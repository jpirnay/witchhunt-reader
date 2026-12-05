#pragma once

// The end of a book in the percent a page reports. 100 % says the book was read to its last page, so the last page
// reports it and no other page does. The EPUB reader counts a page from its top, so without this the last page alone
// read short of 100 % on Home (95 % on the last of 10 pages of a last chapter that is half the book), while rounding
// read a long book's last pages as 100 % before its end. progress.bin's percent (Home, the Library), the plugin events
// and the sleep screen all take it from here.
//
// The same fix upstream: crosspoint-reader PR #4552 (bookPercentAtPageEnd in src/util/BookEnd.h), unmerged.
namespace BookEnd {

// The whole percent page `page` of spine item `spineIndex` reports, from `percent`, where the page falls in the book
// rounded as the caller shows it: 100 on the book's last page, the last page of the last spine item, and at most 99 on
// any other. `pageCount` is the chapter's final page count; 0, a page turned while the chapter was still being laid
// out, is no end, nor is a page of a book with no spine items known.
constexpr int pagePercent(const int percent, const int spineIndex, const int spineCount, const int page,
                          const int pageCount) {
  const bool lastPage = spineCount > 0 && pageCount > 0 && spineIndex + 1 >= spineCount && page + 1 >= pageCount;
  if (lastPage) return 100;
  return percent < 0 ? 0 : percent > 99 ? 99 : percent;
}

}  // namespace BookEnd
