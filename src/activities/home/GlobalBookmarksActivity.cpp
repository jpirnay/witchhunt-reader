#include "GlobalBookmarksActivity.h"

#include <Epub/BookMetadataCache.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "../ActivityManager.h"
#include "BookmarkEdit.h"
#include "BookmarkFile.h"
#include "BookmarkLabel.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "GlobalBookmarkIndex.h"
#include "MappedInputManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/ToggleNotice.h"

namespace {
void say(const StrId message) {
  ToggleNotice::showMessage(I18N.get(message), ToggleNotice::Stays::UntilPress, /*afterFrame=*/true);
}
}  // namespace

GlobalBookmarksActivity::~GlobalBookmarksActivity() = default;

void GlobalBookmarksActivity::onEnter() {
  Activity::onEnter();

  const unsigned long start = millis();
  GLOBAL_BOOKMARKS.reconcile();
  const unsigned long reconciled = millis();
  index.load();
  LOG_DBG("GBA", "%d rows: books looked up in %lu ms, listed in %lu ms", index.rowCount(), reconciled - start,
          millis() - reconciled);

  const int total = rowCount();
  const int first = total > 0 ? 1 : 0;  // the first book's first bookmark, below its heading
  selectorIndex = first;

  if (restoreHint.target == ReturnTo::GlobalBookmarks) {
    if (!restoreHint.selectionContext.empty() && restoreHint.selectBookmarkIndex >= 0) {
      selectorIndex = index.find(restoreHint.selectionContext, static_cast<size_t>(restoreHint.selectBookmarkIndex))
                          .value_or(first);
    }
    restoreHint = {};
  }

  buttonNavigator.setSelectablePredicate([this](int row) { return !isSeparatorRow(row); }, total);

  requestUpdate();
}

void GlobalBookmarksActivity::onExit() {
  Activity::onExit();
  buttonNavigator.clearSelectablePredicate();
  closeCard();
  drawnRows = {};
  index.clear();
}

int GlobalBookmarksActivity::rowCount() const { return index.rowCount(); }

bool GlobalBookmarksActivity::isSeparatorRow(const int row) {
  const auto at = inputRows.at(row);
  inputRows.close();
  return at && at->isHeading;
}

const GlobalBookmarksActivity::DrawnRow& GlobalBookmarksActivity::drawnRow(const int row) {
  DrawnRow& drawn = drawnRows[static_cast<size_t>(row) % drawnRows.size()];
  if (drawn.row == row) return drawn;
  drawn = {};
  const auto at = drawingRows.at(row);
  if (!at) return drawn;

  if (rowBookAt != at->book) {
    rowBookAt.reset();
    rowBookCache.reset();
    rowBookCacheTried = false;
    if (!drawingRows.readBook(row, rowBook)) return drawn;
    rowBookAt = at->book;
  }
  if (at->isHeading) {
    drawn.title = UITheme::makeSeparatorTitle(rowBook.title.empty() ? rowBook.sourcePath : rowBook.title);
  } else {
    Bookmark bookmark;
    if (!drawingRows.readBookmark(row, bookmark)) return drawn;
    if (!bookmark.name.empty()) {
      drawn.title = bookmark.name;
    } else if (rowBook.isTxt) {
      drawn.title = BookmarkLabel::page(bookmark);
    } else {
      drawn.title = chapterOf(bookmark);
      drawn.value = BookmarkLabel::page(bookmark);
    }
  }
  drawn.row = row;
  return drawn;
}

std::string GlobalBookmarksActivity::chapterOf(const Bookmark& bookmark) {
  if (!rowBookCacheTried) {
    rowBookCacheTried = true;
    rowBookCache = makeUniqueNoThrow<BookMetadataCache>(rowBook.cacheDir);
    if (rowBookCache && !rowBookCache->load()) rowBookCache.reset();
  }
  std::string title;
  if (rowBookCache) {
    title = BookmarkLabel::chapterTitle(*rowBookCache, bookmark.spineIndex, SETTINGS.syntheticTocFallback != 0);
  }
  return BookmarkLabel::chapter(title, bookmark);
}

void GlobalBookmarksActivity::closeCard() {
  drawingRows.close();
  rowBookCache.reset();
  rowBookAt.reset();
}

std::optional<GlobalBookmarksActivity::Selected> GlobalBookmarksActivity::readSelected() {
  const auto at = inputRows.at(selectorIndex);
  if (at && at->isHeading) return std::nullopt;
  Selected selected;
  const bool read = at && inputRows.readBook(selectorIndex, selected.book) &&
                    inputRows.readBookmark(selectorIndex, selected.bookmark);
  if (at) {
    selected.bookmarkIndex = at->bookmarkIndex;
    selected.bookmarkCount = at->bookmarkCount;
  }
  inputRows.close();
  if (!read) {
    LOG_ERR("GBA", "Cannot read the bookmark of row %d", selectorIndex);
    return std::nullopt;
  }
  return selected;
}

void GlobalBookmarksActivity::changeIndex(const bool prepared) {
  {
    RenderLock lock(*this);
    const bool changed = prepared && GLOBAL_BOOKMARKS.put();
    if (!changed) say(StrId::STR_SD_CARD_ERROR);
    index.load();
    drawnRows = {};
    const int total = rowCount();
    selectorIndex = std::clamp(selectorIndex, 0, std::max(total - 1, 0));
    if (isSeparatorRow(selectorIndex)) {
      const int next =
          ButtonNavigator::nextIndex(selectorIndex, total, [this](int row) { return !isSeparatorRow(row); });
      if (next >= 0) selectorIndex = next;
    }
  }
  buttonNavigator.setSelectablePredicate([this](int row) { return !isSeparatorRow(row); }, rowCount());
}

