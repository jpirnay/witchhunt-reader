#pragma once

#include <GfxRenderer.h>

#include <string>

#include "SettingInfo.h"
#include "activities/UiListActivity.h"

class MappedInputManager;

/// Full-screen list picker for a single ENUM SettingInfo.
///
/// Generalises the older font-only selector: instead of cycling an enum in place
/// by repeatedly pressing Confirm (tedious and blind for 4-5 option settings), it
/// shows every option as a scrollable list with the current value checked, and
/// writes the chosen value back through the SettingInfo's own accessor path.
///
/// The idea of opening a selection window for a multi-option toggle is adopted
/// from crosspoint-reader PR #2358 (originating in PR #1842 by @pablohc). This
/// implementation reuses the existing MenuListActivity list chrome rather than a
/// separate popup component, so it adds no per-theme render surface and keeps only
/// one activity resident at a time.
///
/// The activity does NOT persist settings itself — the caller's result handler is
/// responsible for SETTINGS.saveToFile() and any dependent-setting normalisation,
/// exactly as the previous font-selector call-sites already did.
class EnumSelectionActivity final : public UiListActivity {
 public:
  EnumSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const SettingInfo& setting)
      : UiListActivity("EnumSelect", renderer, mappedInput), setting(setting) {}

  // A sentence shown above the options, for a setting they do not explain by themselves.
  EnumSelectionActivity& withNote(const StrId text) {
    note = text;
    return *this;
  }

  void onEnter() override;

 private:
  int listCount() const override { return optionCount; }
  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;

  const SettingInfo& setting;
  StrId note = StrId::STR_NONE_OPT;  // none
  int optionCount = 0;
  int chosenRow = 0;  // the option in use
  // The label of the row being laid out: the list reads it before it asks for the next row
  // (fui::ListProps::rowProvider). The Backup Font row has as many options as the card has outline families.
  mutable std::string rowLabel;
};
