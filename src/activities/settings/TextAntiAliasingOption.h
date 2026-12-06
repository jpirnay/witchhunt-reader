#pragma once

#include <cstdint>
#include <vector>

#include "CrossPointSettings.h"
#include "SettingInfo.h"

// Text Anti-Aliasing: Off, Fast or Two-Pass (CrossPointSettings::TEXT_ANTI_ALIASING). Only a panel that draws a text
// page and its grey in one refresh (display.supportsOnePassText(), `fastOffered` here) tells Fast from Two-Pass; on any
// other the rows offer Off and On, and On stores Fast, so a card moved to such a panel gets the default.
//
// Built here rather than inline in SettingsList.h and the reader's menus, so the host can check what the rows store and
// show (test/text_anti_aliasing).
namespace TextAntiAliasingOption {

// The option a stored value shows as, -1 for none. Without Fast, Two-Pass shows as On. Every stored value has an
// option whatever the panel: the settings load before the display is up, when no panel answers that it draws Fast,
// and JsonSettingsIO keeps a value of such a row only when it has one.
constexpr int optionOf(const uint8_t value, const bool fastOffered) {
  if (value >= CrossPointSettings::TEXT_AA_COUNT) return -1;
  return fastOffered || value == CrossPointSettings::TEXT_AA_OFF ? value : 1;
}

// The settings row, under Reader -> Reader Font. Option i stores i: Off, then Fast (or On).
inline SettingInfo make(const bool fastOffered) {
  std::vector<StrId> options;
  if (fastOffered) {
    options = {StrId::STR_STATE_OFF, StrId::STR_TEXT_AA_FAST, StrId::STR_TEXT_AA_TWO_PASS};
  } else {
    options = {StrId::STR_STATE_OFF, StrId::STR_STATE_ON};
  }
  auto row = SettingInfo::Enum(StrId::STR_TEXT_AA, &CrossPointSettings::textAntiAliasing, std::move(options),
                               "textAntiAliasing", StrId::STR_CAT_READER);
  row.withOptionValues([](const uint8_t option) { return option; },
                       fastOffered ? +[](const uint8_t value) { return optionOf(value, true); }
                                   : +[](const uint8_t value) { return optionOf(value, false); })
      .withSubmenu(StrId::STR_MENU_READER_FONT)
      .requiring(SettingRequires::GrayscalePanel);
  return row;
}

// A book's override of it, in the reader menu and Quick Overrides: -1 follows the setting, otherwise a stored value.
// Slot 0 is Default. With Fast the setting's options follow it; without, On then Off, as the menus' other switches.
inline std::vector<StrId> overrideOptions(const bool fastOffered) {
  if (fastOffered) {
    return {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_OFF, StrId::STR_TEXT_AA_FAST, StrId::STR_TEXT_AA_TWO_PASS};
  }
  return {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF};
}

// The slot showing `value`, an override or the setting itself (the menu labels Default with the setting's slot).
constexpr uint8_t overrideSlot(const int value, const bool fastOffered) {
  if (value < 0 || value >= CrossPointSettings::TEXT_AA_COUNT) return 0;
  if (fastOffered) return static_cast<uint8_t>(value + 1);
  return value == CrossPointSettings::TEXT_AA_OFF ? 2 : 1;
}

constexpr int8_t overrideFromSlot(const uint8_t slot, const bool fastOffered) {
  if (slot == 0) return -1;
  if (fastOffered) return slot <= CrossPointSettings::TEXT_AA_COUNT ? static_cast<int8_t>(slot - 1) : int8_t{-1};
  return slot == 1 ? int8_t{CrossPointSettings::TEXT_AA_FAST} : int8_t{CrossPointSettings::TEXT_AA_OFF};
}

}  // namespace TextAntiAliasingOption
