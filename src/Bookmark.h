#pragma once

#include <cstdint>
#include <string>

struct Bookmark {
  uint16_t spineIndex;
  uint16_t pageNumber;
  std::string name;  // optional user-provided label (empty = use default)

  // From here on a number is no page, only the name of a bookmark in a chapter that is not laid out yet
  // (TxtStateMigration): as many as the reader of text files kept of a book, above any chapter's last page. In the
  // number itself, for the global index keeps nothing else about a bookmark.
  static constexpr uint16_t kFirstUnlaid = UINT16_MAX - 1023;
  static constexpr bool isPage(const uint16_t number) { return number < kFirstUnlaid; }
  [[nodiscard]] bool hasPage() const { return isPage(pageNumber); }

  bool operator==(const Bookmark&) const = default;
};

// What finds a starred page's text again once the chapter is laid out anew (another font, size, margin, spacing):
// the page number belongs to one layout, the KOReader XPath of the page's first text to none, and neither does the
// text's offset in the chapter, while the section format it was counted under stands. Kept by one book's
// BookmarkStore beside its Bookmarks, not in them: the list of all books' bookmarks needs none of this, so it stays
// out of global_bookmarks.bin.
struct StarAnchor {
  static constexpr uint32_t kNoOffset = UINT32_MAX;
  // A layout no section has been given: the text is known, its page is not (TxtStateMigration).
  static constexpr uint32_t kNotLaidOut = 1;

  // Section::layoutFingerprint() of the layout pageNumber was counted in, and that layout's page count for the
  // chapter. 0: not known: a bookmark from older firmware, whose page is taken as
  // counted in the layout its chapter is first shown complete in (StarAnchoring::settleKnown).
  uint32_t layout = 0;
  uint16_t pageCount = 0;
  // ChapterXPathIndexer's name for the text the page starts with, the one a KOReader push sends: what the text is,
  // whatever counts it. Empty: none yet, or none to be had.
  std::string xpath;
  // Where that text starts in the chapter (Section::getVisibleTextOffsetForPage, VisibleText.h), and the section
  // format it was counted under (Section::formatVersion()): from the page when the star was made, or from resolving
  // the XPath. The count is about the book's source, not its layout, so a relayout needs nothing else; under another
  // format the XPath is resolved again, and the old count is only what there is without one. kNoOffset and 0: not
  // known. kNoOffset and a format: under that one the XPath names no text of the chapter, which costs a parse to find
  // out (isLost()).
  uint32_t offset = kNoOffset;
  uint8_t offsetFormat = 0;
  // Pages with nothing but pictures start at the offset of the text after them, and are named by its XPath. For one of
  // those, which of the pages before the page with that text it is, 0 the first, and how many there were (0: not
  // known). kOnText: the page with the text. kPictureNotSaid: a bookmark from before this was written, or one whose
  // text was not known yet when it was made (EpubProgressRecord::PicturePage).
  static constexpr uint16_t kPictureNotSaid = UINT16_MAX;
  static constexpr uint16_t kOnText = UINT16_MAX - 1;
  uint16_t picture = kPictureNotSaid;
  uint16_t pictures = 0;

  [[nodiscard]] bool isLost(const uint8_t format) const {
    return !xpath.empty() && offset == kNoOffset && offsetFormat == format;
  }
};
