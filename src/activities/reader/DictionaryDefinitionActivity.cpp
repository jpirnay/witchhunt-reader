#include "DictionaryDefinitionActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

#include "ButtonEventManager.h"
#include "CrossPointSettings.h"
#include "activities/ActivityResult.h"
#include "components/TapZones.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/DefinitionFont.h"
#include "util/SerialCommandGrammar.h"

namespace {

// Body text left/right inset, matching the reader's default feel.
constexpr int SIDE_PADDING = 20;

// Styled-path ceiling: the laid-out Pages keep the whole definition resident
// (TextBlock arenas are roughly the text plus ~7 bytes per word, plus per-line
// objects), so they roughly double the string's footprint while this activity is
// stacked over the reader and the word-select overlay. Bigger definitions take
// the span-based plain-text path, which holds no per-page copies.
constexpr size_t MAX_STYLED_HTML_BYTES = 16 * 1024;

// How long a message (no deeper definitions) stands over the definition; the word-select overlay's popups last as long.
constexpr unsigned long MESSAGE_DURATION_MS = 1500;

}  // namespace

bool DictionaryDefinitionActivity::layOutBody(GfxRenderer& renderer, PagedTextBody& body, std::string definition,
                                              const bool html, const int bodyFontId, const int bookFontId,
                                              const LanguageHyphenator* hyphenator) {
  // Normalize StarDict multi-type separators so the wrap loop and the C-string
  // font APIs below both see the whole definition.
  std::replace(definition.begin(), definition.end(), '\0', '\n');
  // For a CJK lookup, or a definition in a script only the reader's font has, the body is measured in the reader's
  // font, and the choice asks it for glyphs too: the caller holds the render lock a TrueType or CFF face needs.
  const int fontId = definition_font::choose(
      definition.c_str(), bodyFontId, bookFontId,
      [&renderer](const int font, const uint32_t cp) { return renderer.hasGlyph(font, cp, EpdFontFamily::REGULAR); });
  if (fontId != bodyFontId)
    LOG_INF("DICT", "Definition drawn in the reader's font: the dictionary font lacks its script");
  const BodyArea area = bodyArea(renderer);
  return body.layOut(renderer, std::move(definition), html, MAX_STYLED_HTML_BYTES, fontId, area.width, area.height,
                     hyphenator);
}

void DictionaryDefinitionActivity::onEnter() {
  Activity::onEnter();
  currentPage = std::clamp(currentPage, 0, std::max(0, body.pageCount() - 1));
  requestUpdate();
}

void DictionaryDefinitionActivity::onExit() {
  Activity::onExit();
  // A definition can pull in a whole SD font's glyphs for a script the book never uses, and
  // those caches would otherwise stay resident behind the reader for the rest of the session.
  // They rebuild on demand, so handing the heap back on the way out costs a reload at worst
  // and buys back tens of KB the reader wants for its next page build.
  // Ported from crosspoint-reader PR #3317 (Uri Tauber <uritaube@gmail.com>). Theirs calls
  // FontCacheManager::releaseSdFontCaches(); ours is named clearCache() and does the same two
  // things -- drop the decompressor cache, then clear every SdCardFont.
  if (auto* fontCache = renderer.getFontCacheManager()) {
    fontCache->clearCache();
  }
}

DictionaryDefinitionActivity::BodyArea DictionaryDefinitionActivity::bodyArea(const GfxRenderer& renderer) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Opened over the reader, so in the book's orientation: measured, like the header in render(),
  // from the content area's top, which the hint strip holds in PortraitInverted.
  const Rect rect = UITheme::getBodyRect(renderer, true, false);
  return {rect.x + SIDE_PADDING, rect.y, rect.width - 2 * SIDE_PADDING, rect.height - metrics.verticalSpacing};
}

void DictionaryDefinitionActivity::close(const DictionaryDefinitionResult::Action action, const int x, const int y) {
  DictionaryDefinitionResult result;
  result.action = action;
  result.page = static_cast<int16_t>(currentPage);
  result.x = static_cast<int16_t>(x);
  result.y = static_cast<int16_t>(y);
  setResult(std::move(result));
  finish();
}

void DictionaryDefinitionActivity::lookUpInDefinition(const int x, const int y) {
  if (layoutFailed) return;
  // The overlay keeps where each definition before this one was left, to come back to it; past the depth it has no
  // room for another, and this one stays open.
  if (depth >= MAX_DEPTH) {
    showMessage(StrId::STR_DICT_HISTORY_FULL);
    return;
  }
  close(DictionaryDefinitionResult::Action::Select, x, y);
}

