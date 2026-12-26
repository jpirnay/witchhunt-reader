#pragma once

#include <span>

// The languages the firmware shows by name, by the two-letter code language_tag::primaryOf() gives: those with a
// hyphenation pack, and those the interface can be set to.
namespace LanguageNames {

struct Entry {
  const char* code;
  // Its own name where the interface fonts draw its script ("Deutsch", "Русский"), its English one otherwise ("Hindi").
  const char* name;
};

// In the order a list shows them: the names in Latin letters alphabetically, then the others by script.
std::span<const Entry> all();

// The name of `code`; `code` itself for a language that is not in the table.
const char* languageName(const char* code);

}  // namespace LanguageNames
