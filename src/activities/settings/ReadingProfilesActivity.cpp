#include "ReadingProfilesActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "BookReaderSettings.h"
#include "MappedInputManager.h"
#include "ReadingProfileActivity.h"
#include "ReadingProfileChoice.h"
#include "activities/ActivityManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

ReadingProfilesActivity::ReadingProfilesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                 const Mode mode, const BookReaderSettings& book)
    : UiListActivity("ReadingProfiles", renderer, mappedInput), mode_(mode), own_(book.own), traits_(book.traits) {
  for (size_t i = 0; i < std::size(defaultSubtitles_); ++i) {
    const auto type = static_cast<ReadingProfile::DefaultFor::FileType>(i + 1);
    snprintf(defaultSubtitles_[i], sizeof(defaultSubtitles_[i]), tr(STR_DEFAULT_FOR_NAME),
             ReadingProfileActivity::fileTypeName(type));
  }
}

const char* ReadingProfilesActivity::headerTitle() const {
  return mode_ == Mode::Save ? tr(STR_SAVE_TO_PROFILE) : tr(STR_READING_PROFILES);
}

// Called by buildScreen() on the render task, which holds the render lock. Pointer assignments only.
int ReadingProfilesActivity::rebuildRowItems() {
  int count = 0;
  const auto addRow = [this, &count](const char* label, const char* subtitle) {
    fui::ListItem item;
    item.label = label;
    item.subtitle = subtitle;
    item.actionValue = static_cast<int16_t>(count);
    rowItems_[count++] = item;
  };
  if (mode_ == Mode::Save) addRow(tr(STR_NEW_PROFILE), full() ? tr(STR_PROFILES_FULL) : nullptr);
  // The file holds no more than kMaxProfiles, which keeps rowItems_ in bounds.
  for (const ReadingProfile& profile : profiles_.all()) {
    const auto type = static_cast<size_t>(profile.defaultFor.fileType);
    const bool named = mode_ == Mode::Manage && type > 0 && type <= std::size(defaultSubtitles_);
    addRow(profile.name.c_str(), named ? defaultSubtitles_[type - 1] : nullptr);
  }
  return count;
}

void ReadingProfilesActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);

  const int count = rebuildRowItems();
  if (count == 0) {
    // Only Manage mode has no row. Wrapped: the text is longer than the narrowest screen is wide.
    fui::TextStyle style = screen.theme().smallText;
    style.maxLines = 8;
    const int16_t pad = screen.theme().headerSidePadding;
    const auto width = static_cast<int16_t>(screen.contentRect().width - 2 * pad);
    const char* const text = tr(STR_NO_READING_PROFILES_HELP);
    const fui::Rect band = screen.takeTop(fui::measureWrappedText(screen.target(), text, style, width).height);
    screen.target().text(band.inset(fui::Insets{0, pad, 0, pad}), text, style);
    return;
  }

  auto props = listProps(screen);
  // The labels stay on one line: the subtitle row height is fixed.
  props.labelText = {};
  props.items = rowItems_;
  props.count = static_cast<uint16_t>(count);
  addList(screen, props, /*hasSubtitle=*/true);
}

void ReadingProfilesActivity::drawFooter() {
  UiListActivity::drawFooter();
  message_.draw(renderer);
}

void ReadingProfilesActivity::showMessage(const char* message) {
  message_.show(message);
  requestUpdate();
}

void ReadingProfilesActivity::onSelectionChanged(int /*index*/) { message_.takeDown(); }

bool ReadingProfilesActivity::handleCustomInput() {
  if (message_.takeDownOnInput(mappedInput)) requestUpdate();
  return false;
}

// finish() alone would report a result that is not cancelled.
void ReadingProfilesActivity::onBackButton() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void ReadingProfilesActivity::activateIndex(const int index) {
  nav.selected = index;
  // Activation opens another screen or puts a message up; a lingering flash would gray an unrelated row.
  app.clearTapFlash();
  message_.takeDown();

  switch (mode_) {
    case Mode::Save:
      break;
    case Mode::Manage:
      openProfile(index);
      return;
  }

  if (index < newRows()) {
    if (full()) {
      showMessage(tr(STR_PROFILES_FULL));
      return;
    }
    askNewName();
    return;
  }
  const size_t slot = static_cast<size_t>(index - newRows());
  if (slot < profiles_.all().size()) askReplace(profiles_.all()[slot]);
}

