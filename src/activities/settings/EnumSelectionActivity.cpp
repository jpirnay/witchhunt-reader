#include "EnumSelectionActivity.h"

#include <I18n.h>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void EnumSelectionActivity::onEnter() {
  // Before the lock: the options of some rows come from the card.
  const int count = setting.getEnumOptionCount();
  const int chosen = setting.getEnumSelectedIndex();

  RenderLock lock(*this);
  optionCount = count;
  chosenRow = chosen;
  UiListActivity::onEnter();
  nav.selected = chosen < count ? chosen : 0;
}

// cppcheck-suppress constParameterCallback ; the signature is fui::ListProps::rowProvider's
void EnumSelectionActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  const auto* self = static_cast<const EnumSelectionActivity*>(ctx);
  self->rowLabel = self->setting.getEnumOptionLabel(index);
  item.label = self->rowLabel.c_str();
  if (index == self->chosenRow) item.value = tr(STR_SELECTED);
  item.actionValue = static_cast<int16_t>(index);
}

const char* EnumSelectionActivity::headerTitle() const { return I18N.get(setting.nameId); }

void EnumSelectionActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  setting.setEnumSelectedIndex(static_cast<uint16_t>(index));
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
  props.rowProvider = &EnumSelectionActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(optionCount);
  addList(screen, props);
}
