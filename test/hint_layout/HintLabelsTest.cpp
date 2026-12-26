// Whether the button hints show their labels whole. Every call that labels the four front buttons is taken from the
// sources and measured as the themes lay the strip out, in every translation and the faces of each kind of board.
// Whether a finger finds each box where it is drawn, too.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "components/themes/ButtonHintStrip.h"
#include "components/themes/HintLayout.h"
#include "ui_faces/UiFaces.h"

using namespace uifaces;

namespace {

// A strip as a theme draws it on one kind of board: the tuned boxes, the face, and the one it goes down to.
struct Strip {
  const char* name;
  int width;
  int base;
  int tuned[HintLayout::BOTTOM_COUNT];
  const Face& face;
  const Face& smaller;
  bool overKeys;  // the panel's lower edge has the four keys below it; else the boxes are the buttons
};
const Strip STRIPS[] = {
    {"Murphy", 240, 60, {0, 60, 120, 180}, MURPHY_NORMAL.small, MURPHY_NORMAL.small, false},
    {"Murphy Large", 240, 60, {0, 60, 120, 180}, NORMAL.small, MURPHY_NORMAL.small, false},
    {"Murphy Classic", 240, 60, {0, 60, 120, 180}, MURPHY_NORMAL.body, MURPHY_NORMAL.small, false},
    {"Murphy Classic Large", 240, 60, {0, 60, 120, 180}, NORMAL.body, MURPHY_NORMAL.small, false},
    {"X4", 480, 80, {58, 146, 254, 342}, NORMAL.small, NORMAL.small, true},
    {"X4 Large", 480, 80, {58, 146, 254, 342}, LARGE.small, NORMAL.small, true},
    {"X4 Classic", 480, 106, {25, 130, 245, 350}, NORMAL.body, NORMAL.small, true},
    {"X4 Classic Large", 480, 106, {25, 130, 245, 350}, LARGE.body, NORMAL.small, true},
    // The X4 Classic's boxes stand where its keys were measured (HintLayout::bottomAtKeys()).
    {"X4C", 480, 80, {48, 137, 271, 359}, NORMAL.small, NORMAL.small, true},
    {"X4C Large", 480, 80, {48, 137, 271, 359}, LARGE.small, NORMAL.small, true},
    {"X4C Classic", 480, 106, {27, 132, 249, 354}, NORMAL.body, NORMAL.small, true},
    {"X4C Classic Large", 480, 106, {27, 132, 249, 354}, LARGE.body, NORMAL.small, true},
    {"X3", 528, 80, {65, 157, 291, 383}, NORMAL.small, NORMAL.small, true},
    {"X3 Large", 528, 80, {65, 157, 291, 383}, LARGE.small, NORMAL.small, true},
    {"X3 Classic", 528, 106, {38, 154, 268, 384}, NORMAL.body, NORMAL.small, true},
    {"X3 Classic Large", 528, 106, {38, 154, 268, 384}, LARGE.body, NORMAL.small, true},
};

// The four labels of one call, each a key, a sign, or "" for none.
using Labels = std::vector<std::string>;

// What an argument can be: `tr(STR_X)`, `""`, a choice between such, or a variable that `source` sets to them.
std::vector<std::string> labelsOf(const std::string& argument, const std::string& source) {
  static const std::regex LABEL("STR_[A-Z0-9_]+|\"[^\"]*\"");
  std::set<std::string> labels;
  const auto take = [&](const std::string& text) {
    for (std::sregex_iterator found(text.begin(), text.end(), LABEL), none; found != none; ++found) {
      const std::string label = found->str();
      labels.insert(label[0] == '"' ? label.substr(1, label.size() - 2) : label);
    }
  };
  take(argument);
  std::smatch name;
  if (labels.empty() && std::regex_match(argument, name, std::regex("\\s*(\\w+)\\s*"))) {
    const std::regex set("\\b" + name.str(1) + "\\s*=([^;=][^;]*);");
    for (std::sregex_iterator found(source.begin(), source.end(), set), none; found != none; ++found)
      take(found->str(1));
  }
  if (labels.empty()) labels.insert("");
  return {labels.begin(), labels.end()};
}

void addCalls(std::set<Labels>& calls, const std::vector<std::string>& arguments, const std::string& source) {
  std::vector<Labels> combined(1);
  for (const std::string& argument : arguments) {
    std::vector<Labels> longer;
    for (const Labels& labels : combined) {
      for (const std::string& label : labelsOf(argument, source)) {
        longer.push_back(labels);
        longer.back().push_back(label);
      }
    }
    combined = std::move(longer);
  }
  calls.insert(combined.begin(), combined.end());
}

// The strips a list draws (ListController::drawHints): any label a list gives Confirm, between the steps up and down or
// two tabs, each behind its arrow.
void addListStrips(std::set<Labels>& calls) {
  const Labels tabSets[] = {{"STR_CAT_DISPLAY", "STR_CAT_READER", "STR_CAT_CONTROLS", "STR_CAT_SYSTEM"},
                            {"STR_READER_NAVIGATION", "STR_SETTINGS_TITLE", "STR_MORE"}};
  for (const char* confirm :
       {"STR_SELECT", "STR_TOGGLE", "STR_OPEN", "STR_DOWNLOAD", "STR_UPDATE", "STR_DELETE", "STR_RESUME"}) {
    calls.insert({"STR_BACK", confirm, "\xC2\xAB STR_DIR_UP", "\xC2\xBB STR_DIR_DOWN"});
  }
  for (const Labels& tabs : tabSets) {
    const size_t count = tabs.size();
    for (size_t at = 0; at < count; ++at) {
      const std::string &before = tabs[(at + count - 1) % count], &after = tabs[(at + 1) % count];
      calls.insert({"STR_BACK", after, "\xC2\xAB STR_DIR_UP", "\xC2\xBB STR_DIR_DOWN"});
      for (const std::string& confirm : {after, std::string("STR_SELECT"), std::string("STR_TOGGLE")}) {
        calls.insert({"STR_BACK", confirm, "\xC2\xAB " + before, "\xC2\xBB " + after});
      }
    }
  }
}

std::set<Labels> labelsOfScreens() {
  std::set<Labels> calls;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(std::string(SRC_DIR) + "/activities")) {
    if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    static const std::regex CALL("map(Labels|Hints)\\(");
    for (std::sregex_iterator call(source.begin(), source.end(), CALL), last; call != last; ++call) {
      size_t at = call->position() + call->length();
      std::vector<std::string> arguments(1);
      for (int depth = 1; at < source.size(); ++at) {
        const char c = source[at];
        depth += (c == '(') - (c == ')');
        if (depth == 0) break;
        if (c == ',' && depth == 1) {
          arguments.emplace_back();
        } else {
          arguments.back() += c;
        }
      }
      // mapHints() is given both pairs of directions. The strip has the second one held sideways, as only the reader's
      // screens can be.
      if (arguments.size() == 6) {
        if (entry.path().parent_path().filename() == "reader") {
          addCalls(calls, {arguments[0], arguments[1], arguments[4], arguments[5]}, source);
        }
        arguments.resize(4);
      }
      if (arguments.size() == 4) addCalls(calls, arguments, source);
    }
  }
  addListStrips(calls);
  return calls;
}

}  // namespace

