#pragma once

#include <atomic>
#include <cstdint>

#include "ReadingProfiles.h"
#include "activities/UiListActivity.h"

// The reading profiles as a list, after OpdsServerListActivity.
//
// Save mode ("Save to Profile" in the reader menu) lists "New Profile" and then the profiles. The row activated takes
// what a book with the values `own` is read with (valuesToSave()), a new profile after its name is asked and an
// existing one after a question, and the screen closes with a ReadingProfileResult. Cancelled: nothing was saved.
// Manage mode lists the profiles only.
class ReadingProfilesActivity final : public UiListActivity {
 public:
  enum class Mode : uint8_t { Save, Manage };

  explicit ReadingProfilesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mode mode,
                                   BookReaderOverrides own = {});

 private:
  static constexpr int MAX_ROWS = static_cast<int>(ReadingProfiles::kMaxProfiles) + 1;  // and "New Profile"

  int listCount() const override { return newRows() + static_cast<int>(profiles_.all().size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  void onSelectionChanged(int index) override;
  bool handleCustomInput() override;
  void drawFooter() override;
  const char* headerTitle() const override;

  int newRows() const { return mode_ == Mode::Save ? 1 : 0; }
  bool full() const { return profiles_.all().size() >= ReadingProfiles::kMaxProfiles; }
  int rebuildRowItems();
  void askNewName();
  void askReplace(const ReadingProfile& profile);
  void replace(uint8_t id);
  // What `writer`, the object about to write it, is to store.
  BookReaderOverrides valuesFrom(const ReadingProfiles& writer) const;
  // Takes `next` as the list on show.
  void adopt(ReadingProfiles&& next);
  // Shows what the file holds now.
  void reload();
  // Closes with `id` when the profile is on the card; otherwise says so and stays.
  void finishSave(ReadingProfiles::Change change, uint8_t id);
  void showMessage(const char* message);

  const Mode mode_;
  const BookReaderOverrides own_;
  // The rows point into its strings, so it is replaced under the render lock (adopt()).
  ReadingProfiles profiles_ = ReadingProfiles::load();
  // The message over the list until the next key press, tap or selection change, from the string table. The render
  // task reads it.
  std::atomic<const char*> message_{nullptr};
  freeink::ui::ListItem rowItems_[MAX_ROWS]{};
};