void DictionaryDefinitionActivity::showMessage(const StrId id) {
  message = id;
  messageTime = millis();
  messageShown = true;
  requestUpdate();
}

void DictionaryDefinitionActivity::loop() {
  if (messageShown && millis() - messageTime >= MESSAGE_DURATION_MS) {
    messageShown = false;
    requestUpdate();
  }

  // Back and Confirm as press events, so a long press is told from a short one: a long Back leaves every definition
  // for the book, as a long Back leaves the library for Home, and a long Confirm switches dictionaries, which a short
  // one did before looking words up here took it. A press the settings give a global action never arrives here.
  using Action = DictionaryDefinitionResult::Action;
  using PressType = ButtonEventManager::PressType;
  ButtonEventManager::ButtonEvent event;
  while (buttonEvents.consumeEvent(event)) {
    if (event.button == MappedInputManager::Button::Back) {
      close(event.type == PressType::Long ? Action::CloseAll : (depth > 1 ? Action::Previous : Action::Close));
      return;
    }
    if (event.button != MappedInputManager::Button::Confirm) continue;
    if (event.type != PressType::Long) {
      lookUpInDefinition();
      return;
    }
    // The switch itself belongs to the overlay, which owns the open Dictionary and knows the word -- this just asks,
    // and closes. Forward only: with two installed that is both directions anyway, and with more it still reaches every
    // one.
    if (canSwitchDictionary()) {
      close(Action::SwitchDictionary);
      return;
    }
  }

  int tapX = 0;
  int tapY = 0;
  const BodyArea area = bodyArea(renderer);
  // A long press on a word looks it up, as on a book page: the overlay selects it and looks it up at once.
  if (mappedInput.hasTouch() && mappedInput.peekScreenLongPress(tapX, tapY) && tapX >= area.x &&
      tapX < area.x + area.width && tapY >= area.y && tapY < area.y + area.height) {
    // The lift that ends the contact would otherwise come back as a tap that turns the page.
    mappedInput.suppressTouchContact();
    lookUpInDefinition(tapX, tapY);
    return;
  }

  // A definition long enough to page turns by tapping the two halves of its text, the way a book
  // page does. Bounded to the body rectangle rather than the reader's full-height zones: this
  // screen draws a hint strip, and full-height zones would claim the taps meant for it.
  //
  // Only while there is somewhere to go, so a one-page entry leaves every tap to the strip.
  if (body.pageCount() > 1 && mappedInput.hasTouch() && mappedInput.wasScreenTapped(tapX, tapY)) {
    switch (TapZones::halfOfBand(tapX, tapY, area.x, area.y, area.width, area.height)) {
      case TapZones::Half::Previous:
        previousPage();
        return;
      case TapZones::Half::Next:
        nextPage();
        return;
      case TapZones::Half::None:
        break;
    }
  }

  // A key set to turn pages turns the definition's the same way, wherever it points (#1007): read here, from the keys
  // the navigator polls, rather than taken as the action (takesButtonAction), which a side key would carry out once
  // more under its other name.
  for (const MappedInputManager::Button button : ButtonNavigator::getNextButtons()) pageWith(button, true);
  for (const MappedInputManager::Button button : ButtonNavigator::getPreviousButtons()) pageWith(button, false);
}

void DictionaryDefinitionActivity::pageWith(const MappedInputManager::Button button, const bool pointsOn) {
  bool on = pointsOn;
  switch (ButtonEventManager::keyShortAction(button)) {
    case CrossPointSettings::BTN_PAGE_FORWARD:
      on = true;
      break;
    case CrossPointSettings::BTN_PAGE_BACK:
      on = false;
      break;
    default:
      break;
  }
  buttonNavigator.onPressAndContinuous({button}, [this, on] {
    if (on) {
      nextPage();
    } else {
      previousPage();
    }
  });
}

void DictionaryDefinitionActivity::nextPage() {
  if (currentPage + 1 < body.pageCount()) {
    currentPage++;
    requestUpdate();
  }
}

void DictionaryDefinitionActivity::previousPage() {
  if (currentPage > 0) {
    currentPage--;
    requestUpdate();
  }
}

