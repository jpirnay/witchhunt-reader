#pragma once

#include <HalStorage.h>
#include <SaxParser/SaxParser.h>

#include <cstddef>
#include <cstdint>
#include <string>

// One page of a chapter laid out again from the place it is on, without the pages before it: what the reader's Layout
// panel shows of a change (docs/design/layout-preview.md). The place is a position in the chapter's XHTML, found once
// (PagePreviewFinder); a Section given it feeds its parser the elements open there and the text from there on, and
// stops after the first page (Section::setPagePreview).

// Where the page starts in the chapter's XHTML, and the start tags of the elements open there, <body> first.
struct PagePreview {
  struct Tag {
    uint32_t begin;  // its '<' in the file
    uint16_t items;  // an <ol>'s items that ended before the page, which its next one's number counts on from
  };
  static constexpr uint8_t kMaxTags = 64;  // as deep as the SAX parser reports elements

  // The visible-text offset (VisibleText.h) of the first text from `begin` on.
  uint32_t offset = 0;
  uint32_t begin = 0;
  Tag tags[kMaxTags]{};
  uint8_t tagCount = 0;
  bool splitsRow = false;  // inside a table's row that the page's layout set as paragraphs, not at its start
  // Set by the build: the offset the page after the preview's starts at; UINT32_MAX, the chapter ends on it.
  uint32_t end = UINT32_MAX;

  // The chapter's start: it is fed as it stands.
  bool fromStart() const { return tagCount == 0; }
};

// Finds a page's PagePreview: reads the chapter's XHTML through the SAX parser, counting its visible text as the layout
// parser does, up to the page's offset. In steps, for it may have a long chapter to read: the parse alone, no layout.
class PagePreviewFinder {
 public:
  enum class Step : uint8_t { More, Found, Failed };
  // What the page's first element is: a line of text; rows of a table, which start on the page whole; or a picture or
  // a rule, whose place is the first tag after the text before it.
  enum class Starts : uint8_t { Text, Table, Other };

  PagePreviewFinder() = default;
  PagePreviewFinder(const PagePreviewFinder&) = delete;
  PagePreviewFinder& operator=(const PagePreviewFinder&) = delete;

  // `path`: the chapter's XHTML on the card (Section::sectionHtmlCachePath). `offset`: the page's
  // (Section::getVisibleTextOffsetForPage). False without the file or the memory for the parser's state (~5 KB, freed
  // with this object).
  bool begin(const std::string& path, uint32_t offset, Starts starts);
  // Reads for about `budgetMs` (0: to the end). Failed: the offset is past the chapter's text, or the chapter does not
  // parse.
  Step step(uint32_t budgetMs);
  // After Found.
  const PagePreview& found() const { return found_; }

 private:
  enum class Kind : uint8_t { Other, OrderedList, OtherList, Item, Table, Row };
  struct Open {
    uint32_t begin;    // its '<'
    uint32_t visible;  // the visible text before it
    uint16_t items;    // an ordered list's items that have ended
    Kind kind;
  };

  static void onStart(void* self, const char* name, const char** atts);
  static void onEnd(void* self, const char* name);
  static void onText(void* self, const char* text, int len);
  static void onDefault(void* self, const char* text, int len);
  static Kind kindOf(const char* name);

  // The innermost list open below `depth`, or -1.
  int listBelow(int depth) const;
  // The page starts at `begin`, in the element at `depth` of the stack: the elements under it are open there.
  void settle(int depth, uint32_t begin, uint32_t offset);
  // The page's first text is the character at `at`, just read.
  void settleAtText(uint32_t at);

  SaxParser parser_;
  HalFile file_;
  uint32_t target_ = 0;
  Starts starts_ = Starts::Text;
  bool done_ = false;

  Open open_[PagePreview::kMaxTags]{};
  int depth_ = 0;       // of open_, every element counted; <body> is at bodyDepth_
  int bodyDepth_ = -1;  // -1 before it
  int nonVisible_ = 0;  // > 0 inside head, script or style
  uint32_t visible_ = 0;

  // The file as it goes by, a window of it at a time.
  uint8_t window_[512]{};
  size_t filled_ = 0;
  size_t at_ = 0;
  uint32_t position_ = 0;  // in the file, of window_[at_]

  static constexpr uint32_t kNone = UINT32_MAX;
  uint32_t ampersand_ = kNone;  // the open entity's '&', read byte by byte
  uint32_t textBegin_ = kNone;  // past the text before the page, or the last line feed since, while no tag came
  uint32_t break_ = kNone;      // the last <br> since that text, while the element it is in is open
  int breakDepth_ = 0;
  PagePreview found_;
};
