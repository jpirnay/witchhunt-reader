#include "PagePreview.h"

#include <Arduino.h>
#include <Logging.h>
#include <SaxParser/HtmlEntities.h>
#include <strings.h>

#include <algorithm>
#include <cstring>
#include <iterator>

#include "VisibleText.h"

namespace {
// Within this of the page the file is read byte by byte. More than an entity is long (SaxParser withholds one until its
// ';'), so an entity the last larger piece was cut in never reaches the page's offset.
constexpr uint32_t kByteByByte = 32;

// Kind::Block: the names the layout parser has for a block (HEADER_TAGS, BLOCK_TAGS and INSET_CONTAINER_TAGS in
// ChapterHtmlSlimParser.cpp) but those with a kind of their own, and the rule.
constexpr const char* const kBlocks[] = {
    "p",      "div",     "br",      "h1",         "h2",      "h3",     "h4",     "h5",   "h6",
    "hr",     "section", "article", "blockquote", "pre",     "figure", "aside",  "main", "figcaption",
    "dl",     "dt",      "dd",      "center",     "address", "header", "footer", "nav",  "caption",
    "hgroup", "details", "summary", "fieldset",   "legend",  "form"};

// What a page can show with no text to it: a picture (the layout parser's IMAGE_TAGS) or a rule.
bool isPicture(const char* name) {
  return strcmp(name, "img") == 0 || strcmp(name, "image") == 0 || strcmp(name, "hr") == 0;
}
}  // namespace

PagePreviewFinder::Kind PagePreviewFinder::kindOf(const char* name) {
  // As the layout parser compares them: lower case.
  if (strcmp(name, "ol") == 0) return Kind::OrderedList;
  if (strcmp(name, "ul") == 0) return Kind::OtherList;
  if (strcmp(name, "li") == 0) return Kind::Item;
  if (strcmp(name, "table") == 0) return Kind::Table;
  if (strcmp(name, "tr") == 0) return Kind::Row;
  const bool block =
      std::any_of(std::begin(kBlocks), std::end(kBlocks), [name](const char* tag) { return strcmp(name, tag) == 0; });
  return block ? Kind::Block : Kind::Other;
}

int PagePreviewFinder::listBelow(const int depth) const {
  for (int i = depth - 1; i >= 0; --i) {
    if (open_[i].kind == Kind::OrderedList || open_[i].kind == Kind::OtherList) return i;
  }
  return -1;
}

int PagePreviewFinder::pictureBlock(const int depth) const {
  // A table: a row set as paragraphs has its pictures below the text of its cells, or below each cell's.
  for (int i = depth; i > bodyDepth_; --i) {
    if (open_[i].kind == Kind::Table) return i;
  }
  int block = depth;
  while (block > bodyDepth_ && open_[block].kind == Kind::Other) --block;
  return block;
}

bool PagePreviewFinder::afterMarker() const {
  if (readOn_) return false;
  for (int i = std::max(bodyDepth_ + 1, begunBefore_); i < depth_; ++i) {
    if (open_[i].kind == Kind::Item && open_[i].visible >= target_) return true;
  }
  return false;
}

void PagePreviewFinder::passPicture() {
  pictureBlock_ = -1;
  begunBefore_ = depth_;
  break_ = kNone;
}

bool PagePreviewFinder::begin(const std::string& path, const uint32_t offset, const Starts starts,
                              const PagePreview* const from, const bool atBreak) {
  target_ = offset;
  starts_ = starts;
  found_.startsAtBreak = atBreak;
  readOn_ = from != nullptr;
  if (!Storage.openFileForRead("PPV", path, file_)) return false;
  // As the layout parser reads a chapter: HTML's bare void tags repaired. Lean: no attributes are wanted.
  if (!parser_.init(this, onStart, onEnd, onText, onDefault, /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean)) {
    LOG_ERR("PPV", "%s", parser_.errorString());
    return false;
  }
  return from == nullptr || from->fromStart() || openAt(*from);
}

bool PagePreviewFinder::openAt(const PagePreview& from) {
  uint32_t fed = 0;
  opening_ = &from;
  for (int tag = 0; tag < from.tagCount; ++tag) {
    if (!file_.seek(from.tags[tag].begin)) return false;
    StartTagEnd ends;
    bool ended = false;
    while (!ended) {
      const int got = file_.read(window_, sizeof(window_));
      if (got <= 0) return false;
      int n = 0;
      while (n < got && !ended) ended = ends(static_cast<char>(window_[n++]));
      if (!parser_.feed(window_, static_cast<size_t>(n))) {
        LOG_ERR("PPV", "Parse error at line %d: %s", parser_.errorLine(), parser_.errorString());
        return false;
      }
      fed += static_cast<uint32_t>(n);
    }
  }
  // A start tag is reported with what comes after it: a space, which is no visible text.
  static constexpr uint8_t kSpace = ' ';
  if (!parser_.feed(&kSpace, 1)) return false;
  fed++;
  parser_.flushText();
  opening_ = nullptr;
  if (depth_ != from.tagCount || bodyDepth_ != 0 || !file_.seek(from.begin)) return false;
  begunBefore_ = depth_;
  visible_ = from.offset;
  position_ = from.begin;
  skipped_ = from.begin - fed;
  return true;
}

