#pragma once

#include <cstdint>

#include "ListMessage.h"
#include "ReadingProfiles.h"
#include "activities/UiListActivity.h"

// The page of one reading profile, after OpdsSettingsActivity: Rename and Delete. It closes when the profile is
// deleted, and at once when there is none with this id.
class ReadingProfileActivity final : public UiListActivity {
 public:
  explicit ReadingProfileActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, uint8_t id);

  void onEnter() override;

 private:
  enum class Row : uint8_t { Rename, Delete };
  static constexpr int ROWS = 2;

  int listCount() const override { return ROWS; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onSelectionChanged(int /*index*/) override { message_.takeDown(); }
  bool handleCustomInput() override;
  void drawFooter() override;
  const char* headerTitle() const override;

  void askName();
  void askDelete();
  void renameTo(std::string_view name);
  void deleteProfile();
  void showSaveFailed();

  const uint8_t id_;
  // What is on show: the rows and the header point into its strings, so it is replaced under the render lock. A change
  // is made through an object of its own.
  ReadingProfiles profiles_ = ReadingProfiles::load();
  ListMessage message_;
  freeink::ui::ListItem rowItems_[ROWS]{};
};
