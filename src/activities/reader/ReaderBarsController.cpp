#include "ReaderBarsController.h"

#include <Epub/LineSpacing.h>
#include <Epub/TextSpacing.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "MappedInputManager.h"
#include "PageLineCover.h"
#include "ReaderLayoutControls.h"
#include "ReadingProfileChoice.h"
#include "SdCardFontGlobals.h"
#include "SerialTestApi.h"
#include "activities/ListTabBar.h"
#include "activities/RenderLock.h"
#include "components/UIThemeTokens.h"
#include "util/SerialCommandGrammar.h"

namespace fui = freeink::ui;
using namespace ReaderBarsLayout;
using ReaderLayout::Control;

namespace {

// The labels as the settings store the values: TEXT_DARKNESS and PARAGRAPH_ALIGNMENT, in their stored order.
constexpr StrId kDarknessLabels[] = {StrId::STR_NORMAL, StrId::STR_DARK, StrId::STR_EXTRA_DARK, StrId::STR_MAX_DARK,
                                     StrId::STR_LIGHT};
static_assert(sizeof(kDarknessLabels) / sizeof(kDarknessLabels[0]) == CrossPointSettings::TEXT_DARKNESS_COUNT);
constexpr StrId kAlignmentLabels[] = {StrId::STR_JUSTIFY, StrId::STR_ALIGN_LEFT, StrId::STR_CENTER,
                                      StrId::STR_ALIGN_RIGHT, StrId::STR_BOOK_S_STYLE};
static_assert(sizeof(kAlignmentLabels) / sizeof(kAlignmentLabels[0]) == CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT);
// The controls' labels, in ReaderLayout::Control order.
constexpr StrId kControlLabels[] = {
    StrId::STR_LAYOUT_SIZE,   StrId::STR_LAYOUT_LINES,   StrId::STR_LAYOUT_MARGIN,    StrId::STR_LAYOUT_DARKNESS,
    StrId::STR_LAYOUT_WEIGHT, StrId::STR_LAYOUT_WORDS,   StrId::STR_LAYOUT_LETTERS,   StrId::STR_LAYOUT_PARAGRAPH_GAP,
    StrId::STR_LAYOUT_ALIGN,  StrId::STR_LAYOUT_HYPHENS, StrId::STR_LAYOUT_BOOK_STYLE};
static_assert(sizeof(kControlLabels) / sizeof(kControlLabels[0]) == ReaderLayout::kControlCount);

const char* text(const StrId id) { return I18n::getInstance().get(id); }
const char* onOff(const bool on) { return text(on ? StrId::STR_ON : StrId::STR_OFF); }

}  // namespace

ReaderBarsController::ReaderBarsController(GfxRenderer& renderer, Info info, const OfferedProfile& offered)
    : UiAppHost(renderer), renderer(renderer), info(std::move(info)), offered(offered) {}

void ReaderBarsController::begin(const bool touch, const bool fontWaits, const BookReaderOverrides& own) {
  starred = info.starred;
  autoRotate = info.autoRotate;
  formatAutoRotateLabel();
  layout.open(info.scope, info.scope == LayoutScope::AllBooks ? info.globalValues : info.bookValues,
              info.bookValues.font, fontWaits, own);
  // Keys show their cursor from the start where they are the only way in; a touch board waits for a key.
  focus = touch ? Focus::None : Focus::Tabs;
  unfoldHint = touch ? StrId::STR_LAYOUT_UNFOLD_TAP : StrId::STR_LAYOUT_UNFOLD_KEYS;

  resetUi();
  // What the bars are drawn in (Screen::contentRect): the screen less what a board's case covers of its edges.
  area = uiTarget.deviceContext().safeRect();
  metrics = ReaderBarsLayout::metricsFor(uiTarget, uiThemeTokens(uiTarget), ListTabBar::HEIGHT, touch, area.width,
                                         area.height);
  fontLabel = fontOptionLabel(layout.change.values.font);
  // Three actions, one handler: FreeInkApp keeps 8 a screen and drops any past that without a sign.
  app.on(ACTION_BAR, &ReaderBarsController::onAction, this);
  app.on(ACTION_TAB, &ReaderBarsController::onAction, this);
  app.on(ReaderLayoutSheet::ACTION_SHEET, &ReaderBarsController::onAction, this);
  app.setScreen(&ReaderBarsController::barsScreen, this);
}

