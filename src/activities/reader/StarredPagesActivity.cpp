#include "StarredPagesActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "BookmarkLabel.h"
#include "MappedInputManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/ToggleNotice.h"

namespace {
void say(const StrId text) {
  ToggleNotice::showMessage(I18N.get(text), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
}
}  // namespace

std::string StarredPagesActivity::getDefaultTitle(const Bookmark& bookmark) const {
  if (!epub) return BookmarkLabel::page(bookmark);
  const int tocIndex = epub->getTocIndexForSpineIndex(bookmark.spineIndex);
  return BookmarkLabel::chapter(tocIndex != -1 ? epub->getTocItem(tocIndex).title : std::string(), bookmark);
}

void StarredPagesActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

std::optional<Bookmark> StarredPagesActivity::readSelected() {
  if (selectorIndex >= rowCount()) return std::nullopt;
  RenderLock lock(*this);
  BookmarkStore::Rows rows(bookmarkStore);
  if (const Bookmark* const selected = rows.at(selectorIndex)) return *selected;
  say(StrId::STR_SD_CARD_ERROR);
  return std::nullopt;
}

void StarredPagesActivity::startRename() {
  const auto selected = readSelected();
  if (!selected) return;
  std::string initial = selected->name;
  if (initial.empty()) {
    RenderLock lock(*this);
    initial = getDefaultTitle(*selected);
    if (epub) initial = BookmarkLabel::asName(initial, *selected);
  }
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), initial,
                                                                 BookmarkStore::MAX_NAME_LENGTH, InputType::Text),
                         [this, renamed = selectorIndex](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             const auto& kr = std::get<KeyboardResult>(result.data);
                             RenderLock lock(*this);
                             if (!bookmarkStore.rename(renamed, kr.text)) say(StrId::STR_BOOKMARKS_NOT_SAVED);
                           }
                           requestUpdate();
                         });
}

void StarredPagesActivity::deleteSelected() {
  if (selectorIndex >= rowCount()) return;
  {
    RenderLock lock(*this);
    if (!bookmarkStore.removeAt(selectorIndex)) say(StrId::STR_DELETE_FAILED);
    if (selectorIndex > 0 && selectorIndex >= rowCount()) selectorIndex = rowCount() - 1;
  }
  if (rowCount() == 0) {
    leave();
    return;
  }
  requestUpdate();
}

void StarredPagesActivity::leave() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void StarredPagesActivity::loop() {
  const int totalItems = rowCount();

  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    if (ev.button == MappedInputManager::Button::Back && ev.type == ButtonEventManager::PressType::Short) {
      leave();
      return;
    }

    if (totalItems > 0 && ev.button == MappedInputManager::Button::Confirm &&
        ev.type == ButtonEventManager::PressType::Short) {
      if (const auto selected = readSelected()) {
        setResult(StarredPageResult{selected->spineIndex, selected->pageNumber});
        finish();
      }
      return;
    }

    // Logical Left/Right only, matching the hints this screen draws (Rename / Delete). They are
    // the front strip in portrait and the side buttons in landscape, and drawn wherever they land
    // — but never the pair that scrolls the list, which is what matters here: the PageBack/
    // PageForward names that used to be matched instead are the SIDE buttons under another name
    // (see ButtonEventManager's aliasing note), so pressing Up to move the selection also opened
    // the rename keyboard.
    if (totalItems > 0 && MappedInputManager::isDirection(ev.button, MappedInputManager::Direction::Left) &&
        ev.type == ButtonEventManager::PressType::Short) {
      startRename();
      return;
    }

    if (totalItems > 0 && MappedInputManager::isDirection(ev.button, MappedInputManager::Direction::Right) &&
        ev.type == ButtonEventManager::PressType::Short) {
      deleteSelected();
      return;
    }
  }

  if (totalItems == 0) return;

  // Step on logical Up/Down only: logical Left/Right are this screen's rename and delete (handled
  // above), so they cannot also drive the list — binding them here made a single press both move
  // the selection and fire the action. The page jump is the double-click on Up/Down.
  buttonNavigator.onNextList(ButtonNavigator::getStepNextButtons(), selectorIndex, totalItems,
                             [this] { requestUpdate(); });
  buttonNavigator.onPreviousList(ButtonNavigator::getStepPreviousButtons(), selectorIndex, totalItems,
                                 [this] { requestUpdate(); });
}

void StarredPagesActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  // Opened over the reader, so in the book's orientation: both measured from the content area's
  // top, which a hint strip can occupy there.
  const Rect body = UITheme::getBodyRect(renderer, true, true);

  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, true, true), tr(STR_STARRED_PAGES));

  const int totalItems = rowCount();

  if (totalItems == 0) {
    GUI.drawBodyText(renderer, body, body.y + 20,
                     bookmarkStore.wasRead() ? tr(STR_NO_STARRED_PAGES) : tr(STR_BOOKMARKS_UNREADABLE),
                     {.centered = false});
  } else {
    // The rows in view, read from the card.
    BookmarkStore::Rows rows(bookmarkStore);
    GUI.drawList(
        renderer, Rect{body.x, body.y, body.width, body.height - metrics.verticalSpacing}, totalItems, selectorIndex,
        [&](const int index) {
          const Bookmark* const bookmark = rows.at(index);
          if (bookmark == nullptr) return std::string(tr(STR_SD_CARD_ERROR));
          char number[16];
          snprintf(number, sizeof(number), "%d. ", index + 1);
          return number + (bookmark->name.empty() ? getDefaultTitle(*bookmark) : bookmark->name);
        },
        nullptr, nullptr,
        [&](const int index) {
          // The page of a star that shows its chapter: beside the title, where a long one cannot push it off the row.
          const Bookmark* const bookmark = rows.at(index);
          return bookmark != nullptr && epub && bookmark->name.empty() ? BookmarkLabel::page(*bookmark) : std::string();
        });
  }

  const bool hasItems = totalItems > 0;
  const auto hints = mappedInput.mapHints(tr(STR_BACK), hasItems ? tr(STR_SELECT) : "", hasItems ? tr(STR_RENAME) : "",
                                          hasItems ? tr(STR_DELETE) : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);

  renderer.displayBuffer();
}

ListRowTap::Result StarredPagesActivity::selectListRow(const int index) {
  return ListRowTap::apply(index, rowCount(), selectorIndex);
}

bool StarredPagesActivity::pageList(ListPageDirection /*direction*/) { return true; }
