#pragma once

#include <IndicScripts.h>

#include <algorithm>
#include <cstdint>
#include <string>

// What a book's language tag means, read in one place. dc:language is free text in the wild: case and '-'/'_' vary,
// and books carry tags no standard has. Layout (TypographyProfile) and the reader's font (SdCardFontSystem) both ask,
// and a tag one of them does not know gives a book the right font laid out by the wrong rules. Hyphenation (Hyphenator)
// and the reading profiles' defaults (ReadingProfiles) ask for the language alone (primaryOf).
namespace language_tag {

namespace detail {
struct LanguageCodeRow {
  char code[4];
  char primary[3];
};
// The three-letter codes some books carry in place of the two-letter ones, for every language a rule here or a table
// read with these tags (hyphenation, ot::languageTagsFor, LanguageNames) knows by two: ISO 639-2, both where a language
// has two, and the ISO 639-3 codes of Mandarin, Cantonese, Standard Arabic and Iranian Persian. Also the withdrawn "iw"
// for Hebrew. Not Classical Chinese ("lzh"), which cjkRegionOf() must tell from "zh".
inline constexpr LanguageCodeRow kLanguageCodes[] = {
    {"eng", "en"}, {"fra", "fr"}, {"fre", "fr"}, {"deu", "de"}, {"ger", "de"}, {"rus", "ru"}, {"spa", "es"},
    {"ita", "it"}, {"ukr", "uk"}, {"swe", "sv"}, {"pol", "pl"}, {"por", "pt"}, {"nld", "nl"}, {"dut", "nl"},
    {"ces", "cs"}, {"cze", "cs"}, {"dan", "da"}, {"slv", "sl"}, {"lit", "lt"}, {"cat", "ca"}, {"bel", "be"},
    {"fin", "fi"}, {"tur", "tr"}, {"hun", "hu"}, {"ell", "el"}, {"gre", "el"}, {"asm", "as"}, {"ben", "bn"},
    {"guj", "gu"}, {"hin", "hi"}, {"kan", "kn"}, {"mal", "ml"}, {"mar", "mr"}, {"ori", "or"}, {"ory", "or"},
    {"pan", "pa"}, {"san", "sa"}, {"tam", "ta"}, {"tel", "te"}, {"nep", "ne"}, {"sin", "si"}, {"pli", "pi"},
    {"div", "dv"}, {"chi", "zh"}, {"zho", "zh"}, {"cmn", "zh"}, {"yue", "zh"}, {"jpn", "ja"}, {"kor", "ko"},
    {"ara", "ar"}, {"arb", "ar"}, {"fas", "fa"}, {"per", "fa"}, {"pes", "fa"}, {"urd", "ur"}, {"pus", "ps"},
    {"snd", "sd"}, {"uig", "ug"}, {"kas", "ks"}, {"kur", "ku"}, {"heb", "he"}, {"iw", "he"},  {"yid", "yi"},
    {"mya", "my"}, {"bur", "my"}, {"aze", "az"}, {"kaz", "kk"}, {"ron", "ro"}, {"rum", "ro"}, {"vie", "vi"}};
}  // namespace detail

// The tag lowercased, with '_' read as '-' (zh_TW is common in OPF files) and its language as the two-letter code where
// the table above has one: "zh-hant" for "zho_Hant". Every rule below asks by it, so none knows a code another does
// not.
inline std::string normalised(const std::string& tag) {
  std::string out;
  out.reserve(tag.size());
  for (char c : tag) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c == '_') c = '-';
    out.push_back(c);
  }
  const size_t end = std::min(out.find('-'), out.size());
  for (const auto& row : detail::kLanguageCodes) {
    if (out.compare(0, end, row.code) != 0) continue;
    out.replace(0, end, row.primary);
    break;
  }
  return out;
}

// Both take a normalised tag.
inline bool hasPrimary(const std::string& tag, const char* primary) {
  const std::string p = primary;
  return tag.compare(0, p.size(), p) == 0 && (tag.size() == p.size() || tag[p.size()] == '-');
}