void ReaderBarsController::appendDebugState(std::string& out) const {
  static constexpr const char* kFocus[] = {"none",   "exit",  "star", "tabs", "prev", "goto", "next",
                                           "layout", "title", "pull", "push", "list", "light"};
  static constexpr const char* kTab[] = {"navigation", "progress", "text", "layout", "orientation", "more"};
  static_assert(std::size(kTab) == kTabCount);
  static constexpr const char* kPanel[] = {"none", "progress", "text", "layout", "navigation", "orientation"};
  SerialCommandGrammar::appendField(out, "focus", kFocus[static_cast<uint8_t>(focus)]);
  SerialCommandGrammar::appendField(out, "tab", kTab[static_cast<uint8_t>(focusedTab)]);
  SerialCommandGrammar::appendField(out, "panel", kPanel[static_cast<uint8_t>(panel)]);
  if (focus == Focus::List) SerialCommandGrammar::appendField(out, "row", static_cast<long>(listFocus));
  SerialCommandGrammar::appendField(out, "starred", starred ? 1L : 0L);
  if (info.hasAutoRotate) SerialCommandGrammar::appendField(out, "autorotate", autoRotate ? 1L : 0L);
#if SERIAL_TEST_API
  // The Layout sheet's values: what a device test checks a press against. Release builds keep the short reply.
  if (!isSheet(panel)) return;
  if (foldedRow != ReaderLayoutSheet::kAllRows) {
    SerialCommandGrammar::appendField(out, "folded", static_cast<long>(foldedRow));
  }
  SerialCommandGrammar::appendField(out, "target", static_cast<long>(layoutFocus));
  static constexpr const char* kScope[] = {"book", "all", "profile"};
  SerialCommandGrammar::appendField(out, "own", layout.change.scope == LayoutScope::ThisBook ? 1L : 0L);
  SerialCommandGrammar::appendField(out, "scope", kScope[static_cast<uint8_t>(layout.change.scope)]);
  const ReaderLayoutValues& values = layout.change.values;
  SerialCommandGrammar::appendField(out, "size", static_cast<long>(values.fontSize));
  SerialCommandGrammar::appendField(out, "lines", static_cast<long>(values.lineSpacing));
  SerialCommandGrammar::appendField(out, "margin", static_cast<long>(values.marginHorizontal));
  SerialCommandGrammar::appendField(out, "darkness", static_cast<long>(values.textDarkness));
  SerialCommandGrammar::appendField(out, "weight", static_cast<long>(values.fontWeight));
  SerialCommandGrammar::appendField(out, "words", static_cast<long>(values.wordSpacing));
  SerialCommandGrammar::appendField(out, "letters", static_cast<long>(values.letterSpacing));
  SerialCommandGrammar::appendField(out, "paragraphs", values.extraParagraphSpacing ? 1L : 0L);
  SerialCommandGrammar::appendField(out, "align", static_cast<long>(values.paragraphAlignment));
  SerialCommandGrammar::appendField(out, "hyphens", values.hyphenation ? 1L : 0L);
  SerialCommandGrammar::appendField(out, "bookstyle", values.embeddedStyle ? 1L : 0L);
#endif
}

void ReaderBarsController::end() { closeRouting(); }

ReaderBarsLayout::Model ReaderBarsController::model() const {
  ReaderBarsLayout::Model model;
  model.title = info.title.c_str();
  model.starred = starred;
  model.showLight = info.hasLight;
  model.panel = panel;
  model.foldedRow = foldedRow;
  model.foldAbove = foldAbove;
  model.foldBelow = foldBelow;
  model.unfoldHint = text(unfoldHint);
  model.focus = focus;
  model.focusedTab = focusedTab;
  model.bookLabel = tr(STR_BOOK);
  model.bookValue = info.bookValue.c_str();
  model.chapterLabel = tr(STR_CHAPTER);
  model.chapterValue = info.chapterValue.empty() ? nullptr : info.chapterValue.c_str();
  model.timeLabel = tr(STR_READING_STATS_TOTAL_TIME);
  model.timeValue = info.timeValue.empty() ? nullptr : info.timeValue.c_str();
  model.goToLabel = tr(STR_GO_TO_PERCENT);
  if (info.hasSync) {
    model.syncPullLabel = tr(STR_SYNC_PULL);
    model.syncPushLabel = tr(STR_SYNC_PUSH);
  }
  model.listFocus = listFocus;
  fillList(model, panel);
  return model;
}