void GlobalBookmarksActivity::openSelected() {
  const auto selected = readSelected();
  if (!selected) return;
  const std::string& path = selected->book.sourcePath;

  if (Storage.lookUp(path.c_str()) == HalStorage::Found::No) {
    LOG_ERR("GBA", "Source file missing, reconciling: %s", path.c_str());
    changeIndex(GLOBAL_BOOKMARKS.prepareRemoval(path));
    requestUpdate();
    return;
  }

  auto& jump = APP_STATE.pendingBookmarkJump;
  jump.active = true;
  jump.bookPath = path;
  jump.spineIndex = selected->bookmark.spineIndex;
  jump.pageNumber = selected->bookmark.pageNumber;
  APP_STATE.saveToFile();

  LOG_DBG("GBA", "Jumping to bookmark in %s at %u/%u", path.c_str(), jump.spineIndex, jump.pageNumber);
  ReturnHint hint;
  hint.target = ReturnTo::GlobalBookmarks;
  hint.selectionContext = path;
  hint.selectBookmarkIndex = static_cast<int>(selected->bookmarkIndex);
  activityManager.replaceWithReader(path, std::move(hint));
}

void GlobalBookmarksActivity::finishEdit(const Selected& selected, const bookmark_file::EditResult result,
                                         const StrId failed) {
  switch (result) {
    case bookmark_file::EditResult::Failed:
      say(failed);
      break;
    case bookmark_file::EditResult::Changed:
      say(StrId::STR_BOOKMARKS_CHANGED);
      [[fallthrough]];
    case bookmark_file::EditResult::Done:
      changeIndex(GLOBAL_BOOKMARKS.prepareFromCard(selected.book));
      break;
  }
}

void GlobalBookmarksActivity::deleteSelected() {
  const auto selected = readSelected();
  if (!selected) return;

  const auto result = bookmark_file::deleteBookmark(
      selected->book.cacheDir, {selected->bookmarkIndex, selected->bookmarkCount, selected->bookmark});
  finishEdit(*selected, result, StrId::STR_DELETE_FAILED);

  if (rowCount() == 0 && index.wasRead()) {
    onGoHome();
    return;
  }
  requestUpdate();
}

void GlobalBookmarksActivity::renameSelected() {
  auto selected = readSelected();
  if (!selected) return;

  std::string initial;
  {
    RenderLock lock(*this);
    initial = drawnRow(selectorIndex).title;
    closeCard();
    const Bookmark& bookmark = selected->bookmark;
    if (bookmark.name.empty() && !selected->book.isTxt) initial = BookmarkLabel::asName(initial, bookmark);
  }

  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), initial,
                                                                 bookmark_file::kMaxNameBytes, InputType::Text),
                         [this, selected = std::move(*selected)](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             const auto& kr = std::get<KeyboardResult>(result.data);
                             const auto renamed = bookmark_file::renameBookmark(
                                 selected.book.cacheDir,
                                 {selected.bookmarkIndex, selected.bookmarkCount, selected.bookmark}, kr.text);
                             finishEdit(selected, renamed, StrId::STR_SD_CARD_ERROR);
                           }
                           requestUpdate();
                         });
}

void GlobalBookmarksActivity::loop() {
  const int total = rowCount();

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onGoHome();
    return;
  }

  if (total == 0) return;

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    openSelected();
    return;
  }

  if (mappedInput.wasLogicalReleased(MappedInputManager::Direction::Left)) {
    renameSelected();
    return;
  }

  if (mappedInput.wasLogicalReleased(MappedInputManager::Direction::Right)) {
    deleteSelected();
    return;
  }

  // Navigator is restricted to logical Up/Down so the logical Left (rename) and Right (delete)
  // handlers above cannot race default cursor movement on the same press tick.
  buttonNavigator.onNextList(ButtonNavigator::getStepNextButtons(), selectorIndex, total, [this] { requestUpdate(); });
  buttonNavigator.onPreviousList(ButtonNavigator::getStepPreviousButtons(), selectorIndex, total,
                                 [this] { requestUpdate(); });
}

void GlobalBookmarksActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, true);

  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_GLOBAL_BOOKMARKS));

  const int contentTop = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int contentHeight = contentRect.height - contentTop - metrics.verticalSpacing;

  const int total = rowCount();
  bool onBookmark = false;
  if (total == 0) {
    GUI.drawBodyText(renderer, contentRect, contentTop + 20,
                     index.wasRead() ? tr(STR_NO_GLOBAL_BOOKMARKS) : tr(STR_SD_CARD_ERROR), {.centered = false});
  } else {
    GUI.drawList(
        renderer, Rect{contentRect.x, contentTop, contentRect.width, contentHeight}, total, selectorIndex,
        [this](int row) { return drawnRow(row).title; }, nullptr, nullptr,
        [this](int row) { return drawnRow(row).value; });
    const auto selected = drawingRows.at(selectorIndex);
    onBookmark = selected && !selected->isHeading;
    closeCard();  // no file stays open between frames
  }

  const auto hints =
      mappedInput.mapHints(tr(STR_HOME), onBookmark ? tr(STR_OPEN) : "", onBookmark ? tr(STR_RENAME) : "",
                           onBookmark ? tr(STR_DELETE) : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);

  renderer.displayBuffer();
}

ListRowTap::Result GlobalBookmarksActivity::selectListRow(const int index) {
  return ListRowTap::apply(index, rowCount(), selectorIndex);
}

bool GlobalBookmarksActivity::pageList(ListPageDirection /*direction*/) { return true; }