// Power set to turn pages turned them in the book but did nothing here: a reader-scoped action
// reaches no screen but the reader, and the raw Power press that falls through instead is one this
// screen has no use for. Taken only from Power -- the front and side buttons page here already, by
// their configured page action where they have one (pageWith), and taking it as well would turn
// twice per press.
//
// Based on crosspoint-reader PR #3361 (Amin Alaee, @aminalaee), reworked to take the configured
// action through the shared dispatch instead of reading the Power setting here.
bool DictionaryDefinitionActivity::takesButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                                     const MappedInputManager::Button button) const {
  using BA = CrossPointSettings::BUTTON_ACTION;
  return button == MappedInputManager::Button::Power && (action == BA::BTN_PAGE_FORWARD || action == BA::BTN_PAGE_BACK);
}

void DictionaryDefinitionActivity::onButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                                  uint8_t /*pagesTurnedAhead*/) {
  using BA = CrossPointSettings::BUTTON_ACTION;
  switch (action) {
    case BA::BTN_PAGE_FORWARD:
      nextPage();
      break;
    case BA::BTN_PAGE_BACK:
      previousPage();
      break;
    default:
      break;
  }
}

void DictionaryDefinitionActivity::drawHeader(GfxRenderer& renderer, const std::string& headword,
                                              const std::string& dictionaryName, const int page, const int pageCount) {
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);

  // Header: matched headword left, page counter right. A CJK lookup has no headword here: its
  // body opens on the headword lines.
  const Rect header = UITheme::getHeaderRect(renderer);
  GUI.drawHeader(renderer, header, headword.empty() ? nullptr : headword.c_str());

  // Right of the header: which dictionary this came from, and which page of it.
  // The name only appears when there is more than one installed -- otherwise it
  // is noise, since it can neither change nor be chosen between.
  char status[64];
  if (!dictionaryName.empty() && pageCount > 1) {
    snprintf(status, sizeof(status), "%s  %d/%d", dictionaryName.c_str(), page + 1, pageCount);
  } else if (!dictionaryName.empty()) {
    snprintf(status, sizeof(status), "%s", dictionaryName.c_str());
  } else if (pageCount > 1) {
    snprintf(status, sizeof(status), "%d/%d", page + 1, pageCount);
  } else {
    status[0] = '\0';
  }
  if (status[0] != '\0') {
    // A long dictionary name would run under the headword; drop leading
    // characters until it fits rather than overprinting.
    const int available = contentRect.width / 2;
    const char* shown = status;
    while (*shown != '\0' && renderer.getTextWidth(UI_10_FONT_ID, shown) > available) shown++;
    const int statusWidth = renderer.getTextWidth(UI_10_FONT_ID, shown);
    renderer.drawText(UI_10_FONT_ID, contentRect.x + contentRect.width - SIDE_PADDING - statusWidth,
                      header.y + header.height / 2, shown);
  }
}

void DictionaryDefinitionActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const int totalPages = body.pageCount();
  drawHeader(renderer, headword, dictionaryName, currentPage, totalPages);

  if (layoutFailed) {
    // No body to page through: the header stays above the message, and Back
    // (or a long Confirm, to try another dictionary) still answers below it.
    GUI.drawPopup(renderer, tr(STR_DICT_LOW_MEMORY), /*overlayDisplayedFrame=*/false, PopupShip::Caller);
  } else {
    // Body: two-pass draw inside a prewarm scope (the same pattern the reader's
    // page render uses) so SD-card font glyphs load from the card in one batch
    // instead of one on-demand read per character on every page turn.
    // The same rectangle the tap-to-page split is resolved against, so what is drawn and what
    // answers a finger cannot drift apart.
    const BodyArea area = bodyArea(renderer);
    auto* fcm = renderer.getFontCacheManager();
    auto scope = fcm->createPrewarmScope();
    body.draw(renderer, currentPage, area.x, area.y);  // scan pass: records codepoints only
    scope.endScanAndPrewarm();
    body.draw(renderer, currentPage, area.x, area.y);
    // I18N.get directly: tr() only accepts literal key names.
    if (messageShown) GUI.drawPopup(renderer, I18N.get(message), /*overlayDisplayedFrame=*/false, PopupShip::Caller);
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), layoutFailed ? "" : tr(STR_LOOKUP),
                                            (currentPage > 0 ? "<" : ""), (currentPage + 1 < totalPages ? ">" : ""));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

#if SERIAL_TEST_API
void DictionaryDefinitionActivity::appendDebugState(std::string& out) const {
  using SerialCommandGrammar::appendField;
  appendField(out, "def_depth", static_cast<long>(depth));
  char page[16];
  snprintf(page, sizeof(page), "%d/%d", currentPage + 1, body.pageCount());
  appendField(out, "def_page", page);
  appendField(out, "headword", headword);
}
#endif  // SERIAL_TEST_API
