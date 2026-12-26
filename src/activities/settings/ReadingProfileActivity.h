#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ListMessage.h"
#include "ReadingProfiles.h"
#include "activities/UiListActivity.h"
#include "activities/settings/SettingInfo.h"

// The page of one reading profile, after OpdsSettingsActivity: Rename, Default for File Type, Default for Language and
// Delete. It closes when the profile is deleted, and at once when there is none with this id.
//
// The two defaults are one condition, written once, as the page is left: ReadingProfiles::update() takes a condition
// away from the profile that has it, so writing one row after the other would take the default for Markdown alone from
// its owner on the way to "Markdown, 中文".
class ReadingProfileActivity final : public UiListActivity {
 public:
  explicit ReadingProfileActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, uint8_t id);

  void onEnter() override;
  // For every way out: Home, sleep and a global action come only here.
  void onExit() override;

 private:
  enum class Row : uint8_t { Rename, DefaultForFileType, DefaultForLanguage, Delete };
  static constexpr int ROWS = 4;

  int listCount() const override { return ROWS; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  void onSelectionChanged(int /*index*/) override { message_.takeDown(); }
  bool handleCustomInput() override;
  void drawFooter() override;
  const char* headerTitle() const override;

  void askName();
  void askFileType();
  void askLanguage();
  void askDelete();
  void renameTo(std::string_view name);
  void deleteProfile();
  // Puts `condition` on show, to be written as the page is left.
  void choose(const ReadingProfile::DefaultFor& condition);
  // Writes the profile as `file`, fresh from load(), has it, changed by `edit`. False when that is not on the card.
  // Takes no render lock, which onExit() runs under.
  template <typename Edit>
  bool write(ReadingProfiles& file, Edit edit) const;
  bool writeCondition(ReadingProfiles& file) const;
  // Takes what was written as this page's.
  void adopt(ReadingProfiles&& file);
  void showSaveFailed();

  const uint8_t id_;
  // As the file has them. The name on show points into it, so it is replaced under the render lock. A change is made
  // through an object of its own.
  ReadingProfiles profiles_ = ReadingProfiles::load();
  // What the profile is the default for as chosen here, and the value of the language's row for it. Changed under the
  // render lock too.
  ReadingProfile::DefaultFor condition_;
  std::string languageText_;
  // Back could not write `condition_` and said so. The next Back leaves whether it can be written or not: onExit()
  // tries once more.
  bool saveFailed_ = false;
  ListMessage message_;
  // What the list of file types reads and writes: the choice made there, a ReadingProfile::DefaultFor::FileType.
  uint8_t pickedFileType_ = 0;
  // The same for the list of languages: its lines, held only while it is open, and the index of the one chosen.
  std::vector<ReadingProfile::DefaultFor> languageOptions_;
  uint8_t pickedLanguage_ = 0;
  // Kept here: the lists hold a reference to them.
  const SettingInfo fileTypeSetting_;
  const SettingInfo languageSetting_;
  freeink::ui::ListItem rowItems_[ROWS]{};
};
