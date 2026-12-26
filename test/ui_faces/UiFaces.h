// The faces, screens and languages the UI's texts are measured in: a test that asks whether a text fits asks it for
// every board's size, in the faces the device draws it in there and in every translation.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "EpdFontData.h"

namespace uifaces {

struct Face {
  const EpdFontData& regular;
  const EpdFontData& bold;

  // As the device draws UI text: Arabic in its joined forms.
  int textWidth(const char* text, bool bold) const;
  int lineHeight() const;
};

// One UI font size: what SMALL_FONT_ID, UI_10_FONT_ID and UI_12_FONT_ID are bound to (applyUiFontScale, main.cpp).
struct Faces {
  Face small;
  Face body;
  Face title;
};
extern const Faces MURPHY_NORMAL;
extern const Faces NORMAL;  // and the Murphy's Large
extern const Faces LARGE;

struct Language {
  std::string name;
  std::map<std::string, std::string> strings;
};

// Every translation file. A key a language lacks falls back to English there and is covered by it.
std::vector<Language> languages();

// False for a language drawn from a card font (Chinese, Japanese, Korean): its text cannot be measured here.
bool inBuiltInFaces(const std::string& text);

}  // namespace uifaces
