#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "reader/ReaderLayoutValues.h"

struct WifiResult {
  bool connected = false;
  std::string ssid;
  std::string ip;
};

struct KeyboardResult {
  std::string text;
};

struct MenuResult {
  int action = -1;
  int nameId = -1;
  uint8_t orientation = 0;
  uint8_t autoTurnSeconds = 0;  // 0: off
  int8_t embeddedStyleOverride = -1;
  int8_t imageRenderingOverride = -1;
  int8_t fontFamilyOverride = -1;
  std::string sdFontFamilyOverride;
  int8_t fontSizeOverride = -1;
  uint8_t textDarkness = 1;
  int8_t bionicReadingOverride = -1;
  int8_t paragraphAlignmentOverride = -1;
  int8_t textAntiAliasingOverride = -1;
  int8_t hyphenationOverride = -1;
  int8_t fontSizeNormalizationOverride = -1;
  // File browser display options carried back from FileContextMenuActivity.
  // Appended at the end so positional MenuResult initialisers elsewhere
  // (e.g. EpubReaderMenuActivity) are unaffected.
  uint8_t sortMode = 0;
  uint8_t sortDirection = 0;
  uint8_t showHiddenFiles = 0;
  uint8_t showFileExtensions = 0;
  // Also appended for positional-initialiser safety. Tri-state like the other
  // reader overrides: -1 = default, 0 = off, 1 = on.
  int8_t guideDotsOverride = -1;
  int8_t inlineFootnotePreviewsOverride = -1;
  // Browse Files view (CrossPointSettings::FILE_BROWSER_VIEW), appended like the above.
  uint8_t browserView = 0;
  // Appended like the above: -1 = default, otherwise CrossPointSettings::LINE_COMPRESSION.
  int8_t lineSpacingOverride = -1;
  // Appended like the above: -1 = default, otherwise CrossPointSettings::VERTICAL_TEXT.
  int8_t verticalTextOverride = -1;
  // Appended like the above: -1 = default, otherwise CrossPointSettings::PUBLISHER_FONTS.
  int8_t publisherFontsOverride = -1;
};

struct ChapterResult {
  int spineIndex = 0;
  std::optional<int> tocIndex;
};

struct PercentResult {
  int percent = 0;
};

struct PrintedPageResult {
  std::string label;
};

struct PageResult {
  uint32_t page = 0;
};

struct SyncResult {
  int spineIndex = 0;
  int page = 0;                    // estimated page (fallback)
  uint16_t paragraphIndex = 0;     // 1-based <p> index from XPath
  bool hasParagraphIndex = false;  // true when paragraphIndex is available
  uint16_t listItemIndex = 0;      // running <li> count when XPath ends in /li[N]
  bool hasListItemIndex = false;   // true when listItemIndex is available
  uint32_t visibleOffset = 0;
  bool hasVisibleOffset = false;  // content offset in the spine (exact page via the section LUT)
};

enum class NetworkMode;

struct NetworkModeResult {
  NetworkMode mode;
};

// A link of the page the footnote list picked: its index among the page's links (-1 for none) and its href, to be
// followed or opened as a note.
struct FootnoteResult {
  std::string href;
  int16_t link = -1;
};

struct FilePathResult {
  std::string path;
};

// What the definition viewer closed for, for the word-selection overlay under it to carry out. The viewer does not
// own a Dictionary and should not: the overlay already has one open, knows the word, and keeps the definitions looked
// up one from another (#1122).
struct DictionaryDefinitionResult {
  enum class Action : uint8_t {
    Close,             // Back on a definition looked up on the book page: back to the page
    Previous,          // Back on one looked up in another definition: that one again, on its page
    Select,            // Confirm, or a long press on a word: select a word in this definition
    SwitchDictionary,  // a long Confirm: look the same word up in the next installed dictionary
    CloseAll,          // a long Back: out of every definition, back to reading
  };
  Action action = Action::Close;
  int16_t page = 0;  // the page the viewer showed
  // Select from a long press: the point, logical pixels in the viewer's frame. -1 otherwise.
  int16_t x = -1;
  int16_t y = -1;
};

struct StarredPageResult {
  int spineIndex = 0;
  int pageNumber = 0;
};

// Which answer ConfirmationActivity was given, when it was not Cancel. Only a question with an
// alternate answer needs to look: for a yes/no question isCancelled already says it all.
struct ConfirmResult {
  bool alternate = false;
};

// The hit chosen in the book's search (BookSearchSession::hits): the reader shows its page.
struct BookSearchResult {
  int hit = -1;
};

// A word chosen on the page to search the book for (DictionaryWordSelectActivity, a long Confirm).
struct WordSearchResult {
  std::string word;
};

// A headword chosen from "Did you mean" (DictionarySuggestionsActivity), for DictionaryWordSelectActivity to look up.
struct DictionarySuggestionResult {
  std::string headword;
};

// What the reader does once its bars (ReaderBarsController) close: the control that closed them, and whether the page's
// star was flipped while they were open. The reader owns the bookmarks and the navigation, so the bars only report.
struct ReaderBarsResult {
  enum class Action : uint8_t {
    None,
    Contents,
    More,
    PrevChapter,
    NextChapter,
    GoToPercent,
    Exit,
    BookInfo,
    StarredPages,
    PrintedPage,
    Search,
    Orientation,
    SyncPull,
    SyncPush,
    Light
  };
  Action action = Action::None;
  // Action::Orientation: the one chosen, a CrossPointSettings::ORIENTATION.
  uint8_t orientation = 0;
  bool starToggled = false;
  // Auto-Rotate was switched an odd number of times on the Orientation tab: the reader flips the setting.
  bool autoRotateToggled = false;
  // A font that waited for the bars to close (HalCapabilities::defersLiveFontChange): the Layout tab's values to lay
  // the book out with, and whether they are the book's own ("This book only") or the global settings. The reader
  // applies them before it acts on `action`; every other change it applied while the bars were open.
  bool layoutChanged = false;
  bool thisBookOnly = false;
  ReaderLayoutValues layout{};
};

using ResultVariant = std::variant<std::monostate, WifiResult, KeyboardResult, MenuResult, ChapterResult, PercentResult,
                                   PageResult, SyncResult, NetworkModeResult, FootnoteResult, FilePathResult,
                                   StarredPageResult, PrintedPageResult, DictionaryDefinitionResult, ConfirmResult,
                                   ReaderBarsResult, BookSearchResult, WordSearchResult, DictionarySuggestionResult>;

struct ActivityResult {
  bool isCancelled = false;
  ResultVariant data;

  explicit ActivityResult() = default;

  template <typename ResultType, typename = std::enable_if_t<std::is_constructible_v<ResultVariant, ResultType&&>>>
  // cppcheck-suppress noExplicitConstructor
  ActivityResult(ResultType&& result) : data{std::forward<ResultType>(result)} {}
};

using ActivityResultHandler = std::function<void(const ActivityResult&)>;
