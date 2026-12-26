// The pass over a Markdown file (MdScan): headings, spines, language; and that a range written alone is what it is in
// the file. Every scan runs with the bytes in chunks of 1, 7 and 4096.
#include <gtest/gtest.h>

#include <memory>
#include <random>
#include <string>
#include <vector>

#include "MdHtmlTestUtil.h"
#include "MdScan.h"

namespace {

struct Heading {
  uint32_t offset;
  int rank;
  std::string title;
  bool operator==(const Heading&) const = default;
};

struct Spine {
  uint32_t begin, end;
  uint16_t state;
  bool operator==(const Spine&) const = default;
};

class Collect final : public TextScanSink {
 public:
  bool onHeading(const TextHeading& heading) override {
    headings.push_back({heading.offset, heading.rank, std::string(heading.title)});
    return true;
  }
  bool onSpine(const TextSpine& spine) override {
    // Every heading since the last spine is in this one.
    for (; counted < headings.size(); ++counted) {
      EXPECT_GE(headings[counted].offset, spine.begin);
      EXPECT_LT(headings[counted].offset, spine.end);
    }
    spines.push_back({spine.begin, spine.end, spine.state});
    return spines.size() < stopAt;
  }
  std::vector<Heading> headings;
  std::vector<Spine> spines;
  size_t counted = 0;
  size_t stopAt = SIZE_MAX;
};

struct Scanned {
  std::vector<Heading> headings;
  std::vector<Spine> spines;
  TextScanResult result;
};

Scanned scanInChunks(const std::string& text, const size_t chunk) {
  Collect sink;
  const auto scan = std::make_unique<MdScan>(sink);
  const auto* data = reinterpret_cast<const uint8_t*>(text.data());
  for (size_t at = 0; at < text.size(); at += chunk) {
    EXPECT_TRUE(scan->feed(data + at, std::min(chunk, text.size() - at)));
  }
  EXPECT_TRUE(scan->finish());
  EXPECT_EQ(sink.counted, sink.headings.size()) << "a heading after the last spine";
  return {sink.headings, sink.spines, scan->result()};
}

Scanned scan(const std::string& text) {
  const Scanned whole = scanInChunks(text, 4096);
  for (const size_t chunk : {1, 7}) {
    const Scanned other = scanInChunks(text, chunk);
    EXPECT_EQ(other.headings, whole.headings) << "chunks of " << chunk;
    EXPECT_EQ(other.spines, whole.spines) << chunk;
    EXPECT_STREQ(other.result.language, whole.result.language) << chunk;
    EXPECT_EQ(other.result.badSequences, whole.result.badSequences) << chunk;
    EXPECT_EQ(other.result.nulBytes, whole.result.nulBytes) << chunk;
    EXPECT_EQ(other.result.utf16Bom, whole.result.utf16Bom) << chunk;
  }
  EXPECT_EQ(whole.result.spines, whole.spines.size());
  uint32_t at = 0;
  for (const Spine& spine : whole.spines) {
    EXPECT_EQ(spine.begin, at);
    EXPECT_GT(spine.end, spine.begin);
    at = spine.end;
  }
  EXPECT_LE(at, text.size());
  return whole;
}

std::string repeat(const std::string& text, const size_t bytes) {
  std::string out;
  while (out.size() < bytes) out += text;
  return out;
}

using Headings = std::vector<Heading>;
using Spines = std::vector<Spine>;

constexpr uint32_t kSoft = MdScan::kSpineBytes;
constexpr uint32_t kHard = MdScan::kSpineHardBytes;

// --- headings -------------------------------------------------------------------------------------------------------

TEST(MdScan, HeadingsOfEveryLevel) {
  EXPECT_EQ(scan("# A **b**\ntext\n### C ###\n").headings, (Headings{{0, 0, "A b"}, {15, 2, "C"}}));
}

TEST(MdScan, WhatOnlyLooksLikeAHeading) {
  EXPECT_TRUE(scan("```sh\n# a\n```\n    # b\n> # c\n- # d\n#e\n#\n# #\n").headings.empty());
}

TEST(MdScan, AHeadingAfterCode) {
  EXPECT_EQ(scan("````\n```\n# a\n````\n# b\n").headings, (Headings{{18, 0, "b"}}));
  EXPECT_EQ(scan("- ```\n  # a\n  ```\n\n# b\n").headings, (Headings{{19, 0, "b"}}));
  EXPECT_EQ(scan("> ```\n> x\n# b\n").headings, (Headings{{10, 0, "b"}}));
}

TEST(MdScan, ALongHeadingIsCut) {
  const Scanned scanned = scan("# " + repeat("字", 3000));
  ASSERT_EQ(scanned.headings.size(), 1u);
  EXPECT_EQ(scanned.headings[0].title, repeat("字", 254)) << "255 bytes, 85 characters";
}

// --- spines ---------------------------------------------------------------------------------------------------------

TEST(MdScan, AFileWithoutAHeadingIsOneSpine) {
  EXPECT_EQ(scan("a\n\nb\n").spines, (Spines{{0, 4, 0}}));
  EXPECT_TRUE(scan("").spines.empty());
  EXPECT_TRUE(scan("\xEF\xBB\xBF \n\n").spines.empty());
}

TEST(MdScan, OnlyTheWidestHeadingStartsOne) {
  EXPECT_EQ(scan("a\n# B\n## C\nd\n# E\n").spines, (Spines{{0, 2, 0}, {2, 13, 0}, {13, 16, 0}}));
}

TEST(MdScan, BlankLinesBeforeTheFirstHeadingGoWithIt) { EXPECT_EQ(scan("\n\n# A\n").spines, (Spines{{0, 5, 0}})); }

TEST(MdScan, ALongSpineIsCutAtABlankLine) {
  const std::string paragraph = std::string(998, 'a') + "\n\n";
  const Scanned scanned = scan(repeat(paragraph, 100000));
  ASSERT_EQ(scanned.spines.size(), 2u);
  EXPECT_EQ(scanned.spines[1].begin, 66000u) << "the first paragraph that begins past the length";
}

TEST(MdScan, ItIsNotCutBeforeALineThatIsSetIn) {
  // The paragraph after the blank line is the item's.
  const std::string text = repeat("a\n", kSoft) + "- item\n\n  its second paragraph\n\nafter\n";
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 2u);
  EXPECT_EQ(scanned.spines[1].begin, text.find("after"));
}