inline bool hasSubtag(const std::string& tag, const char* subtag) {
  const std::string needle = std::string("-") + subtag;
  for (size_t at = tag.find(needle); at != std::string::npos; at = tag.find(needle, at + 1)) {
    const size_t end = at + needle.size();
    if (end == tag.size() || tag[end] == '-') return true;
  }
  return false;
}

// The language of a tag without its script and region, as normalised() has it: "zh" for "ZH_cn", "zho" and, as
// cjkRegionOf() takes them, "lzh" and a whole tag of "cn". "" for an empty tag.
inline std::string primaryOf(const std::string& rawTag) {
  std::string tag = normalised(rawTag);
  if (tag == "cn") return "zh";
  tag.resize(std::min(tag.find('-'), tag.size()));
  return tag == "lzh" ? "zh" : tag;
}

// Which CJK writing a tag names. ChineseAmbiguous is Chinese that gives neither a script nor a region.
enum class CjkRegion : uint8_t { None, Japanese, Korean, SimplifiedChinese, TraditionalChinese, ChineseAmbiguous };

// An explicit script decides Chinese, else the region (Taiwan, Hong Kong, Macao are traditional; China and Singapore
// simplified), as KOReader's TextLangCfg. Classical Chinese (lzh) is traditional. Two tags no standard has are taken
// too: "cn", China's country code standing in for the language, and the old .NET script tags zh-CHS and zh-CHT.
inline CjkRegion cjkRegionOf(const std::string& rawTag) {
  const std::string tag = normalised(rawTag);
  if (hasPrimary(tag, "ja")) return CjkRegion::Japanese;
  if (hasPrimary(tag, "ko")) return CjkRegion::Korean;
  if (tag == "cn") return CjkRegion::SimplifiedChinese;  // whole tag only: "cnr" is Montenegrin
  if (hasPrimary(tag, "lzh")) return CjkRegion::TraditionalChinese;
  if (!hasPrimary(tag, "zh")) return CjkRegion::None;

  if (hasSubtag(tag, "hant") || hasSubtag(tag, "cht")) return CjkRegion::TraditionalChinese;
  if (hasSubtag(tag, "hans") || hasSubtag(tag, "chs")) return CjkRegion::SimplifiedChinese;
  if (hasSubtag(tag, "tw") || hasSubtag(tag, "hk") || hasSubtag(tag, "mo")) return CjkRegion::TraditionalChinese;
  if (hasSubtag(tag, "cn") || hasSubtag(tag, "sg")) return CjkRegion::SimplifiedChinese;
  return CjkRegion::ChineseAmbiguous;
}

namespace detail {
struct IndicLanguageRow {
  char primary[4];
  uint8_t script;  // an index into indic::SCRIPTS
};
inline constexpr IndicLanguageRow kIndicLanguages[] = {
    {"hi", 0},  {"mr", 0},  {"ne", 0},  {"sa", 0},  {"kok", 0}, {"mai", 0}, {"bho", 0}, {"awa", 0},
    {"mag", 0}, {"raj", 0}, {"doi", 0}, {"brx", 0}, {"new", 0}, {"bn", 1},  {"as", 1},  {"mni", 1},
    {"pa", 2},  {"gu", 3},  {"or", 4},  {"ta", 5},  {"te", 6},  {"kn", 7},  {"ml", 8},  {"si", 9},
};
}  // namespace detail

