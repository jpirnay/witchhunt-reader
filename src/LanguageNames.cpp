#include "LanguageNames.h"

#include <cstring>

namespace LanguageNames {

namespace {

// The interface fonts draw Latin, Cyrillic, Greek, Hebrew and Arabic and the names in Chinese, Japanese and Korean
// (CjkUiFonts), not the Indic scripts.
constexpr Entry kNames[] = {
    {"as", "Assamese"},   {"bn", "Bengali"},  {"ca", "Català"},     {"cs", "Čeština"},  {"da", "Dansk"},
    {"de", "Deutsch"},    {"en", "English"},  {"es", "Español"},    {"fr", "Français"}, {"gu", "Gujarati"},
    {"hi", "Hindi"},      {"it", "Italiano"}, {"kn", "Kannada"},    {"lt", "Lietuvių"}, {"hu", "Magyar"},
    {"ml", "Malayalam"},  {"mr", "Marathi"},  {"nl", "Nederlands"}, {"or", "Odia"},     {"pl", "Polski"},
    {"pt", "Português"},  {"pa", "Punjabi"},  {"ro", "Română"},     {"sa", "Sanskrit"}, {"sl", "Slovenščina"},
    {"fi", "Suomi"},      {"sv", "Svenska"},  {"ta", "Tamil"},      {"te", "Telugu"},   {"vi", "Tiếng Việt"},
    {"tr", "Türkçe"},     {"el", "Ελληνικά"}, {"be", "Беларуская"}, {"kk", "Қазақша"},  {"ru", "Русский"},
    {"uk", "Українська"}, {"he", "עברית"},    {"ar", "العربية"},    {"fa", "فارسی"},    {"zh", "中文"},
    {"ja", "日本語"},     {"ko", "한국어"},
};

}  // namespace

std::span<const Entry> all() { return kNames; }

const char* languageName(const char* code) {
  if (code == nullptr) return "";
  for (const Entry& entry : kNames) {
    if (std::strcmp(code, entry.code) == 0) return entry.name;
  }
  return code;
}

}  // namespace LanguageNames
