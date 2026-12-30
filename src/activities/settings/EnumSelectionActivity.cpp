#include "EnumSelectionActivity.h"

#include <I18n.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

uint8_t EnumSelectionActivity::optionCount() const {
  return overrideCount > 0 ? overrideCount : setting.getEnumOptionCount();
}

std::string EnumSelectionActivity::optionLabel(uint8_t index) const {
  if (labelOverride) {
    std::string label = labelOverride(index);
    if (!label.empty()) return label;
  }
  return setting.getEnumOptionLabel(index);
}

ScreenMemory::HeapNeed EnumSelectionActivity::heapToEnter() const {
  // A label past the string's own 15 bytes is a block beside it; most are shorter than twice that.
  constexpr size_t LABEL_TEXT = 32;
  const size_t count = optionCount();
  return {count * (sizeof(std::string) + LABEL_TEXT + sizeof(fui::ListItem)),
          count * std::max(sizeof(std::string), sizeof(fui::ListItem))};
}

void EnumSelectionActivity::onEnter() {
  UiListActivity::onEnter();
  nav.selected = static_cast<int>(setting.getEnumSelectedIndex());
  const int count = static_cast<int>(optionCount());
  if (nav.selected >= count) nav.selected = 0;

  rowLabels.clear();
  rowItems.clear();
  rowLabels.reserve(count);
  rowItems.reserve(count);
  for (int index = 0; index < count; ++index) {
    rowLabels.push_back(optionLabel(static_cast<uint8_t>(index)));
  }

  const uint8_t activeIndex = setting.getEnumSelectedIndex();
  for (int index = 0; index < count; ++index) {
    fui::ListItem item;
    item.label = rowLabels[index].c_str();
    if (index == static_cast<int>(activeIndex)) item.value = tr(STR_SELECTED);
    item.actionValue = static_cast<int16_t>(index);
    rowItems.push_back(item);
  }
}

const char* EnumSelectionActivity::headerTitle() const { return I18N.get(setting.nameId); }

void EnumSelectionActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  setting.setEnumSelectedIndex(static_cast<uint8_t>(index));
  finish();
}

void EnumSelectionActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);
  if (note != StrId::STR_NONE_OPT) {
    fui::TextStyle style = screen.theme().smallText;
    style.maxLines = 6;
    const int16_t pad = screen.theme().headerSidePadding;
    const auto width = static_cast<int16_t>(screen.contentRect().width - 2 * pad);
    const fui::Rect band = screen.takeTop(fui::measureWrappedText(screen.target(), I18N.get(note), style, width).height,
                                          static_cast<int16_t>(UITheme::getInstance().getMetrics().verticalSpacing));
    screen.target().text(band.inset(fui::Insets{0, pad, 0, pad}), I18N.get(note), style);
  }
  auto props = listProps(screen);
  props.items = rowItems.data();
  props.count = static_cast<uint16_t>(rowItems.size());
  addList(screen, props);
}