PagePreviewFinder::Step PagePreviewFinder::step(const uint32_t budgetMs) {
  const uint32_t start = millis();
  bool read = false;  // a step reads one window at least
  while (!done_) {
    if (at_ == filled_) {
      if (budgetMs != 0 && read && millis() - start >= budgetMs) return Step::More;
      read = true;
      const int got = file_.read(window_, sizeof(window_));
      if (got <= 0) {
        LOG_ERR("PPV", "No text at %lu: the chapter ends at %lu", static_cast<unsigned long>(target_),
                static_cast<unsigned long>(visible_));
        return Step::Failed;
      }
      filled_ = static_cast<size_t>(got);
      at_ = 0;
    }
    // No byte of the source stands for more than one of visible text, so a piece no longer than the text still missing
    // does not go past the page's first.
    const uint32_t missing = target_ - visible_;
    const bool byByte = missing <= kByteByByte;
    const size_t n = byByte ? 1 : std::min<size_t>(filled_ - at_, missing - kByteByByte);
    const uint32_t from = position_;
    const uint32_t before = visible_;
    const uint8_t last = window_[at_ + n - 1];
    if (byByte && last == '&') ampersand_ = from;
    if (!parser_.feed(window_ + at_, n)) {
      LOG_ERR("PPV", "Parse error at line %d: %s", parser_.errorLine(), parser_.errorString());
      return Step::Failed;
    }
    parser_.flushText();
    at_ += n;
    position_ += static_cast<uint32_t>(n);
    if (done_) break;
    if (visible_ > target_) {
      settleAtText(last == ';' && ampersand_ != kNone ? ampersand_ : from);
    } else if (visible_ == target_ && (visible_ != before || (last == '\n' && textBegin_ != kNone))) {
      // The text before the page ends here; or a line feed among the space after it, which a <pre> keeps: the page's
      // first line begins there.
      textBegin_ = position_;
    }
    if (last == ';') ampersand_ = kNone;
  }
  if (parser_.truncationFlags() & SaxParser::kTruncMaxDepth) {
    LOG_ERR("PPV", "Elements nested deeper than %u; their tags are not known", PagePreview::kMaxTags);
    return Step::Failed;
  }
  if (parser_.truncationFlags() & SaxParser::kRepairNeedsStart) {
    LOG_ERR("PPV", "The markup's errors are read past from the chapter's start only");
    return Step::Failed;
  }
  return Step::Found;
}

int PagePreviewFinder::firstSinceText(const int end) const {
  int depth = std::max(bodyDepth_ + 1, begunBefore_);
  while (depth < end && open_[depth].visible < target_) ++depth;
  return depth;
}

void PagePreviewFinder::settleAtText(const uint32_t at) {
  if (looseBegin_ != kNone) {
    found_.opensParagraph = true;
    return settle(looseDepth_, looseBegin_, target_);
  }
  // The outermost element opened since the text before the page starts with it: a paragraph, an item with its number.
  // Not one that opened before: its text goes on. Nor one that a page before has the start of without any text: a
  // wrapper around a picture and the paragraph after it.
  const int depth = firstSinceText(depth_);
  // The line break before that: what starts the page is a line of its own, which a poem's indent is set on.
  if (break_ != kNone && breakDepth_ <= depth) {
    found_.atLineEnd = breakEndsLine_;
    return settle(breakDepth_, break_, target_);
  }
  found_.opensParagraph =
      blockEnded_ && std::all_of(open_ + depth, open_ + depth_, [](const Open& e) { return e.kind == Kind::Other; });
  if (depth < depth_) return settle(depth, open_[depth].begin, target_);
  // Text alone between the two: from its line's start, with the spaces a <pre> keeps there.
  settle(depth_, textBegin_ != kNone ? textBegin_ : at, target_);
}

void PagePreviewFinder::settle(int depth, uint32_t begin, uint32_t offset) {
  done_ = true;
  int table = -1;
  for (int i = bodyDepth_ + 1; i < depth; ++i) {
    if (open_[i].kind == Kind::Table) {
      table = i;
      break;
    }
  }
  int row = depth;
  if (table >= 0) {
    row = table + 1;
    while (row < depth && open_[row].kind != Kind::Row) ++row;
  }
  found_.splitsRow = row < depth && starts_ != Starts::Table;
  if (row < depth && starts_ == Starts::Table) {
    // The page starts with the row's grid, which needs its cells up to here.
    depth = row;
    begin = open_[row].begin;
    offset = open_[row].visible;
  }
  found_.offset = offset;
  found_.begin = begin;
  found_.pastPicture = picture_ < begin;  // kNone is not
  found_.afterLinePicture = found_.pastPicture && pictureBlock_ >= 0;
  found_.tagCount = 0;
  for (int i = bodyDepth_; i < depth; ++i) found_.tags[found_.tagCount++] = {open_[i].begin, open_[i].items};
}

