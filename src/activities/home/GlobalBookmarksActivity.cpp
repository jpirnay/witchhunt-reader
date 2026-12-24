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
  rebuildRows();

  const int first = firstSelectableIndex();
  selectorIndex = first >= 0 ? first : 0;

  if (restoreHint.target == ReturnTo::GlobalBookmarks) {
    const auto& entries = GLOBAL_BOOKMARKS.getEntries();
    if (!restoreHint.selectionContext.empty() && restoreHint.selectBookmarkIndex >= 0) {
      for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.isSeparator) continue;
        if (row.bookmarkIndex == static_cast<size_t>(restoreHint.selectBookmarkIndex) &&
            row.bookIndex < entries.size() && entries[row.bookIndex].sourcePath == restoreHint.selectionContext) {
          selectorIndex = static_cast<int>(i);
          break;
        }
      }
    }
    if (selectorIndex < 0 || selectorIndex >= static_cast<int>(rows.size()) || isSeparatorRow(selectorIndex)) {
      const int fallback = firstSelectableIndex();
      selectorIndex = fallback >= 0 ? fallback : 0;
    }
    restoreHint = {};
  }

  const auto total = static_cast<int>(rows.size());
  buttonNavigator.setSelectablePredicate([this](int index) { return !isSeparatorRow(index); }, total);

  requestUpdate();
}

void GlobalBookmarksActivity::onExit() {
  Activity::onExit();
  rows.clear();
  buttonNavigator.clearSelectablePredicate();
  indexHold.reset();
}

void GlobalBookmarksActivity::rebuildRows() {
  rows.clear();
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  for (size_t bi = 0; bi < entries.size(); bi++) {
    const auto& entry = entries[bi];
    if (entry.bookmarks.empty()) continue;
    Row sep;
    sep.isSeparator = true;
    sep.bookIndex = bi;
    rows.push_back(sep);
    for (size_t mi = 0; mi < entry.bookmarks.size(); mi++) {
      Row row;
      row.isSeparator = false;
      row.bookIndex = bi;
      row.bookmarkIndex = mi;
      rows.push_back(row);
    }
  }
}

bool GlobalBookmarksActivity::isSeparatorRow(int index) const {
  return index >= 0 && index < static_cast<int>(rows.size()) && rows[index].isSeparator;
}

int GlobalBookmarksActivity::firstSelectableIndex() const {
  for (size_t i = 0; i < rows.size(); i++) {
    if (!rows[i].isSeparator) return static_cast<int>(i);
  }
  return -1;
}

const BookmarkStore::Bookmark* GlobalBookmarksActivity::bookmarkOf(const int index) const {
  if (index < 0 || index >= static_cast<int>(rows.size()) || rows[index].isSeparator) return nullptr;
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  const auto& row = rows[index];
  if (row.bookIndex >= entries.size() || row.bookmarkIndex >= entries[row.bookIndex].bookmarks.size()) return nullptr;
  return &entries[row.bookIndex].bookmarks[row.bookmarkIndex];
}

const std::string& GlobalBookmarksActivity::chapterOf(Row& row, const BookmarkStore::Bookmark& bookmark) {
  if (!row.chapter.empty()) return row.chapter;
  if (labelBookIndex != row.bookIndex) {
    labelBookIndex = row.bookIndex;
    labelBook = makeUniqueNoThrow<BookMetadataCache>(GLOBAL_BOOKMARKS.getEntries()[row.bookIndex].cacheDir);
    if (labelBook && !labelBook->load()) labelBook.reset();
  }
  std::string title;
  if (labelBook) {
    title = BookmarkLabel::chapterTitle(*labelBook, bookmark.spineIndex, SETTINGS.syntheticTocFallback != 0);
  }
  row.chapter = BookmarkLabel::chapter(title, bookmark);
  return row.chapter;
}

std::string GlobalBookmarksActivity::getRowTitle(int index) {
  if (index < 0 || index >= static_cast<int>(rows.size())) return {};
  auto& row = rows[index];
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  if (row.bookIndex >= entries.size()) return {};
  const auto& entry = entries[row.bookIndex];

  if (row.isSeparator) {
    return UITheme::makeSeparatorTitle(entry.title.empty() ? entry.sourcePath : entry.title);
  }

  const auto* bm = bookmarkOf(index);
  if (!bm) return {};
  if (!bm->name.empty()) return bm->name;
  return entry.isTxt ? BookmarkLabel::page(*bm) : chapterOf(row, *bm);
}

