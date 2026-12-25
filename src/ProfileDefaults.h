#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ReadingProfiles.h"

// What a reading profile is the default for, as the profiles' screens name it and offer it.
namespace ProfileDefaults {

using DefaultFor = ReadingProfile::DefaultFor;

// A file type's name, not translated; "None" for Any.
const char* fileTypeName(DefaultFor::FileType type);

// "中文", or "中文, right to left" for its books that run that way; "None" without a language. A language that has no
// name here is its code.
std::string languageText(const DefaultFor& condition);

// The whole condition: "Default for Markdown, 中文". "" for no default.
std::string conditionText(const DefaultFor& condition);

// What `present` can become by a choice of language, `present` itself among them: no language, then each language that
// has a name, and after each that can be set in vertical columns its books that run from right to left.
// The heap is asked for mostLanguageOptions() of them first: the list is one block.
std::vector<DefaultFor> languageOptions(const DefaultFor& present);
size_t mostLanguageOptions();

// Whether a profile's page that shows `chosen` has it still to write. `stored`: the profile as the file has it, null
// for one that was deleted.
bool unsaved(const ReadingProfile* stored, const DefaultFor& chosen);

}  // namespace ProfileDefaults
