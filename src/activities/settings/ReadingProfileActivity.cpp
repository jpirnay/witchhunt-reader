#include "ReadingProfileActivity.h"

#include <GfxRenderer.h>
#include <HeapFit.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "EnumSelectionActivity.h"
#include "ProfileDefaults.h"
#include "ReadingProfileChoice.h"
#include "activities/ActivityManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"

namespace fui = freeink::ui;
using FileType = ReadingProfile::DefaultFor::FileType;

ReadingProfileActivity::ReadingProfileActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const uint8_t id)
    : UiListActivity("ReadingProfile", renderer, mappedInput),
      id_(id),
      // None, then the file types: an option's index is its FileType.
      fileTypeSetting_(
          SettingInfo::DynamicEnumCtx(
              StrId::STR_DEFAULT_FOR_FILE_TYPE, {StrId::STR_NONE_OPT}, this,
              [](const void* ctx) -> uint8_t {
                return static_cast<const ReadingProfileActivity*>(ctx)->pickedFileType_;
              },
              [](void* ctx, uint8_t v) { static_cast<ReadingProfileActivity*>(ctx)->pickedFileType_ = v; })
              .withLiteralOptions(
                  [](const uint8_t index) { return ProfileDefaults::fileTypeName(static_cast<FileType>(index + 1)); },
                  static_cast<uint8_t>(FileType::Markdown))),
      languageSetting_(SettingInfo::DynamicEnumCtx(
                           StrId::STR_DEFAULT_FOR_LANGUAGE, {}, this,
                           [](const void* ctx) -> uint8_t {
                             return static_cast<const ReadingProfileActivity*>(ctx)->pickedLanguage_;
                           },
                           [](void* ctx, uint8_t v) { static_cast<ReadingProfileActivity*>(ctx)->pickedLanguage_ = v; })
                           .withDynamicOptions(
                               [](const void* ctx) -> uint8_t {
                                 return static_cast<uint8_t>(
                                     static_cast<const ReadingProfileActivity*>(ctx)->languageOptions_.size());
                               },
                               [](const void* ctx, const uint8_t index) -> std::string {
                                 return ProfileDefaults::languageText(
                                     static_cast<const ReadingProfileActivity*>(ctx)->languageOptions_[index]);
                               })) {
  if (const ReadingProfile* profile = profiles_.find(id_)) condition_ = profile->defaultFor;
  languageText_ = ProfileDefaults::languageText(condition_);
}

void ReadingProfileActivity::onEnter() {
  UiListActivity::onEnter();
  if (profiles_.find(id_) == nullptr) finish();
}

// ActivityManager calls this on the loop task and holds the render lock, which is not recursive.
void ReadingProfileActivity::onExit() {
  if (ProfileDefaults::unsaved(profiles_.find(id_), condition_)) {
    ReadingProfiles next = ReadingProfiles::load();
    if (!writeCondition(next)) LOG_ERR("RPR", "Left a profile's page without saving its default");
  }
  UiListActivity::onExit();
}

void ReadingProfileActivity::onBackButton() {
  if (!saveFailed_ && ProfileDefaults::unsaved(profiles_.find(id_), condition_)) {
    ReadingProfiles next = ReadingProfiles::load();
    if (!writeCondition(next)) {
      saveFailed_ = true;
      showSaveFailed();
      return;
    }
    adopt(std::move(next));
  }
  finish();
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
  fui::ListItem& typeRow = rowItems_[static_cast<int>(Row::DefaultForFileType)];
  typeRow.label = tr(STR_DEFAULT_FOR_FILE_TYPE);
  typeRow.value = ProfileDefaults::fileTypeName(condition_.fileType);
  typeRow.actionValue = static_cast<int16_t>(Row::DefaultForFileType);
  fui::ListItem& languageRow = rowItems_[static_cast<int>(Row::DefaultForLanguage)];
  languageRow.label = tr(STR_DEFAULT_FOR_LANGUAGE);
  languageRow.value = languageText_.c_str();
  // Two rows read as two defaults, and they are one.
  const bool both = condition_.fileType != FileType::Any && !condition_.language.empty();
  languageRow.subtitle = both ? tr(STR_DEFAULT_FOR_BOTH) : nullptr;
  languageRow.actionValue = static_cast<int16_t>(Row::DefaultForLanguage);
  fui::ListItem& deleteRow = rowItems_[static_cast<int>(Row::Delete)];
  deleteRow.label = tr(STR_DELETE);
  deleteRow.actionValue = static_cast<int16_t>(Row::Delete);

  fui::ListProps props = listProps(screen);
  props.items = rowItems_;
  props.count = ROWS;
  props.valueInset = 8;  // air between the value and the row edge
  // The row with a subtitle grows by it. Wrapped: it is longer than the narrowest screen is wide.
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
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
    case Row::DefaultForFileType:
      askFileType();
      return;
    case Row::DefaultForLanguage:
      askLanguage();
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
  ReadingProfiles next = ReadingProfiles::load();
  if (!write(next, [name](ReadingProfile& profile) { profile.name = name; })) {
    showSaveFailed();
    return;
  }
  adopt(std::move(next));
}

