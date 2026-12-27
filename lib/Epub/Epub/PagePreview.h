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
  // Set by the search for a page that starts with text: `begin` comes after a picture or a rule that stands before that
  // text. Not so where they are in one paragraph, which the page then begins with, the picture with it.
  bool pastPicture = false;
  // And that picture is in the paragraph the text goes on in: a small one, set in the text's own line or in the one
  // before it. The names of the elements do not tell which.
  bool afterLinePicture = false;
  // The page starts at a break of the book's own (Page::startsAtBreak, or ::endsAtBreak of the one before it): the
  // space above its first block is on it, and the blank lines before that.
  bool startsAtBreak = false;
  // Then: `begin` is the <br> that ends the line of the text before, which leaves no blank one.
  bool atLineEnd = false;
  // `begin` is text that comes after a block's end without a block of its own, or a small picture in that text's line:
  // a paragraph starts with it.
  bool opensParagraph = false;

  // How the page ends, set before its build, for a page that goes on from one laid out alone and is to bring the reader
  // back to the chapter's own pages. `breakAt`: before the line that starts at this offset, where one of those begins.
  // `shorter`: an eighth of the page early, its text alone; pictures and tables have the whole page.
  uint32_t breakAt = UINT32_MAX;
  bool shorter = false;

  // Set by the build: the offset the page after the preview's starts at; UINT32_MAX, the chapter ends on it.
  uint32_t end = UINT32_MAX;
  // And whether that page starts with a line of the chapter's text, which can be found by its offset: not with a
  // picture, a rule or a table, nor with words that are not in the source (a list item's marker, a picture's name, a
  // footnote's text shown in the line). Where a marker or a name starts its paragraph, text after it on the line will
  // do: that leads to the paragraph's start.
  bool endsAtText = false;
  // And whether the book ended this one: the next one's startsAtBreak.
  bool endsAtBreak = false;
  // Whether any of the chapter's text is on the page: `end` does not tell where the chapter ends on it.
  bool hasText = false;

  // The chapter's start: it is fed as it stands.
  bool fromStart() const { return tagCount == 0; }
};

// Reads a start tag: whether the byte ends it, the '>' outside a quoted value.
class StartTagEnd {
 public:
  bool operator()(const char c) {
    if (quote_ != 0) {
      if (c == quote_) quote_ = 0;
    } else if (c == '"' || c == '\'') {
      quote_ = c;
    }
    return c == '>' && quote_ == 0;
  }

 private:
  char quote_ = 0;
};

// Finds a page's PagePreview: reads the chapter's XHTML through the SAX parser, counting its visible text as the layout
// parser does, up to the page's offset. In steps, for it may have a long chapter to read: the parse alone, no layout.
class PagePreviewFinder {
 public:
  enum class Step : uint8_t { More, Found, Failed };
  // What the page's first element is: a line of text, so that a picture or a rule standing before it as a block of its
  // own is on a page before; one with a small picture before its words; rows of a table, which start on the page whole;
  // or a picture or a rule, whose place is the first tag after the text before it. The line can be a list item's
  // marker, and the item's picture then stands after it. Not where the page is read on to (`from`): that is done to a
  // line of the chapter's text (endsAtText).
  enum class Starts : uint8_t { Text, LinePicture, Table, Other };

  PagePreviewFinder() = default;
  PagePreviewFinder(const PagePreviewFinder&) = delete;
  PagePreviewFinder& operator=(const PagePreviewFinder&) = delete;

  // `path`: the chapter's XHTML on the card (Section::sectionHtmlCachePath). `offset`: the page's
  // (Section::getVisibleTextOffsetForPage). False without the file or the memory for the parser's state (~5 KB, freed
  // with this object). `from`: the place of a page before it, which is read on from, not the chapter from its start;
  // unused after the call. `atBreak`: what the page has for PagePreview::startsAtBreak.
  bool begin(const std::string& path, uint32_t offset, Starts starts, const PagePreview* from = nullptr,
             bool atBreak = false);
  // Reads for about `budgetMs` (0: to the end). Failed: the offset is past the chapter's text, or the chapter does not
  // parse.
  Step step(uint32_t budgetMs);
  // After Found.
  const PagePreview& found() const { return found_; }

 private:
  // All but Other end the paragraph before them where they start, and their own where they end.
  enum class Kind : uint8_t { Other, Block, OrderedList, OtherList, Item, Table, Row };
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
  // The element open at `depth` or below whose end, at the latest, puts a picture at `depth` before what comes next.
  int pictureBlock(int depth) const;
  // Whether the page may have begun already, with the marker of a list item open now: a line of text that counts for
  // none. A picture in the item then stands after the page's start, and the item is lost if it is passed. Never where
  // the page is read on to.
  bool afterMarker() const;
  // The picture noted stands on a page before, and with it the start of every element open now.
  void passPicture();
  // The page starts at `begin`, in the element at `depth` of the stack: the elements under it are open there.
  void settle(int depth, uint32_t begin, uint32_t offset);
  // The outermost of the elements open below `end` that began since the text before the page; `end` if none did.
  int firstSinceText(int end) const;
  // The page's first text is the character at `at`, just read.
  void settleAtText(uint32_t at);
  // The elements open at `from` opened again, by their start tags, and the file at its text.
  bool openAt(const PagePreview& from);
  // Inside the start callback: where the element's '<' is in the file.
  uint32_t elementBegin() const { return parser_.elementStart() + skipped_; }

  SaxParser parser_;
  HalFile file_;
  uint32_t target_ = 0;
  Starts starts_ = Starts::Text;
  bool readOn_ = false;  // from a page before it
  bool done_ = false;

  Open open_[PagePreview::kMaxTags]{};
  int depth_ = 0;       // of open_, every element counted; <body> is at bodyDepth_
  int bodyDepth_ = -1;  // -1 before it
  int nonVisible_ = 0;  // > 0 inside head, script or style
  uint32_t visible_ = 0;
  // Of open_, those below this depth began on a page before, though no text came since: the ones the place read on from
  // is in, and the ones a picture was in that is on a page before.
  int begunBefore_ = 0;

  // The file as it goes by, a window of it at a time.
  uint8_t window_[512]{};
  size_t filled_ = 0;
  size_t at_ = 0;
  uint32_t position_ = 0;  // in the file, of window_[at_]
  // openAt(): the place whose elements are being opened, and what of the file the parser was not given.
  const PagePreview* opening_ = nullptr;
  uint32_t skipped_ = 0;

  static constexpr uint32_t kNone = UINT32_MAX;
  uint32_t ampersand_ = kNone;  // the open entity's '&', read byte by byte
  uint32_t textBegin_ = kNone;  // past the text before the page, or the last line feed since, while no tag came
  // The last <br> since that text, while the element it is in is open; the first one where the page starts at a break
  // of the book's own, for those after it are blank lines on it.
  uint32_t break_ = kNone;
  int breakDepth_ = 0;
  bool breakEndsLine_ = false;  // that <br> ends the line the text is on
  bool lineEnded_ = false;      // a <br> or a block's end came since the text or a picture
  bool blockEnded_ = false;     // and it was a block's end, the last of them
  // Starts::Text and ::LinePicture: the last picture or rule since the text before the page, and its pictureBlock(), -1
  // once it is passed.
  uint32_t picture_ = kNone;
  int pictureBlock_ = -1;
  // Starts::LinePicture: where a paragraph without a tag of its own (opensParagraph) begins, if it does with a picture.
  uint32_t looseBegin_ = kNone;
  int looseDepth_ = 0;
  PagePreview found_;
};