void ReaderBarsController::fillList(ReaderBarsLayout::Model& model, const Panel which) const {
  uint8_t count = 0;
  const auto add = [&](const StrId label, const Button button, const bool marked) {
    if (count < kMaxListRows) model.list[count++] = {text(label), button, marked};
  };
  switch (which) {
    case Panel::Navigation:
      add(StrId::STR_SELECT_CHAPTER, Button::Chapters, false);
      add(StrId::STR_STARRED_PAGES, Button::StarredPages, false);
      if (info.hasPrintedPages) add(StrId::STR_GO_TO_PRINTED_PAGE, Button::PrintedPage, false);
      add(StrId::STR_SEARCH, Button::Search, false);
      add(StrId::STR_GO_HOME_BUTTON, Button::GoHome, false);
      break;
    case Panel::Orientation: {
      // CrossPointSettings::ORIENTATION's order, which Button follows from Portrait.
      constexpr StrId kNames[] = {StrId::STR_PORTRAIT, StrId::STR_LANDSCAPE_CW, StrId::STR_INVERTED,
                                  StrId::STR_LANDSCAPE_CCW};
      static_assert(sizeof(kNames) / sizeof(kNames[0]) == CrossPointSettings::ORIENTATION_COUNT);
      for (uint8_t o = 0; o < CrossPointSettings::ORIENTATION_COUNT; ++o) {
        add(kNames[o], static_cast<Button>(static_cast<uint8_t>(Button::Portrait) + o), o == info.orientation);
      }
      if (info.hasAutoRotate && count < kMaxListRows)
        model.list[count++] = {autoRotateLabel.c_str(), Button::AutoRotate, false};
      break;
    }
    case Panel::None:
    case Panel::Progress:
    case Panel::Text:
    case Panel::Layout:
      break;
  }
  model.listCount = count;
}

ReaderLayoutSheet::Model ReaderBarsController::sheetModel() {
  ReaderLayoutSheet::Model sheet;
  // A font that waits for the bars to close is marked, as an unsaved change is: the page keeps the one it has until
  // then.
  const char* fontName = text(StrId::STR_LAYOUT_FONT);
  if (layout.fontOwed()) {
    fontCellLabel = std::string(fontName) + " *";
    fontName = fontCellLabel.c_str();
  }
  sheet.font = {fontName, fontLabel.c_str()};
  sheet.scope = {text(StrId::STR_LAYOUT_SCOPE), scopeName()};
  sheet.focus = focus == Focus::Layout ? layoutFocus : int16_t{-1};
  for (uint8_t c = 0; c < ReaderLayout::kControlCount; ++c) {
    sheet.controls[c] = {text(kControlLabels[c]), cellValue(static_cast<Control>(c))};
  }
  return sheet;
}

const char* ReaderBarsController::scopeName() const {
  switch (layout.change.scope) {
    case LayoutScope::ThisBook:
      return text(StrId::STR_LAYOUT_SCOPE_BOOK);
    case LayoutScope::AllBooks:
      return text(StrId::STR_LAYOUT_SCOPE_ALL);
    case LayoutScope::Profile:
      break;
  }
  return info.profileName.c_str();
}

// A control's value as its cell shows it. Numbers go into cellValues, kept for the pass that draws them.
const char* ReaderBarsController::cellValue(const Control control) {
  const ReaderLayoutValues& values = layout.change.values;
  char* number = cellValues[static_cast<uint8_t>(control)];
  switch (control) {
    case Control::Size:
      snprintf(number, sizeof(cellValues[0]), "%u", static_cast<unsigned>(info.sizes.snap(values.fontSize)));
      return number;
    case Control::Line: {
      const char* percent = lineSpacingStepLabel(values.lineSpacing);
      return percent ? percent : text(StrId::STR_BOOK_S_STYLE);
    }
    case Control::Margin:
      snprintf(number, sizeof(cellValues[0]), "%u", static_cast<unsigned>(values.marginHorizontal));
      return number;
    case Control::Darkness:
      return text(
          kDarknessLabels[values.textDarkness < CrossPointSettings::TEXT_DARKNESS_COUNT ? values.textDarkness : 0]);
    case Control::Weight: {
      if (!info.sizes.outlines) return text(StrId::STR_LAYOUT_WEIGHT_NONE);
      const char* step = fontWeightStepLabel(values.fontWeight);
      return step ? step : text(StrId::STR_NORMAL);
    }
    case Control::Word: {
      const char* percent = wordSpacingLabel(values.wordSpacing);
      return percent ? percent : wordSpacingLabel(kDefaultWordSpacingStep);
    }
    case Control::Letter: {
      // Its number alone: with the unit, "-0.10 em" ran up to the Murphy's [-] and read as one with it.
      const char* ems = letterSpacingLabel(values.letterSpacing);
      if (!ems) ems = letterSpacingLabel(kDefaultLetterSpacingStep);
      snprintf(number, sizeof(cellValues[0]), "%.*s", static_cast<int>(strcspn(ems, " ")), ems);
      return number;
    }
    case Control::Paragraph:
      return onOff(values.extraParagraphSpacing);
    case Control::Align:
      return text(kAlignmentLabels[values.paragraphAlignment < CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT
                                       ? values.paragraphAlignment
                                       : 0]);
    case Control::Hyphenation:
      return onOff(values.hyphenation);
    case Control::BookStyle:
      return onOff(values.embeddedStyle);
    case Control::Count:
      break;
  }
  return "";
}