TEST(MdScan, ItIsNotCutInCode) {
  const std::string text = "```\n" + repeat("a\n\n", kSoft) + "```\n\nafter\n";
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 2u);
  EXPECT_EQ(scanned.spines[1].begin, text.find("after"));
}

TEST(MdScan, PastTwiceTheLengthItIsCutAtALineEnd) {
  const std::string text = repeat("0123456789abcde\n", 3 * kHard / 2);
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 2u);
  EXPECT_EQ(scanned.spines[1], (Spine{kHard, static_cast<uint32_t>(text.size()) - 1, 0}));
}

TEST(MdScan, ARangeThatStartsInCodeSaysSo) {
  const std::string text = "~~~~\n" + repeat("# 456789abcde f\n", 3 * kHard / 2) + "~~~~\n# b\n";
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 3u);
  EXPECT_EQ(scanned.spines[0].state, 0);
  EXPECT_TRUE(MdFence::fromState(scanned.spines[1].state).isOpen());
  EXPECT_EQ(scanned.spines[2].state, 0);
  EXPECT_EQ(scanned.headings, (Headings{{static_cast<uint32_t>(text.find("# b")), 0, "b"}}));
}

TEST(MdScan, ALineWithoutAnEndIsCutInIt) {
  const std::string text = repeat("word ", 2 * kHard + 1000);
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 2u);
  EXPECT_GE(scanned.spines[1].begin, kHard);
  EXPECT_LT(scanned.spines[1].begin, kHard + 2 * MdLines::kBytes);
  EXPECT_EQ(scanned.spines[1].begin % 5, 0u) << "after a space";
}

TEST(MdScan, ManyHeadingsAreCutToo) {
  const Scanned scanned = scan(repeat("## a\n", 5 * 300));
  EXPECT_EQ(scanned.headings.size(), 300u);
  EXPECT_EQ(scanned.spines, (Spines{{0, 640, 0}, {640, 1280, 0}, {1280, 1499, 0}}));
}

