#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// The language of a text by what it is written in, for a file that names none. Characters go in one by one; allocates
// nothing.
class ScriptCount {
 public:
  // The text a language is told by: its first bytes. A Chinese story of a few pages can carry a longer licence in
  // English: a word weighs as much as a character there, not each of its letters.
  static constexpr uint32_t kBytes = 64 * 1024;

  void add(uint32_t cp);
  // A word ends with its line.
  void endLine() { inOtherWord_ = false; }
  // ko, ja, zh-Hant, zh-Hans, zh, he, und-Arab, hi and the like, or "" for none. LanguageTag.h knows them all.
  [[nodiscard]] const char* language() const;

 private:
  uint32_t han_ = 0, kana_ = 0, hangul_ = 0, otherWords_ = 0, traditional_ = 0, simplified_ = 0;
  std::array<uint32_t, 13> scriptWords_{};  // of otherWords_, those in each script that tells a language
  bool inOtherWord_ = false;
  bool traditionalOnly_ = false;  // a character of TraditionalHan.h was there
};
