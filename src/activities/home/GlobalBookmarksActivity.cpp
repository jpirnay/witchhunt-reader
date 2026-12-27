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

  indexHold.emplace();
  GLOBAL_BOOKMARKS.reconcile();

  const int total = rowCount();
  const int first = total > 0 ? 1 : 0;  // the first book's first bookmark, below its heading
  selectorIndex = first;

  if (restoreHint.target == ReturnTo::GlobalBookmarks) {
    if (!restoreHint.selectionContext.empty() && restoreHint.selectBookmarkIndex >= 0) {
      selectorIndex = BookmarkRows::find(GLOBAL_BOOKMARKS.getEntries(), restoreHint.selectionContext,
                                         static_cast<size_t>(restoreHint.selectBookmarkIndex))
                          .value_or(first);
    }
    restoreHint = {};
  }

  buttonNavigator.setSelectablePredicate([](int index) { return !isSeparatorRow(index); }, total);

  requestUpdate();
}

void GlobalBookmarksActivity::onExit() {
  Activity::onExit();
  drawnChapters = {};
  buttonNavigator.clearSelectablePredicate();
  indexHold.reset();
}

int GlobalBookmarksActivity::rowCount() { return BookmarkRows::count(GLOBAL_BOOKMARKS.getEntries()); }

bool GlobalBookmarksActivity::isSeparatorRow(const int index) {
  const auto row = BookmarkRows::at(GLOBAL_BOOKMARKS.getEntries(), index);
  return row && row->isHeading;
}

const std::string& GlobalBookmarksActivity::chapterOf(const int index, const size_t bookIndex,
                                                      const BookmarkStore::Bookmark& bookmark) {
  DrawnChapter& drawn = drawnChapters[static_cast<size_t>(index) % drawnChapters.size()];
  if (drawn.row == index) return drawn.chapter;
  if (labelBookIndex != bookIndex) {
    labelBookIndex = bookIndex;
    labelBook = makeUniqueNoThrow<BookMetadataCache>(GLOBAL_BOOKMARKS.getEntries()[bookIndex].cacheDir);
    if (labelBook && !labelBook->load()) labelBook.reset();
  }
  std::string title;
  if (labelBook) {
    title = BookmarkLabel::chapterTitle(*labelBook, bookmark.spineIndex, SETTINGS.syntheticTocFallback != 0);
  }
  drawn.chapter = BookmarkLabel::chapter(title, bookmark);
  drawn.row = index;
  return drawn.chapter;
}

std::string GlobalBookmarksActivity::getRowTitle(const int index) {
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  const auto row = BookmarkRows::at(entries, index);
  if (!row) return {};
  const auto& entry = entries[row->bookIndex];
  if (row->isHeading) return UITheme::makeSeparatorTitle(entry.title.empty() ? entry.sourcePath : entry.title);

  const auto& bm = entry.bookmarks[row->bookmarkIndex];
  if (!bm.name.empty()) return bm.name;
  return entry.isTxt ? BookmarkLabel::page(bm) : chapterOf(index, row->bookIndex, bm);
}

std::string GlobalBookmarksActivity::getRowValue(const int index) {
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  const auto row = BookmarkRows::at(entries, index);
  if (!row || row->isHeading || entries[row->bookIndex].isTxt) return {};
  const auto& bm = entries[row->bookIndex].bookmarks[row->bookmarkIndex];
  return bm.name.empty() ? BookmarkLabel::page(bm) : std::string();
}

template <typename Change>
void GlobalBookmarksActivity::changeIndex(Change&& change) {
  {
    RenderLock lock(*this);
    change();
    drawnChapters = {};
    const int total = rowCount();
    selectorIndex = std::clamp(selectorIndex, 0, std::max(total - 1, 0));
    if (isSeparatorRow(selectorIndex)) {
      const int next = ButtonNavigator::nextIndex(selectorIndex, total, [](int i) { return !isSeparatorRow(i); });
      if (next >= 0) selectorIndex = next;
    }
  }
  buttonNavigator.setSelectablePredicate([](int index) { return !isSeparatorRow(index); }, rowCount());
  GLOBAL_BOOKMARKS.save();
}