void PagePreviewFinder::onStart(void* self, const char* name, const char** /*atts*/) {
  auto* finder = static_cast<PagePreviewFinder*>(self);
  if (finder->done_) return;
  if (finder->opening_ != nullptr) {
    if (finder->depth_ < finder->opening_->tagCount) {
      const PagePreview::Tag& tag = finder->opening_->tags[finder->depth_];
      finder->open_[finder->depth_] = {tag.begin, finder->opening_->offset, tag.items, kindOf(name)};
    }
    if (finder->depth_++ == 0) finder->bodyDepth_ = strcasecmp(name, "body") == 0 ? 0 : -1;
    return;
  }
  if (VisibleText::isNonVisibleTag(name)) finder->nonVisible_++;
  const int depth = finder->depth_;
  const Kind kind = kindOf(name);
  // The paragraph the picture is in ends here, without any text.
  if (kind != Kind::Other && finder->pictureBlock_ >= 0 && finder->open_[finder->pictureBlock_].kind != Kind::Table) {
    finder->passPicture();
  }
  if (kind != Kind::Other) finder->looseBegin_ = kNone;
  // Deeper ones are not reported (SaxParser::kTruncMaxDepth, which step() refuses).
  if (depth < PagePreview::kMaxTags) {
    finder->open_[depth] = {finder->elementBegin(), finder->visible_, 0, kind};
  }
  finder->depth_++;
  if (finder->bodyDepth_ < 0) {
    if (strcasecmp(name, "body") == 0) finder->bodyDepth_ = depth;
    return;
  }
  finder->textBegin_ = kNone;
  if (finder->visible_ >= finder->target_ && strcmp(name, "br") == 0) {
    if (finder->break_ == kNone || !finder->found_.startsAtBreak) {
      finder->break_ = finder->elementBegin();
      finder->breakDepth_ = depth;
      finder->breakEndsLine_ = !finder->lineEnded_;
    }
    finder->lineEnded_ = true;
  }
  // A picture is content of its line, which the <br> after it ends (the layout parser's pictureOnLine_).
  if (kind == Kind::Other && isPicture(name)) finder->lineEnded_ = false;
  const bool atText = finder->starts_ == Starts::Text || finder->starts_ == Starts::LinePicture;
  if (finder->visible_ >= finder->target_ && atText && isPicture(name)) {
    if (finder->afterMarker()) return finder->settleAtText(finder->elementBegin());
    finder->picture_ = finder->elementBegin();
    finder->pictureBlock_ = finder->pictureBlock(depth);
    if (finder->starts_ == Starts::LinePicture && kind == Kind::Other && finder->blockEnded_ &&
        finder->looseBegin_ == kNone) {
      // Not in a block that opened since: the page starts at its tag.
      const int first = finder->firstSinceText(depth);
      if (std::all_of(finder->open_ + first, finder->open_ + depth,
                      [](const Open& e) { return e.kind == Kind::Other; })) {
        finder->looseDepth_ = first;
        finder->looseBegin_ = finder->open_[first].begin;
      }
    }
  }
  if (finder->starts_ == Starts::Other && finder->nonVisible_ == 0 && finder->visible_ == finder->target_) {
    finder->settle(depth, finder->open_[depth].begin, finder->target_);
  }
}

void PagePreviewFinder::onEnd(void* self, const char* name) {
  auto* finder = static_cast<PagePreviewFinder*>(self);
  if (finder->done_) return;
  finder->textBegin_ = kNone;
  if (VisibleText::isNonVisibleTag(name) && finder->nonVisible_ > 0) finder->nonVisible_--;
  if (finder->depth_ == 0) return;
  const Open& ended = finder->open_[--finder->depth_];
  if (ended.kind != Kind::Other && finder->visible_ >= finder->target_) {
    finder->lineEnded_ = true;
    finder->blockEnded_ = strcmp(name, "br") != 0;
    finder->looseBegin_ = kNone;
  }
  if (finder->depth_ < finder->breakDepth_) finder->break_ = kNone;
  finder->begunBefore_ = std::min(finder->begunBefore_, finder->depth_);
  if (finder->depth_ == finder->pictureBlock_) finder->passPicture();
  if (ended.kind != Kind::Item) return;
  const int list = finder->listBelow(finder->depth_);
  if (list >= 0 && finder->open_[list].items < UINT16_MAX) finder->open_[list].items++;
}

void PagePreviewFinder::onText(void* self, const char* text, const int len) {
  auto* finder = static_cast<PagePreviewFinder*>(self);
  if (finder->done_ || finder->bodyDepth_ < 0 || finder->nonVisible_ > 0) return;
  finder->visible_ += static_cast<uint32_t>(VisibleText::visibleBytes(text, len));
}

// An entity the XML parser does not know, as the layout parser takes it (ChapterHtmlSlimParser::defaultHandlerExpand).
void PagePreviewFinder::onDefault(void* self, const char* text, const int len) {
  if (len < 3 || text[0] != '&' || text[len - 1] != ';') return;
  const char* const value = lookupHtmlEntity(text, static_cast<size_t>(len));
  if (value != nullptr) {
    onText(self, value, static_cast<int>(strlen(value)));
  } else {
    onText(self, text, len);
  }
}
