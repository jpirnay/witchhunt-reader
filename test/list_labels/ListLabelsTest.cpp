// Whether a list row and a tab show their texts whole: every row the settings lists have, taken from the sources with
// every value it can show, the rows with an explanation, and the tab bars, in every translation, at each board's size,
// in the faces and by the line breaking the device draws them with.
#include <FreeInkApp.h>
#include <TextWrap.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "components/UiTextRoom.h"
#include "ui_faces/FaceTarget.h"
#include "ui_faces/UiFaces.h"

namespace fui = freeink::ui;
using namespace uifaces;

namespace {

struct Board {
  const char* name;
  int16_t width;  // of the list: the screen without the side keys' column
  int16_t height;
  bool touch;
  int16_t sidePadding;  // ThemeMetrics::contentSidePadding
  const Faces& faces;
  const Face& fit;
  bool compact;  // PanelMetrics::COMPACT
};
const Board BOARDS[] = {
    {"X4", 442, 600, false, 20, NORMAL, NORMAL.small, false},
    {"X4 Large", 442, 600, false, 20, LARGE, NORMAL.small, false},
    {"X4 Pro Large", 480, 600, true, 20, LARGE, NORMAL.small, false},
    {"Murphy", 240, 300, true, 8, MURPHY_NORMAL, MURPHY_NORMAL.small, true},
    {"Murphy Large", 240, 300, true, 8, NORMAL, MURPHY_NORMAL.small, true},
};

struct Row {
  std::string label;  // a key
  std::string value;  // a key, a number, or empty
  bool toggle = false;
  bool header = false;
  std::string subtitle = {};  // a key or empty
  bool icon = false;
  bool operator<(const Row& o) const {
    return std::tie(label, value, toggle, header, subtitle) <
           std::tie(o.label, o.value, o.toggle, o.header, o.subtitle);
  }
};

// The rows that explain themselves on a second line: File Transfer's, the Bluetooth remote's, a reading profile's.
const Row EXPLAINED[] = {
    {"STR_JOIN_NETWORK", "", false, false, "STR_JOIN_DESC", true},
    {"STR_CALIBRE_WIRELESS", "", false, false, "STR_CALIBRE_DESC", true},
    {"STR_OPDS_BROWSER", "", false, false, "STR_OPDS_DESC", true},
    {"STR_CREATE_HOTSPOT", "", false, false, "STR_HOTSPOT_DESC", true},
    {"STR_USB_DRIVE", "", false, false, "STR_USB_DRIVE_DESC", true},
    {"STR_USB_TRANSFER", "", false, false, "STR_USB_TRANSFER_DESC", true},
    {"STR_BLE_REMOTE", "", true, false, "STR_BLE_LOW_MEMORY"},
    {"STR_BLE_REMOTE", "", true, false, "STR_BLE_WAITING"},
    {"STR_BLE_REMOTE_KEYS", "", false, false, "STR_BLE_REMOTE_KEYS_HINT"},
    {"STR_BLE_SWAP_KEYS", "", true, false, "STR_BLE_SWAP_KEYS_HINT"},
    {"STR_DEFAULT_FOR_LANGUAGE", "English", false, false, "STR_DEFAULT_FOR_BOTH"},
    {"STR_NEW_PROFILE", "", false, false, "STR_PROFILES_FULL"},
    {"STR_OPDS_FILENAME_FORMAT", "", false, false, "STR_FMT_AUTHOR_TITLE"},
    {"STR_OPDS_DOWNLOAD_FOLDER", "", false, false, "STR_OPDS_SD_ROOT"},
};

// The tab bars: Settings, the reader menu, the Library, the statistics.
const std::vector<std::string> TAB_BARS[] = {
    {"STR_CAT_DISPLAY", "STR_CAT_READER", "STR_CAT_CONTROLS", "STR_CAT_SYSTEM"},
    {"STR_READER_NAVIGATION", "STR_SETTINGS_TITLE", "STR_SYNC", "STR_READER_TOOLS"},
    {"STR_TAB_BOOKS", "STR_TAB_RECENT", "STR_TAB_NEW", "STR_TAB_AUTHORS"},
    {"STR_READING_STATS_MOST_READ", "STR_TAB_RECENT"},
};

std::vector<std::string> keysIn(const std::string& text) {
  static const std::regex KEY("STR_[A-Z0-9_]+");
  std::vector<std::string> keys;
  for (std::sregex_iterator found(text.begin(), text.end(), KEY), none; found != none; ++found)
    keys.push_back(found->str());
  return keys;
}

std::set<Row> rowsOfSettings() {
  std::set<Row> rows;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(SRC_DIR)) {
    if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    static const std::regex CALL("SettingInfo::([A-Z][A-Za-z]*)\\(");
    for (std::sregex_iterator call(source.begin(), source.end(), CALL), last; call != last; ++call) {
      const std::string kind = call->str(1);
      const size_t start = call->position() + call->length();
      size_t end = start;
      size_t listStart = 0, listEnd = 0;  // the first {...}: the options
      for (int depth = 1; end < source.size(); ++end) {
        const char c = source[end];
        if (c == '{' && listStart == 0) listStart = end;
        if (c == '}' && listEnd == 0) listEnd = end;
        depth += (c == '(') - (c == ')');
        if (depth == 0) break;
      }
      const std::vector<std::string> keys = keysIn(source.substr(start, end - start));
      if (keys.empty() || source.compare(start, 6, "StrId ") == 0) continue;
      const std::string& label = keys.front();
      if (kind == "Separator") {
        rows.insert({label, "", false, true});
      } else if (kind.find("Toggle") != std::string::npos) {
        rows.insert({label, "", true});
      } else if (kind.find("Value") != std::string::npos) {
        rows.insert({label, "100"});
      } else if (kind == "Action" || kind == "SubmenuEntry") {
        rows.insert({label, ">>"});
      } else {
        rows.insert({label, ""});
        if (listEnd > listStart && listStart > 0) {
          for (const std::string& option : keysIn(source.substr(listStart, listEnd - listStart)))
            rows.insert({label, option});
        }
      }
    }
  }
  return rows;
}