void GlobalBookmarksActivity::openSelected() {
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  const auto row = BookmarkRows::at(entries, selectorIndex);
  if (!row || row->isHeading) return;
  const auto& entry = entries[row->bookIndex];
  const auto& bm = entry.bookmarks[row->bookmarkIndex];

  if (!Storage.exists(entry.sourcePath.c_str())) {
    LOG_ERR("GBA", "Source file missing, reconciling: %s", entry.sourcePath.c_str());
    changeIndex([this, path = entry.sourcePath] {
      GLOBAL_BOOKMARKS.removeInMemory(path);
      selectorIndex = 0;
    });
    requestUpdate();
    return;
  }

  auto& jump = APP_STATE.pendingBookmarkJump;
  jump.active = true;
  jump.bookPath = entry.sourcePath;
  jump.spineIndex = bm.spineIndex;
  jump.pageNumber = bm.pageNumber;
  APP_STATE.saveToFile();

  LOG_DBG("GBA", "Jumping to bookmark in %s at %u/%u", entry.sourcePath.c_str(), bm.spineIndex, bm.pageNumber);
  ReturnHint hint;
  hint.target = ReturnTo::GlobalBookmarks;
  hint.selectionContext = entry.sourcePath;
  hint.selectBookmarkIndex = static_cast<int>(row->bookmarkIndex);
  activityManager.replaceWithReader(entry.sourcePath, std::move(hint));
}

template <typename Op>
void GlobalBookmarksActivity::mutateBook(size_t bookIndex, Op&& op) {
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  if (bookIndex >= entries.size()) return;
  const std::string sourcePath = entries[bookIndex].sourcePath;  // a copy: the change may erase the entry

  BookmarkStore store;
  store.load(entries[bookIndex].cacheDir);
  if (!op(store)) return;
  store.save();

  changeIndex([&] { GLOBAL_BOOKMARKS.setBookmarksInMemory(sourcePath, store.getAll()); });
}

void GlobalBookmarksActivity::deleteSelected() {
  const auto row = BookmarkRows::at(GLOBAL_BOOKMARKS.getEntries(), selectorIndex);
  if (!row || row->isHeading) return;
  const size_t bookmarkIndex = row->bookmarkIndex;

  mutateBook(row->bookIndex, [bookmarkIndex](BookmarkStore& store) {
    if (bookmarkIndex >= store.getAll().size()) return false;
    store.removeAt(bookmarkIndex);
    return true;
  });

  if (rowCount() == 0) {
    onGoHome();
    return;
  }
  requestUpdate();
}

void GlobalBookmarksActivity::renameSelected() {
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  const auto row = BookmarkRows::at(entries, selectorIndex);
  if (!row || row->isHeading) return;

  const size_t bookIndex = row->bookIndex;
  const size_t bookmarkIndex = row->bookmarkIndex;
  std::string initial;
  {
    RenderLock lock(*this);
    initial = getRowTitle(selectorIndex);
    const auto& bm = entries[bookIndex].bookmarks[bookmarkIndex];
    if (bm.name.empty() && !entries[bookIndex].isTxt) initial = BookmarkLabel::asName(initial, bm);
  }

  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), initial,
                                                                 BookmarkStore::MAX_NAME_LENGTH, InputType::Text),
                         [this, bookIndex, bookmarkIndex](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             const auto& kr = std::get<KeyboardResult>(result.data);
                             mutateBook(bookIndex, [bookmarkIndex, &kr](BookmarkStore& store) {
                               if (bookmarkIndex >= store.getAll().size()) return false;
                               store.rename(bookmarkIndex, kr.text);
                               return true;
                             });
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
        [this](int index) { return getRowTitle(index); }, nullptr, nullptr,
        [](int index) { return getRowValue(index); });
    labelBook.reset();  // no file stays open between frames
    labelBookIndex.reset();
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