// The Indic script a tag is written in, or null for a language not written in one. A tag that names another script
// ("sa-Latn", "mni-Mtei") is not Indic here: the Noto family of the language's own script would draw it wrongly.
// `name` is the Noto family suffix (NotoSans/NotoSerif + name), `probe` a consonant every font of the script maps.
inline const indic::ScriptInfo* indicScriptOf(const std::string& rawTag) {
  const std::string tag = normalised(rawTag);
  for (const auto& language : detail::kIndicLanguages) {
    if (!hasPrimary(tag, language.primary)) continue;
    const indic::ScriptInfo& script = indic::SCRIPTS[language.script];
    // A script subtag is four letters; a region is two, a variant four with a digit first. A singleton ends the
    // scan: extensions and private use follow it, and name no script of the language.
    for (size_t at = tag.find('-'); at != std::string::npos; at = tag.find('-', at + 1)) {
      const size_t end = tag.find('-', at + 1);
      const size_t len = (end == std::string::npos ? tag.size() : end) - at - 1;
      if (len == 1) break;
      if (len != 4 || tag[at + 1] < 'a' || tag[at + 1] > 'z') continue;
      uint32_t code = 0;
      for (size_t i = 0; i < 4; ++i) code = (code << 8) | static_cast<uint8_t>(tag[at + 1 + i]);
      if (code != (script.isoTag | 0x20202020u)) return nullptr;
    }
    return &script;
  }
  return nullptr;
}

namespace detail {
// Whether a normalised tag is written in the script whose ISO 15924 code is `script` (lower case): its first script
// subtag decides, as indicScriptOf reads it; without one, whether its primary language is one of `languages`. A
// singleton ends the scan: extensions and private use follow it, and name no script of the language.
template <size_t N>
bool writtenIn(const std::string& tag, const char* const (&languages)[N], const char* script) {
  bool known = false;
  for (const char* language : languages) known = known || hasPrimary(tag, language);
  for (size_t at = tag.find('-'); at != std::string::npos; at = tag.find('-', at + 1)) {
    const size_t end = tag.find('-', at + 1);
    const size_t len = (end == std::string::npos ? tag.size() : end) - at - 1;
    if (len == 1) break;
    if (len != 4 || tag[at + 1] < 'a' || tag[at + 1] > 'z') continue;
    return tag.compare(at + 1, 4, script) == 0;
  }
  return known;
}
}  // namespace detail

// Whether a tag is written in the Arabic script. The languages that are, unless a script subtag names another; any
// other language that a script subtag of Arab puts there ("ku-Arab", "pa-Arab"). Bare "ku" is Latin in most books.
inline bool isArabicScript(const std::string& rawTag) {
  static constexpr const char* kLanguages[] = {"ar",  "fa",  "prs", "ur",  "ps",  "sd",  "ug",  "ckb", "ks",
                                               "pnb", "azb", "bal", "skr", "glk", "mzn", "lrc", "bqi", "ota"};
  return detail::writtenIn(normalised(rawTag), kLanguages, "arab");
}

// Whether a tag is written in the Hebrew script: Hebrew, Yiddish and Ladino ("he", "yi", "lad"), and Judeo-Arabic
// ("jrb"), unless a script subtag names another ("lad-Latn"); any other language that a script subtag of Hebr puts
// there. The same scan as isArabicScript.
inline bool isHebrewScript(const std::string& rawTag) {
  static constexpr const char* kLanguages[] = {"he", "yi", "lad", "jrb"};
  return detail::writtenIn(normalised(rawTag), kLanguages, "hebr");
}

// Whether a tag is written in the Myanmar script: Burmese ("my"), Mon, Shan, the Karen languages (S'gaw, Eastern and
// Western Pwo, Pa'o), Khamti Shan, Aiton, Phake, the Palaung languages, Rakhine, Tavoyan and Intha, unless a script
// subtag names another ("shn-Latn"); any other language that a script subtag of Mymr puts there. Pali ("pi") is written
// in many scripts: only "pi-Mymr" is. The same scan as isArabicScript.
inline bool isMyanmarScript(const std::string& rawTag) {
  static constexpr const char* kLanguages[] = {"my",  "mnw", "shn", "ksw", "kjp", "pwo", "blk", "kht",
                                               "aio", "phk", "pll", "rbb", "pce", "rki", "tvn", "int"};
  return detail::writtenIn(normalised(rawTag), kLanguages, "mymr");
}

}  // namespace language_tag