void ReaderBarsController::barsScreen(UiScreen& screen, void* user) {
  static_cast<ReaderBarsController*>(user)->buildBars(screen);
}

void ReaderBarsController::buildBars(UiScreen& screen) {
  // An icon a tab, as KOReader's: labels did not fit across the Murphy's 240 px, nor most of the translations.
  const freeink::Icon* icons[kTabCount] = {&icon_navigation_32, &icon_progress_32,    &icon_text_32,
                                           &icon_layout_32,     &icon_orientation_32, &icon_more_32};
  for (uint8_t i = 0; i < kTabCount; ++i) {
    tabs[i].label = nullptr;
    tabs[i].icon = fui::bitmapFromIcon(*icons[i]);
    tabs[i].value = static_cast<int16_t>(i);
    // The open panel's tab, or the one under the keys' cursor.
    const auto tab = static_cast<Tab>(i);
    tabs[i].selected = (panel != Panel::None && panelOf(tab) == panel) || (focus == Focus::Tabs && tab == focusedTab);
  }
  const fui::TabBarProps props = ListTabBar::props(screen, tabs, kTabCount, ACTION_TAB, focus == Focus::Tabs);
  const ReaderLayoutSheet::Model sheet = sheetModel();
  ReaderBarsLayout::Model bars = model();
  bars.layout = &sheet;
  ReaderBarsLayout::build(screen, bars, metrics, props);
}

bool ReaderBarsController::takePageOwed() { return std::exchange(pageOwed_, false); }

void ReaderBarsController::fitToPage(const Page& page, const int fontId, const int pageY) {
  const ReaderBarsLayout::Model now = model();
  if (!ReaderBarsLayout::folded(now)) return;
  const fui::Rect band = ReaderBarsLayout::foldRect(area, now, metrics);
  const PageLineCover cover = PageLineCover::of(page, renderer, fontId, pageY, band.y, band.bottom());
  foldAbove = static_cast<int16_t>(band.y - cover.top);
  foldBelow = static_cast<int16_t>(cover.bottom - band.bottom());
}

void ReaderBarsController::draw() { renderUi(); }

void ReaderBarsController::close(const ReaderBarsResult::Action action) {
  ReaderBarsResult closing;
  closing.action = action;
  closing.starToggled = starToggled;
  closing.autoRotateToggled = autoRotateToggled;
  // The reader applied every change as it was made: nothing is left to apply but a font that waited.
  closing.layoutChanged = layout.owedAtClose();
  closing.layout = layout.change;
  result_ = closing;
  closed_ = true;
}

void ReaderBarsController::toggleStar() {
  {
    RenderLock lock;
    starred = !starred;
    starToggled = !starToggled;
  }
  redraw_ = true;
}

void ReaderBarsController::toggleAutoRotate() {
  {
    RenderLock lock;
    autoRotate = !autoRotate;
    autoRotateToggled = !autoRotateToggled;
    formatAutoRotateLabel();
  }
  redraw_ = true;
}

void ReaderBarsController::formatAutoRotateLabel() {
  autoRotateLabel = std::string(text(StrId::STR_AUTO_ROTATE)) + ": " + onOff(autoRotate);
}