// On the Murphy's 240 px four long labels do not fit together: "Settings" and "Navigation" twice each in German. The
// count may only go down; a combination no screen shows, two choices of one call that exclude each other, is in it too.
TEST(HintLabels, AreWholeInEveryLanguage) {
  constexpr int KNOWN_CUT_ON_MURPHY = 134;
  using HintLayout::LabelForm;
  const std::set<Labels> calls = labelsOfScreens();
  ASSERT_GE(calls.size(), 200u);
  const std::vector<Language> all = languages();
  for (const Strip& strip : STRIPS) {
    SCOPED_TRACE(strip.name);
    int cutStrips = 0;
    std::string cut, strayed;
    for (const Language& language : all) {
      for (const Labels& labels : calls) {
        std::string texts[HintLayout::BOTTOM_COUNT];
        bool known = true;
        for (int i = 0; i < HintLayout::BOTTOM_COUNT; ++i) {
          texts[i] = labels[i];
          const size_t key = labels[i].find("STR_");  // behind the arrow of a list's step
          if (key == std::string::npos) continue;
          const auto found = language.strings.find(labels[i].substr(key));
          known = known && found != language.strings.end() && inBuiltInFaces(found->second);
          if (known) texts[i] = labels[i].substr(0, key) + found->second;
        }
        if (!known) continue;
        const auto labelWidth = [&](const int i, const LabelForm form) {
          const char* text = form == LabelForm::Bare ? HintLayout::withoutArrow(texts[i].c_str()) : texts[i].c_str();
          return *text ? (form == LabelForm::Full ? strip.face : strip.smaller).textWidth(text, false) : 0;
        };
        int widths[HintLayout::BOTTOM_COUNT], x[HintLayout::BOTTOM_COUNT];
        HintLayout::fitBottom(strip.width, strip.base, strip.tuned, strip.overKeys, labelWidth, widths);
        HintLayout::placeBottom(strip.width, strip.base, strip.tuned, widths, x);
        ButtonHintStrip::Strip touch;
        touch.height = 1;
        for (int i = 0; i < HintLayout::BOTTOM_COUNT; ++i) {
          touch.x[i] = x[i];
          touch.width[i] = widths[i];
          touch.active[i] = !texts[i].empty();
        }
        bool whole = true;
        for (int i = 0; i < HintLayout::BOTTOM_COUNT; ++i) {
          whole = whole &&
                  (texts[i].empty() || labelWidth(i, LabelForm::Bare) + HintLayout::BOTTOM_LABEL_PADDING <= widths[i]);
          // The themes draw from the strip that taps are matched against. A box that gave room away is still two
          // thirds of its size, and takes a tap from edge to edge.
          if (!texts[i].empty()) {
            EXPECT_GE(widths[i], strip.base * 2 / 3) << language.name << ": " << texts[i];
            EXPECT_EQ(ButtonHintStrip::hitTestIn(touch, x[i] + 1, 0), i) << language.name << ": " << texts[i];
            EXPECT_EQ(ButtonHintStrip::hitTestIn(touch, x[i] + widths[i] / 2, 0), i);
            EXPECT_EQ(ButtonHintStrip::hitTestIn(touch, x[i] + widths[i] - 1, 0), i);
          }
          const int end = i + 1 < HintLayout::BOTTOM_COUNT ? x[i + 1] : strip.width;
          EXPECT_LE(x[i] + widths[i], end + 1) << language.name << ": " << texts[i];  // Classic's boxes share a border
          // Over the keys a label names the one it is nearest to.
          const auto offKey = [&](const int key) {
            return std::abs(2 * x[i] + widths[i] - 2 * strip.tuned[key] - strip.base);
          };
          for (int key = 0; strip.overKeys && !texts[i].empty() && key < HintLayout::BOTTOM_COUNT; ++key) {
            if (offKey(key) >= offKey(i)) continue;
            strayed += language.name + ": [" + texts[i] + "], " + std::to_string(offKey(i) / 2) + " px off key " +
                       std::to_string(i + 1) + ", nearer to key " + std::to_string(key + 1) + "\n";
          }
        }
        if (whole) continue;
        ++cutStrips;
        cut += language.name + ":";
        for (const std::string& text : texts) cut += " [" + text + "]";
        cut += "\n";
      }
    }
    EXPECT_LE(cutStrips, strip.width == 240 ? KNOWN_CUT_ON_MURPHY : 0) << cut;
    EXPECT_EQ(strayed, "");
  }
}

TEST(HintLabels, AnArrowGoesBeforeItsWordDoes) {
  EXPECT_STREQ(HintLayout::withoutArrow("\xC2\xAB Back"), "Back");
  EXPECT_STREQ(HintLayout::withoutArrow(">> Gray"), "Gray");
  EXPECT_STREQ(HintLayout::withoutArrow("Select"), "Select");
  EXPECT_STREQ(HintLayout::withoutArrow("\xC2\xBB / Options"), "\xC2\xBB / Options");
  EXPECT_STREQ(HintLayout::withoutArrow("\xC2\xBB"), "\xC2\xBB");
}
