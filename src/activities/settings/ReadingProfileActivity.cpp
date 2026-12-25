#include "ReadingProfileActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <memory>
#include <string>
#include <utility>

#include "ReadingProfileChoice.h"
#include "activities/ActivityManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"

namespace fui = freeink::ui;

ReadingProfileActivity::ReadingProfileActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const uint8_t id)
    : UiListActivity("ReadingProfile", renderer, mappedInput), id_(id) {}

void ReadingProfileActivity::onEnter() {
  UiListActivity::onEnter();
  if (profiles_.find(id_) == nullptr) finish();
}

const char* ReadingProfileActivity::headerTitle() const {
  const ReadingProfile* profile = profiles_.find(id_);
  return profile ? profile->name.c_str() : nullptr;
}

// Runs on the render task, which holds the render lock. Pointer assignments only.
void ReadingProfileActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);

  const ReadingProfile* profile = profiles_.find(id_);
  if (profile == nullptr) return;

  fui::ListItem& renameRow = rowItems_[static_cast<int>(Row::Rename)];
  renameRow.label = tr(STR_RENAME);
  renameRow.value = profile->name.c_str();
  renameRow.actionValue = static_cast<int16_t>(Row::Rename);
  fui::ListItem& deleteRow = rowItems_[static_cast<int>(Row::Delete)];
  deleteRow.label = tr(STR_DELETE);
  deleteRow.actionValue = static_cast<int16_t>(Row::Delete);

  fui::ListProps props = listProps(screen);
  props.items = rowItems_;
  props.count = ROWS;
  props.valueInset = 8;  // air between the value and the row edge
  addList(screen, props);
}

void ReadingProfileActivity::drawFooter() {
  UiListActivity::drawFooter();
  message_.draw(renderer);
}

bool ReadingProfileActivity::handleCustomInput() {
  if (message_.takeDownOnInput(mappedInput)) requestUpdate();
  return false;
}

void ReadingProfileActivity::activateIndex(const int index) {
  nav.selected = index;
  // Activation opens another screen; a lingering flash would gray an unrelated row.
  app.clearTapFlash();
  message_.takeDown();

  switch (static_cast<Row>(index)) {
    case Row::Rename:
      askName();
      return;
    case Row::Delete:
      askDelete();
      return;
  }
}

void ReadingProfileActivity::askName() {
  const ReadingProfile* profile = profiles_.find(id_);
  if (profile == nullptr) return;
  startActivityForResult(
      std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_PROFILE_NAME), profile->name,
                                              ReadingProfiles::kMaxNameBytes, InputType::Text),
      [this](const ActivityResult& result) {
        if (!result.isCancelled) renameTo(trimmedProfileName(std::get<KeyboardResult>(result.data).text));
      });
}

void ReadingProfileActivity::renameTo(const std::string_view name) {
  const ReadingProfile* shown = profiles_.find(id_);
  if (shown == nullptr || name.empty() || name == shown->name) return;

  // Written without the render lock, through an object of its own. load() asks the heap first, which a copy of
  // profiles_ would not.
  ReadingProfiles next = ReadingProfiles::load();
  ReadingProfiles::Change change = ReadingProfiles::Change::NotFound;
  if (const ReadingProfile* old = next.find(id_)) {
    ReadingProfile changed = *old;
    changed.name = name;
    change = next.update(changed);
  }
  if (change != ReadingProfiles::Change::Ok) {
    showSaveFailed();
    return;
  }
  RenderLock lock(*this);
  profiles_ = std::move(next);
}

void ReadingProfileActivity::askDelete() {
  const ReadingProfile* profile = profiles_.find(id_);
  if (profile == nullptr) return;
  startActivityForResult(
      std::make_unique<ConfirmationActivity>(
          renderer, mappedInput,
          ConfirmationActivity::Question{
              .headline = profile->name, .message = tr(STR_DELETE_PROFILE), .acceptLabel = StrId::STR_DELETE}),
      [this](const ActivityResult& result) {
        if (!result.isCancelled) deleteProfile();
      });
}

// A book that still names the profile needs no change: an id without a profile reads as none
// (resolveBookReaderSettings()).
void ReadingProfileActivity::deleteProfile() {
  ReadingProfiles next = ReadingProfiles::load();
  if (next.remove(id_) != ReadingProfiles::Change::Ok) {
    showSaveFailed();
    return;
  }
  finish();
}

void ReadingProfileActivity::showSaveFailed() {
  message_.show(tr(STR_PROFILE_SAVE_FAILED));
  requestUpdate();
}
