#pragma once

#include <cstdint>

#include "ListMessage.h"
#include "ReadingProfiles.h"
#include "activities/UiListActivity.h"
#include "activities/settings/SettingInfo.h"

// The page of one reading profile, after OpdsSettingsActivity: Rename, Default for File Type and Delete. It closes when
// the profile is deleted, and at once when there is none with this id.
class ReadingProfileActivity final : public UiListActivity {
 public:
  explicit ReadingProfileActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, uint8_t id);

  void onEnter() override;

  // A file type as it is shown, not translated; "None" for Any.
  static const char* fileTypeName(ReadingProfile::DefaultFor::FileType type);

 private:
  enum class Row : uint8_t { Rename, DefaultForFileType, Delete };
  static constexpr int ROWS = 3;

  int listCount() const override { return ROWS; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onSelectionChanged(int /*index*/) override { message_.takeDown(); }
  bool handleCustomInput() override;
  void drawFooter() override;
  const char* headerTitle() const override;

  void askName();
  void askFileType();
  void askDelete();
  void renameTo(std::string_view name);
  void makeDefaultFor(ReadingProfile::DefaultFor::FileType type);
  // Writes the profile as the file has it, changed by `edit`, and takes that as what is on show.
  template <typename Edit>
  void changeProfile(Edit edit);
  void deleteProfile();
  void showSaveFailed();

  const uint8_t id_;
  // What is on show: the rows and the header point into its strings, so it is replaced under the render lock. A change
  // is made through an object of its own.
  ReadingProfiles profiles_ = ReadingProfiles::load();
  ListMessage message_;
  // What the list of file types reads and writes: the choice made there, a ReadingProfile::DefaultFor::FileType.
  uint8_t pickedFileType_ = 0;
  // Kept here: the list holds a reference to it.
  const SettingInfo fileTypeSetting_;
  freeink::ui::ListItem rowItems_[ROWS]{};
};