struct ListTarget final : FaceTarget {
  using FaceTarget::FaceTarget;
  std::vector<std::string> cut;
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    const auto width = [&](const std::string& s) { return measureText(style.font, s.c_str(), style).width; };
    bool whole = width(text) <= rect.width;
    if (!whole && style.maxLines > 1) {
      const auto truncate = [&](const std::string& s) { return width(s) <= rect.width ? s : s.substr(0, 1); };
      const auto lines = textWrap::wrapLines(text, rect.width, style.maxLines, nullptr, width, truncate, &whole);
      whole = whole && static_cast<int>(lines.size()) * lineHeight(style.font) <= rect.height + 1;
    }
    if (!whole) cut.push_back(text);
  }
};

// One board's screen, for a list row or a tab bar to be drawn on: what draw() returns is cut.
template <typename Draw>
std::vector<std::string> cutOn(const Board& board, const Draw& draw) {
  ListTarget target(board.faces, board.fit);
  fui::ThemeTokens tokens = fui::themeTokensForLineHeight(target.lineHeight(fui::FONT_SLOT_BODY));
  tokens.listSidePadding = board.sidePadding;
  tokens.listScrollWidth = 4;
  tokens.listScrollInset = 5;
  fui::DeviceContext device;
  device.width = board.width;
  device.height = board.height;
  device.hasTouch = board.touch;
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<8> interactions;
  fui::Frame<8> frame(target, device, input, interactions);
  fui::Screen<8> screen(frame, tokens);
  draw(screen);
  return target.cut;
}

// The text behind a key, or what is no key as it is; empty for a key the language does not have.
std::string textOf(const Language& language, const std::string& key) {
  if (key.compare(0, 4, "STR_") != 0) return key;
  const auto found = language.strings.find(key);
  return found == language.strings.end() ? "" : found->second;
}

}  // namespace

TEST(ListLabels, AreWholeInEveryLanguage) {
  std::set<Row> rows = rowsOfSettings();
  ASSERT_GE(rows.size(), 200u);
  rows.insert(std::begin(EXPLAINED), std::end(EXPLAINED));
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    std::string list;
    for (const Language& language : all) {
      for (const Row& row : rows) {
        const std::string label = textOf(language, row.label), value = textOf(language, row.value),
                          subtitle = textOf(language, row.subtitle);
        if (label.empty() || (value.empty() && !row.value.empty()) || (subtitle.empty() && !row.subtitle.empty()) ||
            !inBuiltInFaces(label + value + subtitle))
          continue;
        const auto cut = cutOn(board, [&](fui::Screen<8>& screen) {
          static const uint8_t PIXELS[32 * 32 / 8] = {};
          fui::ListItem item;
          item.label = label.c_str();
          item.value = value.empty() ? nullptr : value.c_str();
          item.subtitle = subtitle.empty() ? nullptr : subtitle.c_str();
          item.toggle = row.toggle;
          item.isHeader = row.header;
          if (row.icon) {
            item.icon.data = PIXELS;
            item.icon.width = item.icon.height = 32;
          }
          fui::ListProps props;
          props.items = &item;
          props.count = 1;
          UiTextRoom::giveRows(props, screen.theme());
          screen.list(props);
        });
        for (const std::string& text : cut)
          list += "\n  " + language.name + ": [" + label + "] [" + (row.toggle ? "switch" : value) + "] cuts " + text;
      }
    }
    EXPECT_TRUE(list.empty()) << list;
  }
}

TEST(TabLabels, AreWholeInEveryLanguage) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    std::string list;
    for (const Language& language : all) {
      for (const std::vector<std::string>& bar : TAB_BARS) {
        std::string labels[fui::MAX_FAIR_TABS], joined;
        fui::TabItem tabs[fui::MAX_FAIR_TABS];
        bool known = true;
        for (size_t i = 0; i < bar.size(); ++i) {
          labels[i] = textOf(language, bar[i]);
          known = known && !labels[i].empty() && inBuiltInFaces(labels[i]);
          tabs[i].label = labels[i].c_str();
          joined += " [" + labels[i] + "]";
        }
        if (!known) continue;
        const auto cut = cutOn(board, [&](fui::Screen<8>& screen) {
          fui::TabBarProps props;
          props.tabs = tabs;
          props.count = static_cast<uint8_t>(bar.size());
          props.tabInset = props.contentInset = fui::Insets{};
          UiTextRoom::giveTabs(props, screen.theme(), board.compact);
          fui::tabBar(screen.frame(), screen.takeTop(40), props);
        });
        for (const std::string& text : cut) list += "\n  " + language.name + ":" + joined + " cuts " + text;
      }
    }
    EXPECT_TRUE(list.empty()) << list;
  }
}
