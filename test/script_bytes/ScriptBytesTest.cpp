#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "ArabicScripts.h"
#include "BidiLine.h"
#include "BidiUtils.h"
#include "IndicScripts.h"
#include "IndicShaper.h"
#include "MyanmarScript.h"
#include "ScriptBytes.h"
#include "Utf8.h"

namespace {

// What the layout pass's probes find in `s`, a probe per class the pass gates on ScriptBytes.
struct Hits {
  bool rtl = false;
  bool control = false;
  bool indic = false;
  bool arabic = false;
  bool bismillah = false;
  bool myanmar = false;
};

Hits probe(const std::string& s) {
  Hits h;
  h.rtl = BidiUtils::hasRtlClass(s.data(), s.size());
  std::string dropped = s;
  h.control = BidiLine::dropControls(dropped);
  h.indic = IndicShaper::holdsIndic(s) || indic::containsIndic(s.c_str());
  h.arabic = arabic::holdsArabic(s.data(), s.size()) || arabic::holdsRunMember(s.data(), s.size()) ||
             arabic::holdsNumberSignWithDigit(s.data(), s.size());
  h.bismillah = arabic::findBismillah(s.data(), s.size()) != s.size();
  h.myanmar = myanmar::holdsMyanmar(s.data(), s.size());
  return h;
}

// Whether `classes` lets every probe that finds something in `s` run.
bool covers(const uint8_t classes, const Hits& h) {
  return (!h.rtl || ScriptBytes::mayHoldRtl(classes)) && (!h.control || ScriptBytes::mayHoldControl(classes)) &&
         (!h.indic || ScriptBytes::mayHoldIndic(classes)) && (!h.arabic || ScriptBytes::mayHoldArabic(classes)) &&
         (!h.bismillah || ScriptBytes::mayHoldBismillah(classes)) &&
         (!h.myanmar || ScriptBytes::mayHoldMyanmar(classes));
}

std::string hex(const std::string& s) {
  std::string out;
  char buf[4];
  for (const char c : s) {
    snprintf(buf, sizeof(buf), "%02X ", static_cast<unsigned char>(c));
    out += buf;
  }
  return out;
}

std::string u(const uint32_t cp) {
  std::string utf8;
  utf8AppendCodepoint(cp, utf8);
  return utf8;
}

}  // namespace

// Every code point between ASCII letters, as a token holds it.
TEST(ScriptBytes, EveryCodePointIsCoveredByItsClasses) {
  unsigned misses = 0;
  std::string first;
  for (uint32_t cp = 0x80; cp <= 0x10FFFF; ++cp) {
    if (cp >= 0xD800 && cp <= 0xDFFF) continue;
    const std::string s = "a" + u(cp) + "b";
    if (!covers(ScriptBytes::of(s), probe(s))) {
      if (misses++ == 0) first = hex(s);
    }
  }
  EXPECT_EQ(misses, 0u) << "first: " << first;
}

// Every string of one to three bytes, valid or not, and every split of one into two tokens later joined: no probe looks
// further than three bytes from where it matches, and the classes look no further either, so these cover any bytes. Of
// three, only those that start past ASCII: an ASCII byte matches nothing and sets nothing, and the two after it are
// checked on their own.
TEST(ScriptBytes, EveryThreeBytesAndEveryJoinOfThemAreCovered) {
  unsigned misses = 0;
  std::string first;
  const auto check = [&](const std::string& s) {
    const Hits h = probe(s);
    bool ok = covers(ScriptBytes::of(s), h);
    for (size_t cut = 1; ok && cut < s.size(); ++cut) {
      ok = covers(static_cast<uint8_t>(ScriptBytes::of(s.substr(0, cut)) | ScriptBytes::of(s.substr(cut))), h);
    }
    if (!ok && misses++ == 0) first = hex(s);
  };
  std::string s;
  for (unsigned a = 0; a < 256; ++a) {
    s.assign(1, static_cast<char>(a));
    check(s);
    for (unsigned b = 0; b < 256; ++b) {
      s.assign({static_cast<char>(a), static_cast<char>(b)});
      check(s);
      for (unsigned c = 0; a >= 0x80 && c < 256; ++c) {
        s.assign({static_cast<char>(a), static_cast<char>(b), static_cast<char>(c)});
        check(s);
      }
    }
  }
  EXPECT_EQ(misses, 0u) << "first: " << first;
}

// The point of it: a Latin paragraph's text, with its typography and its accented, Greek and Cyrillic letters, sets no
// class, so its passes scan for none of the scripts.
TEST(ScriptBytes, LatinTextSetsNoClass) {
  const std::string text =
      "\xE2\x80\x9CWell\xE2\x80\x94I don\xE2\x80\x99t know\xE2\x80\xA6\xE2\x80\x9D said she. "
      "caf\xC3\xA9 \xC3\xBC\x62\x65r Stra\xC3\x9F\x65 \xCE\xB1\xCE\xB2\xCE\xB3 \xD0\xB4\xD0\xB0 "
      "na\xC3\xAFve \xC2\xAB\x6F\x75i\xC2\xBB 3\xC2\xBD \xE2\x80\x93 \xE2\x80\xA2 \xE2\x82\xAC";
  EXPECT_EQ(ScriptBytes::of(text), 0);
}

TEST(ScriptBytes, EachScriptSetsItsClass) {
  EXPECT_TRUE(ScriptBytes::mayHoldRtl(ScriptBytes::of(u(0x05D0))));      // Hebrew alef
  EXPECT_TRUE(ScriptBytes::mayHoldArabic(ScriptBytes::of(u(0x0628))));   // Arabic beh
  EXPECT_TRUE(ScriptBytes::mayHoldIndic(ScriptBytes::of(u(0x0915))));    // Devanagari ka
  EXPECT_TRUE(ScriptBytes::mayHoldMyanmar(ScriptBytes::of(u(0x1000))));  // Myanmar ka
  EXPECT_TRUE(ScriptBytes::mayHoldMyanmar(ScriptBytes::of(u(0xA9E0))));  // Myanmar Extended-B
  EXPECT_TRUE(ScriptBytes::mayHoldControl(ScriptBytes::of(u(0x200F))));  // RLM
  EXPECT_TRUE(ScriptBytes::mayHoldControl(ScriptBytes::of(u(0x2067))));  // RLI
  EXPECT_TRUE(ScriptBytes::mayHoldControl(ScriptBytes::of(u(0x061C))));  // ALM
  EXPECT_TRUE(ScriptBytes::mayHoldRtl(ScriptBytes::of(u(0xFB1D))));      // a Hebrew presentation form
  // An E2 the token ends before its tail: joined to the next token, the two may make a control.
  EXPECT_TRUE(ScriptBytes::mayHoldControl(ScriptBytes::of("x\xE2")));
  EXPECT_TRUE(ScriptBytes::mayHoldControl(ScriptBytes::of("x\xE2\x80")));
}
