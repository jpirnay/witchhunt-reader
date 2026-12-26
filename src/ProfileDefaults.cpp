#include "ProfileDefaults.h"

#include <Epub/LanguageTag.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "LanguageNames.h"

namespace ProfileDefaults {

namespace {

// `format`, which has one %s, with `text` in it.
std::string filledIn(const char* format, const std::string& text) {
  char out[128];
  snprintf(out, sizeof(out), format, text.c_str());
  return out;
}

}  // namespace

const char* fileTypeName(const DefaultFor::FileType type) {
  switch (type) {
    case DefaultFor::FileType::Epub:
      return "EPUB";
    case DefaultFor::FileType::Txt:
      return "TXT";
    case DefaultFor::FileType::Markdown:
      return "Markdown";
    case DefaultFor::FileType::Any:
      break;
  }
  return tr(STR_NONE_OPT);
}

std::string languageText(const DefaultFor& condition) {
  if (condition.language.empty()) return tr(STR_NONE_OPT);
  const char* const name = LanguageNames::languageName(condition.language.c_str());
  return condition.rightToLeft ? filledIn(tr(STR_LANGUAGE_RIGHT_TO_LEFT), name) : name;
}

std::string conditionText(const DefaultFor& condition) {
  if (!condition.any()) return "";
  std::string books;
  if (condition.fileType != DefaultFor::FileType::Any) books = fileTypeName(condition.fileType);
  if (!condition.language.empty()) {
    if (!books.empty()) books += ", ";
    books += languageText(condition);
  }
  return filledIn(tr(STR_DEFAULT_FOR_NAME), books);
}

size_t mostLanguageOptions() {
  // None, the languages, a second line for Chinese, Japanese and Korean each, and `present`.
  return 1 + LanguageNames::all().size() + 3 + 1;
}

std::vector<DefaultFor> languageOptions(const DefaultFor& present) {
  std::vector<DefaultFor> options;
  options.reserve(mostLanguageOptions());
  options.push_back({present.fileType, "", false});
  for (const LanguageNames::Entry& language : LanguageNames::all()) {
    options.push_back({present.fileType, language.code, false});
    // The languages TypographyProfile::verticalAllowed is set for. Asked here by the tag alone: forLanguage() also
    // looks the language's hyphenation pack up on the card.
    if (language_tag::cjkRegionOf(language.code) != language_tag::CjkRegion::None) {
      options.push_back({present.fileType, language.code, true});
    }
  }
  // One this firmware does not offer, as from a newer one: first after None, so it is seen, and not lost by a look at
  // the list.
  if (std::find(options.begin(), options.end(), present) == options.end()) {
    options.insert(options.begin() + 1, present);
  }
  return options;
}

bool unsaved(const ReadingProfile* stored, const DefaultFor& chosen) {
  return stored != nullptr && chosen != stored->defaultFor;
}

}  // namespace ProfileDefaults
