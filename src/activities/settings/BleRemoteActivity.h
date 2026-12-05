#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>
#include <vector>

#include "BleRemoteKeyTable.h"
#include "activities/UiListActivity.h"

class MappedInputManager;

// Settings > Controls > Bluetooth Remote: switch the remote on or off, pair one, forget one, teach the linked one its
// keys, swap its two keys. The radio and the remotes belong to src/BleRadio; this screen only asks it. While the screen
// is open the radio does not stop for idleness, so a scan and a pairing can take their time.
//
// The shape (one screen, a menu that opens a search, a list of paired remotes and the remote's keys to teach) is
// CrossPoint Reader's BleSettingsActivity (#3785, Tuan Q. Nguyen with Justin Mitchell; #4187, Uri Tauber).
class BleRemoteActivity final : public UiListActivity {
 public:
  enum class View : uint8_t { Menu, Search, Paired, Keys, Learn };

  // `start` Search: the toggle action found no remote paired yet, and pairing is what the user needs next.
  explicit BleRemoteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const View start = View::Menu)
      : UiListActivity("BleRemote", renderer, mappedInput), startView(start) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;

 private:
  int listCount() const override { return static_cast<int>(rows.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;
  void onBackButton() override;
  [[nodiscard]] bool isRowSelectable(int index) const override;

  // Shows `target` with row `selected` chosen.
  void showView(View target, int selected = 0);
  // Leaves Learn (or any view) for `target`, ending the radio's catch of the remote's presses.
  void stopLearning(View target);
  // Switching on with no remote paired goes straight to the search.
  void setEnabled(bool on);
  void startSearch();
  // What the rows show depends on: a change of it repaints the screen.
  uint32_t signature() const;
  // Rebuilds the rows from the radio; under the render lock, since buildScreen() reads them on the render task.
  void refresh();

  const View startView;
  View view = View::Menu;
  // Written on the loop task under the render lock, read by buildScreen() on the render task.
  std::vector<freeink::ui::ListItem> rows;
  std::vector<std::string> labels;  // the rows' remote names point into these
  // Each remote row's address as it was drawn: a search lists HID remotes first and finds them one by one, so the
  // remote at a row's index can change before the row is chosen.
  std::vector<std::string> addrs;
  std::string status;
  char pairedValue[8] = {};
  uint32_t shownSignature = 0;
  unsigned long lastPollMs = 0;
  unsigned long lastStatusRepaintMs = 0;
  // A search asked for before the radio was up (switching on, or the action's start): it runs once the radio is.
  bool searchPending = false;
  // The address a pairing was asked for: once it links, the screen goes back to the menu, which shows it connected.
  char pairingAddr[18] = {};
  // Learn: the slot the remote's next press is taught to, and since when the screen waits for it.
  BleRemoteKeys::Slot learnSlot = BleRemoteKeys::Slot::PageForward;
  unsigned long learnStartedMs = 0;
  // Keys and Learn: what each slot is called and what it holds, for the rows and the header to point into.
  // Sized for the translations, in UTF-8 bytes: "Page Forward (Long Press)" takes up to 73 (Belarusian) and
  // "Default" up to 31 (Ukrainian). snprintf cuts by bytes, so a smaller buffer can split a letter.
  char slotLabels[BleRemoteKeys::kSlotCount][96] = {};
  char slotValues[BleRemoteKeys::kSlotCount][40] = {};
};