void ReaderBarsController::openTab(const Tab tab) {
  switch (tab) {
    case Tab::More:
      close(ReaderBarsResult::Action::More);
      return;
    case Tab::Navigation:
    case Tab::Progress:
    case Tab::Text:
    case Tab::Layout:
    case Tab::Orientation: {
      const Panel wanted = panelOf(tab);
      // A panel closing would have to bring back the page it covered: its own tab again closes the bars, and the reader
      // draws the page afresh.
      if (panel == wanted) {
        close(ReaderBarsResult::Action::None);
        return;
      }
      // A screen too short for the panel even without the top bar has the chapter list or the reader menu instead.
      if (!fits(wanted)) {
        close(wanted == Panel::Navigation ? ReaderBarsResult::Action::Contents : ReaderBarsResult::Action::More);
        return;
      }
      {
        RenderLock lock;
        const ReaderBarsLayout::Model before = model();
        panel = wanted;
        layoutFocus = 0;
        // On the current orientation, or the list's first row.
        listFocus = wanted == Panel::Orientation ? info.orientation : uint8_t{0};
        if (focus != Focus::None) {
          focus = wanted == Panel::Progress ? Focus::GoTo : isSheet(wanted) ? Focus::Layout : Focus::List;
        }
        // Another panel's tab switches to it (#1123). One that leaves part of the old panel showing (Text to
        // Progress) has the reader draw the page again under the new bars, in the same refresh.
        if (!ReaderBarsLayout::covers(model(), before, metrics, area.height)) pageOwed_ = true;
      }
      redraw_ = true;
      return;
    }
    case Tab::Count:
      return;
  }
}

bool ReaderBarsController::fits(const Panel wanted) const {
  // As the panel would lie, without opening it.
  ReaderBarsLayout::Model probe = model();
  probe.panel = wanted;
  fillList(probe, wanted);
  return ReaderBarsLayout::panelFits(probe, metrics, area.height);
}

void ReaderBarsController::pressControl(const Control control, const int delta) {
  {
    RenderLock lock;
    if (!layout.press(control, delta, info.sizes)) return;  // a stepper at its end
  }
  redraw_ = true;
  layoutChanged_ = true;
}

ReaderBarsController::Event ReaderBarsController::enterNextScope() {
  const ReaderLayoutValues before = liveLayoutChange().values;
  ReaderLayout::TabState next = layout;
  next.enterNextScope(info.hasProfile, info.globalValues, info.profileValues);
  showLayout(next);
  redraw_ = true;
  layoutChanged_ = true;
  if (ReaderLayout::laysOutDifferently(before, liveLayoutChange().values)) fold(ReaderLayoutSheet::kScopeValue);
  return takeEvent();
}

void ReaderBarsController::onAction(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<ReaderBarsController*>(user);
  switch (event.action) {
    case ACTION_BAR:
      self->pressButton(static_cast<Button>(event.value));
      return;
    case ACTION_TAB:
      if (event.value >= 0 && event.value < kTabCount) self->openTab(static_cast<Tab>(event.value));
      return;
    case ReaderLayoutSheet::ACTION_SHEET:
      self->pressSheet(event.value);
      return;
    default:
      return;
  }
}

void ReaderBarsController::pressButton(const Button button) {
  switch (button) {
    case Button::Exit:
      close(ReaderBarsResult::Action::Exit);
      return;
    case Button::Star:
      toggleStar();
      return;
    case Button::Light:
      close(ReaderBarsResult::Action::Light);
      return;
    case Button::PrevChapter:
      close(ReaderBarsResult::Action::PrevChapter);
      return;
    case Button::GoTo:
      close(ReaderBarsResult::Action::GoToPercent);
      return;
    case Button::NextChapter:
      close(ReaderBarsResult::Action::NextChapter);
      return;
    case Button::Info:
      close(ReaderBarsResult::Action::BookInfo);
      return;
    case Button::SyncPull:
      close(ReaderBarsResult::Action::SyncPull);
      return;
    case Button::SyncPush:
      close(ReaderBarsResult::Action::SyncPush);
      return;
    case Button::Chapters:
      close(ReaderBarsResult::Action::Contents);
      return;
    case Button::StarredPages:
      close(ReaderBarsResult::Action::StarredPages);
      return;
    case Button::PrintedPage:
      close(ReaderBarsResult::Action::PrintedPage);
      return;
    case Button::Search:
      close(ReaderBarsResult::Action::Search);
      return;
    case Button::GoHome:
      close(ReaderBarsResult::Action::Exit);
      return;
    case Button::Portrait:
    case Button::LandscapeCw:
    case Button::Inverted:
    case Button::LandscapeCcw:
      close(ReaderBarsResult::Action::Orientation);
      result_.orientation = static_cast<uint8_t>(static_cast<uint8_t>(button) - static_cast<uint8_t>(Button::Portrait));
      return;
    case Button::AutoRotate:
      toggleAutoRotate();
      return;
  }
}