void ReadingProfileActivity::askFileType() {
  pickedFileType_ = static_cast<uint8_t>(condition_.fileType);
  startActivityForResult(std::make_unique<EnumSelectionActivity>(renderer, mappedInput, fileTypeSetting_),
                         // Left with Back, the choice is still the one it opened with.
                         [this](const ActivityResult&) {
                           ReadingProfile::DefaultFor chosen = condition_;
                           chosen.fileType = static_cast<FileType>(pickedFileType_);
                           choose(chosen);
                         });
}

void ReadingProfileActivity::askLanguage() {
  if (!heapHasBlockFor(ProfileDefaults::mostLanguageOptions() * sizeof(ReadingProfile::DefaultFor))) {
    LOG_ERR("RPR", "No memory for the list of languages");
    message_.show(tr(STR_DICT_LOW_MEMORY));
    requestUpdate();
    return;
  }
  languageOptions_ = ProfileDefaults::languageOptions(condition_);
  const auto present = std::find(languageOptions_.begin(), languageOptions_.end(), condition_);
  pickedLanguage_ = static_cast<uint8_t>(present - languageOptions_.begin());
  startActivityForResult(std::make_unique<EnumSelectionActivity>(renderer, mappedInput, languageSetting_),
                         // As above. The list is gone by now, and with it what read the options.
                         [this](const ActivityResult&) {
                           const auto options = std::move(languageOptions_);
                           if (pickedLanguage_ < options.size()) choose(options[pickedLanguage_]);
                         });
}

void ReadingProfileActivity::choose(const ReadingProfile::DefaultFor& condition) {
  if (condition == condition_) return;
  // Back says it again when this one cannot be saved either.
  saveFailed_ = false;
  RenderLock lock(*this);
  condition_ = condition;
  languageText_ = ProfileDefaults::languageText(condition_);
}

// `file` comes from load() rather than being a copy of profiles_: load() asks the heap first, a copy would not.
template <typename Edit>
bool ReadingProfileActivity::write(ReadingProfiles& file, const Edit edit) const {
  const ReadingProfile* old = file.find(id_);
  if (old == nullptr) return false;
  ReadingProfile changed = *old;
  edit(changed);
  return file.update(changed) == ReadingProfiles::Change::Ok;
}

bool ReadingProfileActivity::writeCondition(ReadingProfiles& file) const {
  return write(file, [this](ReadingProfile& profile) { profile.defaultFor = condition_; });
}

void ReadingProfileActivity::adopt(ReadingProfiles&& file) {
  RenderLock lock(*this);
  profiles_ = std::move(file);
}

void ReadingProfileActivity::askDelete() {
  const ReadingProfile* profile = profiles_.find(id_);
  if (profile == nullptr) return;
  startActivityForResult(
      std::make_unique<ConfirmationActivity>(renderer, mappedInput,
                                             ConfirmationActivity::Question{.headline = profile->name,
                                                                            .message = tr(STR_DELETE_PROFILE),
                                                                            .acceptLabel = StrId::STR_DELETE,
                                                                            .messageMaxLines = 8}),
      [this](const ActivityResult& result) {
        if (!result.isCancelled) deleteProfile();
      });
}

// A book that still names the profile needs no change: an id without a profile reads as nothing picked
// (resolveBookReaderSettings()).
void ReadingProfileActivity::deleteProfile() {
  ReadingProfiles next = ReadingProfiles::load();
  if (next.remove(id_) != ReadingProfiles::Change::Ok) {
    showSaveFailed();
    return;
  }
  // With the profile gone nothing is left to write.
  adopt(std::move(next));
  finish();
}

void ReadingProfileActivity::showSaveFailed() {
  message_.show(tr(STR_PROFILE_SAVE_FAILED));
  requestUpdate();
}
