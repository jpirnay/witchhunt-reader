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
#include "BookmarkLabel.h"
#include "BookmarkRows.h"
#include "BookmarkStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "GlobalBookmarkIndex.h"
#include "MappedInputManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

GlobalBookmarksActivity::~GlobalBookmarksActivity() = default;

void GlobalBookmarksActivity::onEnter() {
  Activity::onEnter();

  GLOBAL_BOOKMARKS.reconcile();
  index.load();

  const int total = rowCount();
  const int first = total > 0 ? 1 : 0;  // the first book's first bookmark, below its heading
  selectorIndex = first;

  if (restoreHint.target == ReturnTo::GlobalBookmarks) {
    if (!restoreHint.selectionContext.empty() && restoreHint.selectBookmarkIndex >= 0) {
      selectorIndex =
          BookmarkRows::find(index, restoreHint.selectionContext, static_cast<size_t>(restoreHint.selectBookmarkIndex))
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
  index = {};
}

int GlobalBookmarksActivity::rowCount() const { return BookmarkRows::count(index); }

bool GlobalBookmarksActivity::isSeparatorRow(const int row) const {
  const auto at = BookmarkRows::at(index, row);
  return at && at->isHeading;
}

const GlobalBookmarksActivity::DrawnRow& GlobalBookmarksActivity::drawnRow(const int row) {
  DrawnRow& drawn = drawnRows[static_cast<size_t>(row) % drawnRows.size()];
  if (drawn.row == row) return drawn;
  drawn = {};
  const auto at = BookmarkRows::at(index, row);
  if (!at) return drawn;

  if (rowBookIndex != at->bookIndex) {
    rowBookIndex.reset();
    rowBookCache.reset();
    rowBookCacheTried = false;
    if (!index.readBook(at->bookIndex, rowBook)) return drawn;
    rowBookIndex = at->bookIndex;
  }
  if (at->isHeading) {
    drawn.title = UITheme::makeSeparatorTitle(rowBook.title.empty() ? rowBook.sourcePath : rowBook.title);
  } else {
    Bookmark bookmark;
    if (!index.readBookmark(at->bookIndex, at->bookmarkIndex, bookmark)) return drawn;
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
  index.close();
  rowBookCache.reset();
  rowBookIndex.reset();
}

std::optional<GlobalBookmarksActivity::Selected> GlobalBookmarksActivity::readSelected() {
  RenderLock lock(*this);
  const auto at = BookmarkRows::at(index, selectorIndex);
  if (!at || at->isHeading) return std::nullopt;
  Selected selected;
  selected.bookmarkIndex = at->bookmarkIndex;
  const bool read = index.readBook(at->bookIndex, selected.book) &&
                    index.readBookmark(at->bookIndex, at->bookmarkIndex, selected.bookmark);
  closeCard();
  if (!read) {
    LOG_ERR("GBA", "Cannot read the bookmark of row %d", selectorIndex);
    return std::nullopt;
  }
  return selected;
}

void GlobalBookmarksActivity::changeIndex(const GlobalBookmarkIndex::Book& book,
                                          const std::vector<Bookmark>& bookmarks) {
  const bool changed = GLOBAL_BOOKMARKS.prepare(book, bookmarks);
  {
    RenderLock lock(*this);
    if (changed) GLOBAL_BOOKMARKS.put();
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
    changeIndex(selected->book, {});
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

template <typename Op>
void GlobalBookmarksActivity::mutateBookmark(const Selected& selected, Op&& op) {
  BookmarkStore store;
  store.load(selected.book.cacheDir);
  if (!store.wasRead()) return;

  // The store is saved while a book is read, the index as it closes: a restart in between leaves them apart. The page
  // alone may differ, it follows the layout.
  const size_t at = selected.bookmarkIndex;
  const auto& all = store.getAll();
  if (at < all.size() && all[at].spineIndex == selected.bookmark.spineIndex && all[at].name == selected.bookmark.name) {
    op(store, at);
    store.save();
    if (store.isDirty()) return;  // not on the card: the row stays as well
  } else {
    LOG_INF("GBA", "The bookmarks of %s changed since they were listed", selected.book.sourcePath.c_str());
  }
  changeIndex(selected.book, all);
}

void GlobalBookmarksActivity::deleteSelected() {
  const auto selected = readSelected();
  if (!selected) return;

  mutateBookmark(*selected, [](BookmarkStore& store, const size_t at) { store.removeAt(at); });

  if (rowCount() == 0) {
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
    const DrawnRow& drawn = drawnRow(selectorIndex);
    initial = drawn.value.empty() ? drawn.title : BookmarkLabel::asName(drawn.title, selected->bookmark);
    closeCard();
  }

  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), initial,
                                                                 BookmarkStore::MAX_NAME_LENGTH, InputType::Text),
                         [this, selected = std::move(*selected)](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             const auto& kr = std::get<KeyboardResult>(result.data);
                             mutateBookmark(
                                 selected, [&kr](BookmarkStore& store, const size_t at) { store.rename(at, kr.text); });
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
  if (total == 0) {
    renderer.drawText(UI_10_FONT_ID, contentRect.x + metrics.contentSidePadding, contentTop + 20,
                      tr(STR_NO_GLOBAL_BOOKMARKS));
  } else {
    GUI.drawList(
        renderer, Rect{contentRect.x, contentTop, contentRect.width, contentHeight}, total, selectorIndex,
        [this](int row) { return drawnRow(row).title; }, nullptr, nullptr,
        [this](int row) { return drawnRow(row).value; });
    closeCard();  // no file stays open between frames
  }

  const bool hasBookmarks = total > 0 && !isSeparatorRow(selectorIndex);
  const auto hints =
      mappedInput.mapHints(tr(STR_HOME), hasBookmarks ? tr(STR_OPEN) : "", hasBookmarks ? tr(STR_RENAME) : "",
                           hasBookmarks ? tr(STR_DELETE) : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);

  renderer.displayBuffer();
}

ListRowTap::Result GlobalBookmarksActivity::selectListRow(const int index) {
  return ListRowTap::apply(index, rowCount(), selectorIndex);
}

bool GlobalBookmarksActivity::pageList(ListPageDirection /*direction*/) { return true; }