void ReaderBarsController::pressSheet(const int16_t value) {
  if (value == ReaderLayoutSheet::kScopeValue) {
    scopePressed_ = true;  // the reader goes on with enterNextScope()
    return;
  }
  const ReaderLayoutValues before = liveLayoutChange().values;
  if (value == ReaderLayoutSheet::kFontValue) {
    nextFont();
  } else {
    const int16_t control = static_cast<int16_t>(value & ~ReaderLayoutSheet::kUpFlag);
    if (control < 0 || control >= ReaderLayout::kControlCount) return;
    pressControl(static_cast<Control>(control), (value & ReaderLayoutSheet::kUpFlag) != 0 ? +1 : -1);
  }
  // Not for the darkness, which the page under the bars does not show, nor for a font that waits for them to close.
  if (ReaderLayout::laysOutDifferently(before, liveLayoutChange().values)) fold(value);
}

void ReaderBarsController::fold(const int16_t value) {
  ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
  const uint8_t count = layoutTargets(all);
  const int16_t pressed = ReaderLayoutSheet::targetOf(all, count, value);
  if (pressed < 0) return;
  RenderLock lock;
  // Nothing but the row is left for the cursor. Where none is on show, the first key shows it there.
  layoutFocus = pressed;
  if (focus != Focus::None) focus = Focus::Layout;
  // Folded to another row, it was pressed on the frame before, which is still up.
  if (foldedRow == static_cast<int8_t>(all[pressed].row)) return;
  foldedRow = static_cast<int8_t>(all[pressed].row);
  foldAbove = foldBelow = 0;
  pageOwed_ = true;
  redraw_ = true;
}

bool ReaderBarsController::unfold() {
  if (foldedRow == ReaderLayoutSheet::kAllRows) return false;
  RenderLock lock;
  foldedRow = ReaderLayoutSheet::kAllRows;
  redraw_ = true;
  return true;
}

std::string ReaderBarsController::fontOptionLabel(const uint16_t font) {
  return font == 0 ? std::string(tr(STR_BOOK_FONTS)) : fontFamilyOptionLabel(static_cast<uint16_t>(font - 1));
}

// The next font round the list, the book's own first: few enough to go round rather than open a list for. The size
// steps through what the new family offers.
void ReaderBarsController::nextFont() {
  const int options = 1 + fontFamilyOptionCount();
  ReaderLayout::TabState next = layout;
  // A font that waits for the bars to close changes only the cell.
  if (next.pressFont(static_cast<uint16_t>((layout.change.values.font + 1) % options))) layoutChanged_ = true;
  showLayout(next);
  redraw_ = true;
}

void ReaderBarsController::showLayout(const ReaderLayout::TabState& next) {
  const uint16_t font = next.change.values.font;
  // The books' own fonts can have another font behind them in another scope. resync() brings its sizes, but not while
  // the font waits.
  const bool otherBase = next.fontOwed() && next.change.scope != layout.change.scope;
  if (font == layout.change.values.font && !otherBase) {
    RenderLock lock;
    layout = next;
    return;
  }
  const std::string cardFont =
      font == 0 ? baseCardFont(next.change.scope, offered) : fontFamilyOptionSdName(static_cast<uint16_t>(font - 1));
  const ReaderSizeList sizes = sdFontSystem.sizeListOfChoice(cardFont.c_str());
  std::string label = fontOptionLabel(font);
  RenderLock lock;
  layout = next;
  info.sizes = sizes;
  fontLabel = std::move(label);
}

uint8_t ReaderBarsController::layoutTargets(ReaderLayoutSheet::Target (&out)[ReaderLayoutSheet::kMaxTargets]) const {
  return ReaderLayoutSheet::targets(ReaderBarsLayout::sheetRect(area, model(), metrics), metrics.sheet, partOf(panel),
                                    out);
}