TEST(MdScan, TheSinkStopsIt) {
  Collect sink;
  sink.stopAt = 2;
  const auto scan = std::make_unique<MdScan>(sink);
  const std::string text = repeat("# a\n", 100);
  EXPECT_FALSE(scan->feed(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
  EXPECT_FALSE(scan->finish());
  EXPECT_EQ(sink.spines.size(), 2u);
}

// --- the file -------------------------------------------------------------------------------------------------------

TEST(MdScan, TheLanguage) {
  EXPECT_STREQ(scan(repeat("雨下了。這個", 600)).result.language, "zh-Hant");
  EXPECT_STREQ(scan(repeat("just words ", 600)).result.language, "");
  EXPECT_STREQ(scan("```\n" + repeat("int a = b;\n", 6000) + "```\n" + repeat("雨下了。這個", 600)).result.language,
               "zh-Hant")
      << "code is in no language";
}

TEST(MdScan, WhatIsNotText) {
  const Scanned scanned = scan(std::string("a\0\0\xFF\xE9z", 6));
  EXPECT_EQ(scanned.result.nulBytes, 2u);
  EXPECT_EQ(scanned.result.badSequences, 2u);
  EXPECT_FALSE(scanned.result.utf16Bom);
  EXPECT_TRUE(scan("\xFF\xFE"
                   "a")
                  .result.utf16Bom);
}

// A download that broke off can end in them. They say nothing about the text before.
TEST(MdScan, NulsAfterTheLastTextAreNotCounted) {
  const std::string padding(5000, '\0');
  EXPECT_EQ(scan("Rain.\n" + padding).result.nulBytes, 0u);
  EXPECT_EQ(scan("Rain.\n" + padding + "\n \n" + padding).result.nulBytes, 0u);
  EXPECT_EQ(scan("Rain.\n" + padding + "Snow.\n" + padding).result.nulBytes, 5000u);
  EXPECT_EQ(scan(padding + "\n").result.nulBytes, 5000u) << "no text at all";
}

// What the bad bytes are measured against: with the padding in it, a text in another encoding would pass.
TEST(MdScan, TheTextEndsBeforeThePadding) {
  const std::string padding(5000, '\0');
  EXPECT_EQ(scan("Rain.\n" + padding + "\n \n").result.textBytes, 5u);
  EXPECT_EQ(scan(padding + "Rain." + padding).result.textBytes, 5005u);
  EXPECT_EQ(scan(padding + "\n").result.textBytes, 5000u) << "no text at all";
}

// --- a range written alone ------------------------------------------------------------------------------------------

std::string withoutTags(const std::string& document) { return md_test::visibleText(document); }

std::vector<uint32_t> namesIn(const std::string& document) {
  std::vector<uint32_t> out;
  for (size_t at = 0; (at = document.find(" id=\"h", at)) != std::string::npos; ++at) {
    out.push_back(static_cast<uint32_t>(std::stoul(document.substr(at + 6, 12))));
  }
  return out;
}

// Each of the file's ranges written alone, one after the other: their text is the file's, and each heading the scan
// found has its name in the range that holds it.
void expectRangesToMakeTheFile(const std::string& text, const bool sameTags) {
  const Scanned scanned = scanInChunks(text, 4096);
  // What follows the last text is in no range.
  const size_t end = scanned.spines.empty() ? 0 : scanned.spines.back().end;
  EXPECT_EQ(withoutTags(md_test::write(text.substr(end), {}, 4096)), "");
  const std::string whole = md_test::write(text.substr(0, end), {}, 4096);
  std::string bodies;
  std::vector<uint32_t> names;
  for (const Spine& spine : scanned.spines) {
    const std::string range = text.substr(spine.begin, spine.end - spine.begin);
    const std::string document = md_test::write(range, {spine.begin, spine.end, spine.state}, 1000);
    bodies += md_test::bodyOf(document);
    for (const uint32_t name : namesIn(document)) {
      EXPECT_GE(name, spine.begin);
      EXPECT_LT(name, spine.end);
      names.push_back(name);
    }
  }
  if (sameTags) {
    EXPECT_EQ(bodies, md_test::bodyOf(whole));
  }
  EXPECT_EQ(withoutTags("<html><body>" + bodies + "</body></html>"), withoutTags(whole));
  // A heading without a title has a name and no entry.
  size_t at = 0;
  for (const Heading& heading : scanned.headings) {
    while (at < names.size() && names[at] < heading.offset) ++at;
    ASSERT_LT(at, names.size()) << heading.title;
    EXPECT_EQ(names[at], heading.offset) << heading.title;
  }
}

std::string randomLine(std::mt19937& random) {
  static const std::vector<std::string> kLines = {"",
                                                  "",
                                                  "",
                                                  "word *it* and `code`",
                                                  "# Top",
                                                  "## Second",
                                                  "### Third ###",
                                                  "- item",
                                                  "  - under",
                                                  "    more",
                                                  "1. one",
                                                  "2. two",
                                                  "> quote",
                                                  ">",
                                                  "> - in",
                                                  "| a | b |",
                                                  "|---|---|",
                                                  "---",
                                                  "- [ ] t",
                                                  "a [link](x) \\",
                                                  "two spaces  ",
                                                  "字與字，",
                                                  "　　雨下了。",
                                                  "* star *",
                                                  "\ttab",
                                                  "a < b & c"};
  return kLines[random() % kLines.size()] + "\n";
}

// Nothing here reaches over a cut: those are at a heading of the widest level.
TEST(MdScan, EveryRangeAloneIsWhatItIsInTheFile) {
  for (uint32_t seed = 0; seed < 200; ++seed) {
    std::mt19937 random(seed);
    std::string text;
    for (int i = 0; i < 120; ++i) {
      if (random() % 12 == 0) {
        const char* const fence = random() % 2 == 0 ? "```" : "~~~~";
        text += std::string(fence) + "x\n";
        for (int line = random() % 6; line > 0; --line) text += randomLine(random);
        if (random() % 8 != 0) text += std::string(fence) + "\n";
      } else {
        text += randomLine(random);
      }
    }
    SCOPED_TRACE("seed " + std::to_string(seed));
    expectRangesToMakeTheFile(text, true);
    if (HasFailure()) return;
  }
}

TEST(MdScan, EveryRangeOfALongFileToo) {
  for (uint32_t seed = 0; seed < 6; ++seed) {
    std::mt19937 random(seed);
    std::string text;
    while (text.size() < 5 * kHard) {
      switch (random() % 40) {
        case 0:  // code longer than a spine
          text += "~~~\n" + repeat("# code " + randomLine(random), kHard + kSoft) + "~~~\n\n";
          break;
        case 1:
          text += repeat("one long line ", kHard + kSoft) + "\n\n";
          break;
        case 2:
          text += "# Top\n\n";
          break;
        default:
          text += "## Second\n\nSome words of *text*,\nand more.\n\n- one\n- two\n\n";
      }
    }
    SCOPED_TRACE("seed " + std::to_string(seed));
    expectRangesToMakeTheFile(text, false);
    if (HasFailure()) return;
  }
}

// Lines longer than the buffer that are not what their first piece looks like.
TEST(MdScan, HeadingsBehindLongLines) {
  const std::string code = "```{ " + repeat("\"key\": 1, ", 5000) + "}```\n";
  const std::string pad(3000, ' ');
  const std::string table = "| a" + pad + "|\n|" + std::string(3000, '-') + "|\n| b" + pad + "|\n";
  for (const std::string& before :
       {code, "text\n" + code, "> " + code, table, std::string(5000, '-') + " text\n", "```\n" + table + "```\n"}) {
    const std::string text = before + "\n# One\n\n" + before + "\n# Two\n";
    const Scanned scanned = scan(text);
    ASSERT_EQ(scanned.headings.size(), 2u) << before.substr(0, 20);
    EXPECT_EQ(scanned.headings[0], (Heading{static_cast<uint32_t>(before.size() + 1), 0, "One"}));
    expectRangesToMakeTheFile(text, true);
  }
}

// Whatever the bytes, the HTML is well-formed and its text is what the writer counted.
TEST(MdScan, RandomBytes) {
  const std::string kMarks = "#*_`~[]()!<>|-+\\ \t\n\n\n1.:&ax";
  for (uint32_t seed = 0; seed < 3000; ++seed) {
    std::mt19937 random(seed);
    std::string text;
    const size_t size = seed % 50 == 0 ? 6000 : 1 + random() % 300;
    while (text.size() < size) {
      text += random() % 16 == 0 ? static_cast<char>(random()) : kMarks[random() % kMarks.size()];
      if (seed % 50 == 0 && random() % 100 == 0) text += std::string(random() % 3000, kMarks[random() % kMarks.size()]);
    }
    SCOPED_TRACE("seed " + std::to_string(seed));
    md_test::StringPrint out;
    const auto writer = std::make_unique<MdHtmlWriter>(TextSpine{}, out);
    EXPECT_TRUE(writer->feed(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
    EXPECT_TRUE(writer->finish());
    EXPECT_EQ(writer->visibleBytes(), withoutTags(out.text).size());
    expectRangesToMakeTheFile(text, false);
    if (HasFailure()) return;
  }
}

// Where a blank line ends every block, the text before it is counted as in the whole file: a saved place is found by
// writing the text up to it.
TEST(MdScan, TheTextBeforeAPlaceIsCountedAsInTheFile) {
  std::mt19937 random(1);
  std::string text;
  for (int i = 0; i < 400; ++i) text += randomLine(random);
  const std::string whole = withoutTags(md_test::write(text, {}, 4096));
  for (size_t at = 0; (at = text.find("\n\n", at)) != std::string::npos; ++at) {
    const std::string before = withoutTags(md_test::write(text.substr(0, at + 2), {}, 4096));
    ASSERT_EQ(before, whole.substr(0, before.size())) << at;
  }
}

}  // namespace
