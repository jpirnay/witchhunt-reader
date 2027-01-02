#include "EpubReaderChapterSelectionActivity.h"

#include <I18n.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>
#include <optional>

#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
// Levels past this many share the deepest indent, so a deeply nested TOC keeps room for its titles.
constexpr int kMaxIndentLevels = 6;

// The mark at the end of a heading's row.
constexpr const char* kFoldedMark = "+";
constexpr const char* kOpenMark = "\xE2\x80\x93";  // an en dash, as wide as the plus
// How far from the end of the row a tap counts as one on the mark: two fingers wide, so that the rest of the row opens
// the chapter.
constexpr int kMarkTapWidth = 88;

bool readLevels(const void* ctx, const int first, const int count, uint8_t* const levels) {
  return static_cast<const Epub*>(ctx)->readTocLevels(first, count, levels);
}
}  // namespace

void EpubReaderChapterSelectionActivity::onEnter() {
  int current = 0;
  if (epub) {
    RenderLock lock(*this);
    const int entries = epub->getTocItemsCount();
    current = (currentTocIndex >= 0 && currentTocIndex < entries) ? currentTocIndex
                                                                  : epub->getTocIndexForSpineIndex(currentSpineIndex);
    current = std::max(current, 0);
    outline.load(entries, current, rowsThatFit(), &readLevels, epub.get());
    if (outline.folds()) declareSides({true, StrId::STR_FOLD_BRANCH}, {true, StrId::STR_UNFOLD_BRANCH});
    current = outline.rowOf(current);
  }
  UiListActivity::onEnter();
  nav.selected = current;
}

int EpubReaderChapterSelectionActivity::rowsThatFit() const {
  const Rect content = listContentRect();
  const Rect header = listHeaderRect();
  const int rowHeight = std::max(UITheme::getInstance().getMetrics().listRowHeight, 1);
  return (content.y + content.height - header.y - header.height) / rowHeight;
}

const char* EpubReaderChapterSelectionActivity::headerTitle() const { return tr(STR_SELECT_CHAPTER); }

// Ported from crosspoint-reader 9e3cea2e (#2957, "convert all lists and tabs to FUI"), which builds
// the TOC as a FreeInkUI list. Rows come from a provider rather than upstream's materialized
// window, and the level is a ListItem::indent rather than leading spaces, which wrapping drops.
void EpubReaderChapterSelectionActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);
  if (!epub) return;
  if (listCount() == 0) {
    screen.centeredText(tr(STR_NO_CHAPTERS), screen.theme().bodyText);
    return;
  }

  fui::ListProps props = listProps(screen);
  props.rowProvider = &EpubReaderChapterSelectionActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  props.balanceWrappedLabelWithValue = false;  // the mark is one character
  indentStep_ = static_cast<int16_t>(screen.target().lineHeight(props.labelText.font) * 3 / 4);
  addList(screen, props);
}

void EpubReaderChapterSelectionActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  auto* self = static_cast<EpubReaderChapterSelectionActivity*>(ctx);
  const int entry = self->outline.entryAt(index);
  const auto toc = self->epub->getTocItem(entry);
  const size_t length = std::min(toc.title.size(), sizeof(self->labelBuf_) - 1);
  std::memcpy(self->labelBuf_, toc.title.data(), length);
  // Cut on a character boundary, never inside a multi-byte one.
  self->labelBuf_[utf8SafeTruncateBuffer(self->labelBuf_, static_cast<int>(length))] = '\0';
  item.label = self->labelBuf_;
  item.actionValue = static_cast<int16_t>(index);
  const int level = std::clamp(static_cast<int>(toc.level) - 1, 0, kMaxIndentLevels);
  item.indent = static_cast<int16_t>(level * self->indentStep_);
  switch (self->outline.markOf(entry)) {
    case TocOutline::Mark::Folded:
      item.value = kFoldedMark;
      break;
    case TocOutline::Mark::Open:
      item.value = kOpenMark;
      break;
    case TocOutline::Mark::None:
      break;
  }
}

bool EpubReaderChapterSelectionActivity::foldRow(const int row) {
  int heading;
  {
    RenderLock lock(*this);
    heading = outline.fold(outline.entryAt(row));
    if (heading < 0) return false;
    heading = outline.rowOf(heading);
  }
  moveSelectionTo(heading);
  return true;
}

bool EpubReaderChapterSelectionActivity::openRow(const int row) {
  int heading;
  {
    RenderLock lock(*this);
    const int entry = outline.entryAt(row);
    if (!outline.open(entry)) return false;
    heading = outline.rowOf(entry);  // the branch open before this one may have stood above it
  }
  moveSelectionTo(heading);
  return true;
}

bool EpubReaderChapterSelectionActivity::sideActionAvailable(const ListGrammar::Side side, const int index) const {
  // The render draws the hints with the lock held; the loop asks when a key is pressed.
  std::optional<RenderLock> lock;
  if (!RenderLock::heldByCurrentTask()) lock.emplace();
  auto& rows = const_cast<TocOutline&>(outline);  // its window on the card moves as it is read
  const int entry = rows.entryAt(index);
  return side == ListGrammar::Side::Left ? rows.headingToFold(entry) >= 0
                                         : rows.markOf(entry) == TocOutline::Mark::Folded;
}

void EpubReaderChapterSelectionActivity::onSideAction(const ListGrammar::Side side, const int index) {
  side == ListGrammar::Side::Left ? foldRow(index) : openRow(index);
}

bool EpubReaderChapterSelectionActivity::handleCustomInput() {
  int y = 0;
  if (!mappedInput.wasScreenTapped(tapX, y)) tapX = -1;
  return false;
}

bool EpubReaderChapterSelectionActivity::tappedMark(const int row) {
  const Rect content = listContentRect();
  if (tapX < content.x + content.width - kMarkTapWidth) return false;
  RenderLock lock(*this);
  return outline.markOf(outline.entryAt(row)) != TocOutline::Mark::None;
}

// A tap on a heading's mark folds or opens its branch at once, whichever way taps open a row.
ListRowTap::Result EpubReaderChapterSelectionActivity::selectListRow(const int index) {
  if (!tappedMark(index)) return UiListActivity::selectListRow(index);
  app.clearTapFlash();
  if (!openRow(index)) foldRow(index);
  return ListRowTap::Result::Rejected;
}

void EpubReaderChapterSelectionActivity::activateIndex(const int index) {
  // The chosen row leaves this screen; a lingering tap flash would gray the reader's next frame.
  app.clearTapFlash();
  int entry;
  int spineIndex;
  {
    // The rows render() draws read the same open file (provideRow()): from two tasks at once, one of them reads at the
    // other's place. As matcha-reader PRs #1125 and #1130 (Eszter Schuffert).
    RenderLock lock(*this);
    entry = outline.entryAt(index);
    spineIndex = epub->getSpineIndexForTocIndex(entry);
  }
  if (spineIndex == -1) {
    // A heading that leads nowhere still has its branch.
    if (openRow(index) || foldRow(index)) return;
    onBackButton();
    return;
  }
  setResult(ChapterResult{entry});
  finish();
}

void EpubReaderChapterSelectionActivity::onBackButton() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}