void ReaderBarsController::activateFocus() {
  switch (focus) {
    case Focus::None:
      return;
    case Focus::Exit:
      pressButton(Button::Exit);
      return;
    case Focus::Title:
      pressButton(Button::Info);
      return;
    case Focus::Star:
      pressButton(Button::Star);
      return;
    case Focus::Light:
      pressButton(Button::Light);
      return;
    case Focus::Tabs:
      openTab(focusedTab);
      return;
    case Focus::PrevChapter:
      pressButton(Button::PrevChapter);
      return;
    case Focus::GoTo:
      pressButton(Button::GoTo);
      return;
    case Focus::NextChapter:
      pressButton(Button::NextChapter);
      return;
    case Focus::SyncPull:
      pressButton(Button::SyncPull);
      return;
    case Focus::SyncPush:
      pressButton(Button::SyncPush);
      return;
    case Focus::List: {
      const ReaderBarsLayout::Model current = model();
      if (listFocus < current.listCount) pressButton(current.list[listFocus].button);
      return;
    }
    case Focus::Layout: {
      ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
      const uint8_t count = layoutTargets(all);
      if (layoutFocus >= 0 && layoutFocus < count) pressSheet(all[layoutFocus].value);
      return;
    }
  }
}

// Left/Right: along the row the cursor is on, round its ends.
void ReaderBarsController::moveAlongRow(const int step) {
  ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
  const uint8_t count = focus == Focus::Layout ? layoutTargets(all) : 0;
  const ReaderBarsLayout::Model now = model();
  const uint8_t columns = ReaderBarsLayout::listColumns(now, metrics, area.height);
  RenderLock lock;
  switch (focus) {
    case Focus::None:
      focus = ReaderBarsLayout::folded(now) ? Focus::Layout : Focus::Tabs;
      return;
    case Focus::Tabs:
      focusedTab = static_cast<Tab>(ReaderLayoutSheet::alongRow(static_cast<int>(focusedTab), kTabCount, step));
      return;
    case Focus::Layout:
      if (step != 0) layoutFocus = ReaderLayoutSheet::targetAlong(all, count, layoutFocus, step);
      return;
    case Focus::List:
      listFocus = ReaderBarsLayout::listAlong(listFocus, now.listCount, columns, step);
      return;
    case Focus::Exit:
    case Focus::Title:
    case Focus::Light:
    case Focus::Star:
    case Focus::PrevChapter:
    case Focus::GoTo:
    case Focus::NextChapter:
    case Focus::SyncPull:
    case Focus::SyncPush:
      focus = ReaderBarsLayout::focusAlong(focus, info.hasLight, step);
      return;
  }
}

// Up/Down: between the rows as they lie on screen, the top bar, the open panel's rows, and the tabs. The Progress
// buttons are entered on Go to %, the top bar on the star, the Layout sheet on its nearest target.
void ReaderBarsController::moveBetweenRows(const int step) {
  ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
  const uint8_t count = isSheet(panel) ? layoutTargets(all) : 0;
  const ReaderBarsLayout::Model now = model();
  const bool topBar = ReaderBarsLayout::topRect(area, now, metrics).height > 0;
  const bool syncRow = ReaderBarsLayout::showsSyncRow(now, metrics, area.height);
  const uint8_t columns = ReaderBarsLayout::listColumns(now, metrics, area.height);
  const bool listed = panel == Panel::Navigation || panel == Panel::Orientation;
  RenderLock lock;
  if (focus == Focus::None || step == 0) {
    if (focus == Focus::None) focus = Focus::Tabs;
    return;
  }
  const auto enterTop = [&] {
    if (topBar) focus = Focus::Star;
  };
  const auto enterPanelFromBelow = [&] {
    if (panel == Panel::Progress) {
      focus = syncRow ? Focus::SyncPull : Focus::GoTo;
    } else if (listed && now.listCount > 0) {
      // The last row's first entry.
      focus = Focus::List;
      listFocus = static_cast<uint8_t>((ReaderBarsLayout::listRows(now.listCount, columns) - 1) * columns);
    } else if (isSheet(panel) && count > 0) {
      // The last row's target nearest the middle.
      int16_t best = static_cast<int16_t>(count - 1);
      for (int16_t i = 0; i < count; ++i) {
        if (all[i].row == all[count - 1].row && std::abs(all[i].centre - 500) < std::abs(all[best].centre - 500)) {
          best = i;
        }
      }
      focus = Focus::Layout;
      layoutFocus = best;
    } else {
      enterTop();
    }
  };
  switch (focus) {
    case Focus::None:
      return;
    case Focus::Exit:
    case Focus::Title:
    case Focus::Light:
    case Focus::Star:
      if (step < 0) return;
      if (panel == Panel::Progress) {
        focus = Focus::GoTo;
      } else if (isSheet(panel)) {
        focus = Focus::Layout;
        layoutFocus = 0;
      } else if (listed && now.listCount > 0) {
        focus = Focus::List;
        listFocus = 0;
      } else {
        focus = Focus::Tabs;
      }
      return;
    case Focus::PrevChapter:
    case Focus::GoTo:
    case Focus::NextChapter:
      if (step < 0) {
        enterTop();
      } else if (syncRow) {
        focus = focus == Focus::NextChapter ? Focus::SyncPush : Focus::SyncPull;
      } else {
        focus = Focus::Tabs;
      }
      return;
    case Focus::SyncPull:
    case Focus::SyncPush:
      if (step < 0) {
        focus = focus == Focus::SyncPush ? Focus::NextChapter : Focus::PrevChapter;
      } else {
        focus = Focus::Tabs;
      }
      return;
    case Focus::List: {
      const int next = listFocus + step * columns;
      if (next >= 0 && next < now.listCount) {
        listFocus = static_cast<uint8_t>(next);
      } else if (step < 0) {
        enterTop();
      } else {
        focus = Focus::Tabs;
      }
      return;
    }
    case Focus::Tabs:
      if (step < 0) enterPanelFromBelow();
      return;
    case Focus::Layout: {
      const int16_t next = ReaderLayoutSheet::targetAcross(all, count, layoutFocus, step);
      if (next >= 0) {
        layoutFocus = next;
      } else if (step < 0) {
        enterTop();
      } else {
        focus = Focus::Tabs;
      }
      return;
    }
  }
}