std::string GlobalBookmarksActivity::getRowValue(const int index) const {
  const auto* bm = bookmarkOf(index);
  if (!bm || !bm->name.empty() || GLOBAL_BOOKMARKS.getEntries()[rows[index].bookIndex].isTxt) return {};
  return BookmarkLabel::page(*bm);
}

template <typename Change>
void GlobalBookmarksActivity::changeIndex(Change&& change) {
  {
    RenderLock lock(*this);
    change();
    rebuildRows();
    const int total = static_cast<int>(rows.size());
    selectorIndex = std::clamp(selectorIndex, 0, std::max(total - 1, 0));
    if (isSeparatorRow(selectorIndex)) {
      const int next = ButtonNavigator::nextIndex(selectorIndex, total, [this](int i) { return !isSeparatorRow(i); });
      if (next >= 0) selectorIndex = next;
    }
  }
  buttonNavigator.setSelectablePredicate([this](int index) { return !isSeparatorRow(index); },
                                         static_cast<int>(rows.size()));
  GLOBAL_BOOKMARKS.save();
}

void GlobalBookmarksActivity::openSelected() {
  if (isSeparatorRow(selectorIndex)) return;
  const auto& row = rows[selectorIndex];
  const auto& entries = GLOBAL_BOOKMARKS.getEntries();
  if (row.bookIndex >= entries.size()) return;
  const auto& entry = entries[row.bookIndex];
  if (row.bookmarkIndex >= entry.bookmarks.size()) return;
  const auto& bm = entry.bookmarks[row.bookmarkIndex];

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
  hint.selectBookmarkIndex = static_cast<int>(row.bookmarkIndex);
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
  if (isSeparatorRow(selectorIndex)) return;
  const auto& row = rows[selectorIndex];
  const size_t bookmarkIndex = row.bookmarkIndex;

  mutateBook(row.bookIndex, [bookmarkIndex](BookmarkStore& store) {
    if (bookmarkIndex >= store.getAll().size()) return false;
    store.removeAt(bookmarkIndex);
    return true;
  });

  if (rows.empty()) {
    onGoHome();
    return;
  }
  requestUpdate();
}

void GlobalBookmarksActivity::renameSelected() {
  if (isSeparatorRow(selectorIndex)) return;
  const auto& row = rows[selectorIndex];
  if (!bookmarkOf(selectorIndex)) return;

  const size_t bookIndex = row.bookIndex;
  const size_t bookmarkIndex = row.bookmarkIndex;
  std::string initial;
  {
    RenderLock lock(*this);
    initial = getRowTitle(selectorIndex);
    if (!getRowValue(selectorIndex).empty()) initial = BookmarkLabel::asName(initial, *bookmarkOf(selectorIndex));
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
  const int total = static_cast<int>(rows.size());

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

  if (rows.empty()) {
    renderer.drawText(UI_10_FONT_ID, contentRect.x + metrics.contentSidePadding, contentTop + 20,
                      tr(STR_NO_GLOBAL_BOOKMARKS));
  } else {
    GUI.drawList(
        renderer, Rect{contentRect.x, contentTop, contentRect.width, contentHeight}, static_cast<int>(rows.size()),
        selectorIndex, [this](int index) { return getRowTitle(index); }, nullptr, nullptr,
        [this](int index) { return getRowValue(index); });
    labelBook.reset();  // no file stays open between frames
    labelBookIndex.reset();
  }

  const bool hasBookmarks = !rows.empty() && !isSeparatorRow(selectorIndex);
  const auto hints =
      mappedInput.mapHints(tr(STR_HOME), hasBookmarks ? tr(STR_OPEN) : "", hasBookmarks ? tr(STR_RENAME) : "",
                           hasBookmarks ? tr(STR_DELETE) : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);

  renderer.displayBuffer();
}

ListRowTap::Result GlobalBookmarksActivity::selectListRow(const int index) {
  return ListRowTap::apply(index, static_cast<int>(rows.size()), selectorIndex);
}

bool GlobalBookmarksActivity::pageList(ListPageDirection /*direction*/) { return true; }
