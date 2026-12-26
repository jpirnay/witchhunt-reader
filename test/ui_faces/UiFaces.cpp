#include "UiFaces.h"

#include <Utf8.h>

#include <filesystem>
#include <fstream>
#include <utility>

#include "BidiUtils.h"
#include "EpdFont.h"
#include "builtinFonts/inter_ui_10_bold.h"
#include "builtinFonts/inter_ui_10_regular.h"
#include "builtinFonts/inter_ui_12_bold.h"
#include "builtinFonts/inter_ui_12_regular.h"
#include "builtinFonts/inter_ui_14_bold.h"
#include "builtinFonts/inter_ui_14_regular.h"
#include "builtinFonts/inter_ui_8_bold.h"
#include "builtinFonts/inter_ui_8_regular.h"
#include "builtinFonts/notosans_6_regular.h"
#include "builtinFonts/notosans_8_regular.h"

namespace uifaces {

const Faces MURPHY_NORMAL = {{notosans_6_regular, notosans_6_regular},
                             {inter_ui_8_regular, inter_ui_8_bold},
                             {inter_ui_10_regular, inter_ui_10_bold}};
const Faces NORMAL = {{notosans_8_regular, notosans_8_regular},
                      {inter_ui_10_regular, inter_ui_10_bold},
                      {inter_ui_12_regular, inter_ui_12_bold}};
const Faces LARGE = {{inter_ui_10_regular, inter_ui_10_bold},
                     {inter_ui_12_regular, inter_ui_12_bold},
                     {inter_ui_14_regular, inter_ui_14_bold}};

int Face::textWidth(const char* text, const bool isBold) const {
  const std::string formed = BidiUtils::arabicUiForms(text);
  int w = 0, h = 0;
  EpdFont(isBold ? &bold : &regular).getTextDimensions(formed.c_str(), &w, &h);
  return w;
}

int Face::lineHeight() const { return regular.advanceY; }

std::vector<Language> languages() {
  // KEY: "value" lines, which is all a translation file has.
  std::vector<Language> all;
  for (const auto& entry : std::filesystem::directory_iterator(TRANSLATIONS_DIR)) {
    if (entry.path().extension() != ".yaml") continue;
    Language language{entry.path().stem().string(), {}};
    std::ifstream file(entry.path());
    std::string line;
    while (std::getline(file, line)) {
      const size_t open = line.find(": \"");
      const size_t close = line.rfind('"');
      if (line.compare(0, 4, "STR_") != 0 || open == std::string::npos || close <= open + 2) continue;
      language.strings[line.substr(0, open)] = line.substr(open + 3, close - open - 3);
    }
    all.push_back(std::move(language));
  }
  return all;
}

bool inBuiltInFaces(const std::string& text) {
  const std::string formed = BidiUtils::arabicUiForms(text.c_str());
  const auto* p = reinterpret_cast<const uint8_t*>(formed.c_str());
  while (const uint32_t cp = utf8NextCodepoint(&p)) {
    if (!EpdFont(&inter_ui_10_bold).findGlyph(cp)) return false;
  }
  return true;
}

}  // namespace uifaces