void ReaderBarsController::handleInput(MappedInputManager& mappedInput) {
  const auto touch = routeTouch(mappedInput);
  if (touch.routed) {
    if (app.invalidated()) redraw_ = true;
    // A handled event may have closed the bars already.
    if (touch) return;
  }
  // A tap on the page between the bars puts the reader back, or the whole of the bars where they are folded; one on a
  // bar but off its controls does nothing.
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    bool onBars = false;
    {
      RenderLock lock;
      onBars = ReaderBarsLayout::onBars(area, model(), metrics, x, y);
    }
    if (!onBars) {
      if (!unfold()) close(ReaderBarsResult::Action::None);
      return;
    }
  }
  if (mappedInput.wasHomeGesture() || mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    close(ReaderBarsResult::Action::None);
    return;
  }

  // The first key on a touch board only shows the cursor.
  const bool cursorHidden = focus == Focus::None;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (cursorHidden) {
      moveAlongRow(0);
      redraw_ = true;
      return;
    }
    activateFocus();
    return;
  }
  int along = 0;
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) along = -1;
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) along = 1;
  if (along != 0) {
    moveAlongRow(cursorHidden ? 0 : along);
    redraw_ = true;
    return;
  }
  int between = 0;
  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) between = -1;
  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) between = 1;
  if (between != 0) {
    if (cursorHidden) moveAlongRow(0);
    unfold();  // with the row above or below, which the cursor goes to
    if (!cursorHidden) moveBetweenRows(between);
    redraw_ = true;
  }
}

ReaderBarsController::Event ReaderBarsController::loop(MappedInputManager& mappedInput) {
  handleInput(mappedInput);
  if (closed_) return Event::Closed;
  if (std::exchange(scopePressed_, false)) return Event::ScopePressed;
  return takeEvent();
}

ReaderBarsController::Event ReaderBarsController::takeEvent() {
  const Event event = layoutChanged_ ? Event::LayoutChanged : redraw_ ? Event::Redraw : Event::None;
  layoutChanged_ = false;
  redraw_ = false;
  return event;
}

void ReaderBarsController::resync(const uint16_t bookFont, const ReaderSizeList& sizes,
                                  const ReaderLayoutValues& global, const ReaderLayoutValues& profile,
                                  const bool stored) {
  ReaderLayout::TabState next = layout;
  next.applied(bookFont);
  if (!stored) next.refused(profile);
  showLayout(next);
  RenderLock lock;
  info.globalValues = global;
  info.profileValues = profile;
  // A font that waits keeps the sizes it offers: the Size cell steps along them.
  if (!layout.fontOwed()) info.sizes = sizes;
}
