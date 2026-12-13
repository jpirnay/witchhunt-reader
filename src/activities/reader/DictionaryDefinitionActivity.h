#pragma once

// Ported from crosspoint-reader (PR #2583 by Uri Tauber, HTML layout #2836 by
// Uri Tauber). Adapted to this device: a pinned font, and dictionary switching.
// Looking up a word inside a definition follows crosspoint-reader PR #4063 (Uri Tauber): its depth of 16, Back to the
// previous definition on its page, a long Back out of them all, and each earlier one read again from the card rather
// than kept.

#include <I18n.h>

#include <cstdint>
#include <string>

#include "activities/Activity.h"
#include "fontIds.h"
#include "util/ButtonNavigator.h"
#include "util/PagedTextBody.h"

// The font a Latin lookup's definition is rendered in -- fixed, and deliberately
// NOT the reader's font.
//
// A definition is the only text in the firmware that needs the phonetic
// alphabet, and the phonetic alphabet is not free: shipping it in all twenty
// Noto Sans faces cost 124 KB of flash. Pinning the viewer to one face means
// only that face has to carry it. Noto Sans also reads well for reference text
// and looks distinct from the book, which is the right signal for an overlay.
//
// The cost is that a reader using Extra Large text still gets a 14pt
// definition.
//
// A lookup that started on CJK text uses the reader's font instead: Noto Sans has
// no Han, kana or Hangul, and the font that drew the page has the characters
// (DictionaryWordSelectActivity::definitionFontId() chooses). So does a definition
// written in a script Noto Sans lacks that the reader's font has, such as Burmese
// under an English headword (definition_font::choose, #1080).
#define DICTIONARY_FONT_ID NOTOSANS_14_FONT_ID

class LanguageHyphenator;

// Paged viewer for one dictionary definition. HTML definitions are laid out
// through the EPUB chapter parser into styled Pages; anything else (plain text,
// or HTML too damaged or too large to lay out) is word-wrapped once and each
// page renders spans of the original string, so no per-line copies are held
// (PagedTextBody, which the footnote sheet shares).
//
// The body is laid out (layOutBody()) and owned by the word-selection overlay that opened this. The overlay keeps it
// to select words in the definition and to show it again after, so the viewer only draws it and reports what was
// pressed: the overlay owns the open Dictionary and the definitions looked up one from another (#1122).
class DictionaryDefinitionActivity final : public Activity {
 public:
  // How deep definitions open one inside another: the one shown and fifteen to go back to.
  static constexpr uint8_t MAX_DEPTH = 16;

  // `body`: laid out by layOutBody() and left alone by its owner while this is open. `layoutFailed`: it could not be
  // (no heap for it), and a message stands in for it.
  // An empty `headword` draws the header with no title: a CJK definition carries its headwords in the body, which may
  // be in a script the UI font cannot draw.
  // `dictionaryName` is shown alongside the page counter and is empty when only one dictionary is installed -- which is
  // also when a long Confirm has nothing to switch to, so the name and the switch appear together or not at all.
  // `depth`: where this definition is in the chain, 1 for one looked up on the book page. Above 1, Back goes to the
  // definition before.
  explicit DictionaryDefinitionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                        const PagedTextBody& body, const bool layoutFailed, std::string headword,
                                        std::string dictionaryName, const int startPage, const uint8_t depth)
      : Activity("DictionaryDefinition", renderer, mappedInput),
        body(body),
        layoutFailed(layoutFailed),
        headword(std::move(headword)),
        dictionaryName(std::move(dictionaryName)),
        currentPage(startPage),
        depth(depth) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool takesButtonAction(CrossPointSettings::BUTTON_ACTION action, MappedInputManager::Button button) const override;
  void onButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead) override;
#if SERIAL_TEST_API
  // " def_depth=<n> def_page=<page>/<pages> headword=<title>"
  void appendDebugState(std::string& out) const override;
#endif

  // Lays `definition` out into `body` for this viewer's box: in `bodyFontId`, or in `bookFontId`, the reader's font,
  // when the definition is in a script only that one has (definition_font::choose). False when the layout found no
  // memory, and nothing is left to draw. Under RenderLock: a TrueType or CFF face is measured only under it.
  static bool layOutBody(GfxRenderer& renderer, PagedTextBody& body, std::string definition, bool html, int bodyFontId,
                         int bookFontId, const LanguageHyphenator* hyphenator);

  // Usable body-text rectangle between the header and the button hints. Carries its origin as
  // well as its size because the tap-to-page split, and the overlay's word boxes while words are
  // selected in a definition, have to land on exactly the rectangle the text was drawn in -- one
  // statement of it, read by all.
  struct BodyArea {
    int x;
    int y;
    int width;
    int height;
  };
  static BodyArea bodyArea(const GfxRenderer& renderer);

  // The header: `headword` on the left (no title when empty), and on the right the dictionary's name and the page
  // counter, each when there is one to show. The overlay draws the same one while words are selected in a definition,
  // so only the cursor and the hints change between the two.
  static void drawHeader(GfxRenderer& renderer, const std::string& headword, const std::string& dictionaryName,
                         int page, int pageCount);

 private:
  void nextPage();
  void previousPage();
  // Pages on a press (and while held) of `button`, the way it is set to turn the book's pages, else on (`pointsOn`) or
  // back by where it points.
  void pageWith(MappedInputManager::Button button, bool pointsOn);
  // Closes, telling the overlay what to do next (DictionaryDefinitionResult).
  void close(DictionaryDefinitionResult::Action action, int x = -1, int y = -1);
  // Asks to select a word in this definition, at the point (x, y) of a long press or, from Confirm, where it was last
  // left; past MAX_DEPTH says that no more fit instead.
  void lookUpInDefinition(int x = -1, int y = -1);
  // A message over the definition for MESSAGE_DURATION_MS.
  void showMessage(StrId id);
  bool canSwitchDictionary() const { return !dictionaryName.empty(); }

  const PagedTextBody& body;
  // The body could not be laid out (no heap for its line table): the screen
  // shows a low-memory message instead.
  const bool layoutFailed;
  const std::string headword;
  // Empty when there is nothing to switch to.
  const std::string dictionaryName;
  int currentPage;
  const uint8_t depth;
  StrId message = StrId::STR_DICT_HISTORY_FULL;
  unsigned long messageTime = 0;
  bool messageShown = false;
  ButtonNavigator buttonNavigator;
};