void ReadingProfilesActivity::openProfile(const int index) {
  if (static_cast<size_t>(index) >= profiles_.all().size()) return;
  startActivityForResult(std::make_unique<ReadingProfileActivity>(renderer, mappedInput, profiles_.all()[index].id),
                         // The page writes its own changes and reports none.
                         [this](const ActivityResult&) { reload(); });
}

void ReadingProfilesActivity::askNewName() {
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_PROFILE_NAME), "",
                                                                 ReadingProfiles::kMaxNameBytes, InputType::Text),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) return;
                           const std::string_view name = trimmedProfileName(std::get<KeyboardResult>(result.data).text);
                           if (name.empty()) return;
                           // The card is written without the render lock, through an object of its own, which the list
                           // takes over after. Read afresh: a copy of profiles_ would not ask the heap first, and
                           // load() does. Without room it is locked, and the save fails with its message.
                           ReadingProfiles next = ReadingProfiles::load();
                           uint8_t id = 0;
                           const ReadingProfiles::Change change = next.add(name, valuesFrom(next), id);
                           if (change == ReadingProfiles::Change::Ok) adopt(std::move(next));
                           finishSave(change, id);
                         });
}

void ReadingProfilesActivity::askReplace(const ReadingProfile& profile) {
  const uint8_t id = profile.id;
  startActivityForResult(
      std::make_unique<ConfirmationActivity>(
          renderer, mappedInput,
          ConfirmationActivity::Question{
              .headline = profile.name, .message = tr(STR_REPLACE_PROFILE), .acceptLabel = StrId::STR_REPLACE}),
      [this, id](const ActivityResult& result) {
        if (!result.isCancelled) replace(id);
      });
}

void ReadingProfilesActivity::replace(const uint8_t id) {
  // Read afresh, as in askNewName(). A profile that is not in the file now is NotFound.
  ReadingProfiles next = ReadingProfiles::load();
  ReadingProfiles::Change change = ReadingProfiles::Change::NotFound;
  if (const ReadingProfile* old = next.find(id)) {
    ReadingProfile changed = *old;
    changed.values = valuesFrom(next);
    change = next.update(changed);
  }
  if (change == ReadingProfiles::Change::Ok) adopt(std::move(next));
  finishSave(change, id);
}

// Resolved from the object that writes, not taken from the reader's copy of the profile: that one has no card font
// that is missing from the card, and is empty when the profiles could not be read as the book opened. Saved from it,
// the profile would lose those values. A write succeeds only where this object was read in full.
BookReaderOverrides ReadingProfilesActivity::valuesFrom(const ReadingProfiles& writer) const {
  return valuesToSave(resolveBookReaderSettings(own_, writer, traits_, /*familyOnCard=*/nullptr));
}

void ReadingProfilesActivity::adopt(ReadingProfiles&& next) {
  RenderLock lock(*this);
  profiles_ = std::move(next);
}

void ReadingProfilesActivity::reload() {
  adopt(ReadingProfiles::load());
  // The list may be shorter now.
  moveSelectionTo(std::clamp(nav.selected.load(), 0, std::max(0, listCount() - 1)));
}

void ReadingProfilesActivity::finishSave(const ReadingProfiles::Change change, const uint8_t id) {
  switch (change) {
    case ReadingProfiles::Change::Ok:
      setResult(ReadingProfileResult{id});
      finish();
      return;
    case ReadingProfiles::Change::Full:
    case ReadingProfiles::Change::NotFound:
    case ReadingProfiles::Change::CardError:
      // The file that was written to may not hold what is on show. Before the message, which a selection change takes
      // down.
      reload();
      showMessage(change == ReadingProfiles::Change::Full ? tr(STR_PROFILES_FULL) : tr(STR_PROFILE_SAVE_FAILED));
      return;
  }
}
