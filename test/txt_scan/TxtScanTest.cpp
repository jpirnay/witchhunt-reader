// The pass over a plain text file (TxtScan): spines, titles, paragraph shape, language, and the counts of what is not
// text. Every scan here runs with the bytes in chunks of 1, 7 and 4096, and must come out the same.
#include <Epub/LanguageTag.h>
#include <IndicScripts.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "TxtScan.h"

namespace {

struct Spine {
  uint32_t begin, end;
  std::string title;
  TxtLevel level = TxtLevel::None;
  bool operator==(const Spine&) const = default;
};

struct Scanned {
  std::vector<Spine> spines;
  TxtScanResult result;
};

class Collect final : public TextScanSink {
 public:
  bool onHeading(const TextHeading& heading) override {
    EXPECT_FALSE(titled) << "a TXT has one heading a spine";
    titled = true;
    offset = heading.offset;
    next.title = heading.title;
    next.level = static_cast<TxtLevel>(static_cast<int>(TxtLevel::Book) - heading.rank);
    return true;
  }
  bool onSpine(const TextSpine& spine) override {
    EXPECT_EQ(spine.state, titled ? kTxtTitled : kTxtUntitled);
    if (titled) {
      EXPECT_EQ(offset, spine.begin);
    }
    next.begin = spine.begin;
    next.end = spine.end;
    spines.push_back(next);
    next = {};
    titled = false;
    return spines.size() < stopAt;
  }
  std::vector<Spine> spines;
  size_t stopAt = SIZE_MAX;

 private:
  Spine next{};
  bool titled = false;
  uint32_t offset = 0;
};

Scanned scanInChunks(const std::string& text, const size_t chunk) {
  Collect sink;
  const auto scan = std::make_unique<TxtScan>(sink);
  const auto* data = reinterpret_cast<const uint8_t*>(text.data());
  for (size_t at = 0; at < text.size(); at += chunk) {
    EXPECT_TRUE(scan->feed(data + at, std::min(chunk, text.size() - at)));
  }
  EXPECT_TRUE(scan->finish());
  return {sink.spines, scan->result()};
}

Scanned scan(const std::string& text) {
  const Scanned whole = scanInChunks(text, 4096);
  for (const size_t chunk : {1, 7}) {
    const Scanned other = scanInChunks(text, chunk);
    EXPECT_EQ(other.spines, whole.spines) << "chunks of " << chunk;
    EXPECT_EQ(other.result.shape, whole.result.shape) << chunk;
    EXPECT_STREQ(other.result.language, whole.result.language) << chunk;
    EXPECT_EQ(other.result.badSequences, whole.result.badSequences) << chunk;
    EXPECT_EQ(other.result.nulBytes, whole.result.nulBytes) << chunk;
    EXPECT_EQ(other.result.utf16Bom, whole.result.utf16Bom) << chunk;
    EXPECT_EQ(other.result.lineColumns, whole.result.lineColumns) << chunk;
  }
  EXPECT_EQ(whole.result.spines, whole.spines.size());
  // They follow each other from the first byte.
  uint32_t at = 0;
  for (const Spine& spine : whole.spines) {
    EXPECT_EQ(spine.begin, at);
    EXPECT_GT(spine.end, spine.begin);
    at = spine.end;
  }
  EXPECT_LE(at, text.size());
  return whole;
}

std::vector<std::string> titles(const Scanned& scanned) {
  std::vector<std::string> out;
  for (const Spine& spine : scanned.spines) out.push_back(spine.title);
  return out;
}

using Titles = std::vector<std::string>;

std::string repeat(const std::string& text, const int times) {
  std::string out;
  for (int i = 0; i < times; ++i) out += text;
  return out;
}

// --- spines at headings ---------------------------------------------------------------------------------------------

TEST(TxtScan, AFileWithoutHeadingsIsOneSpine) {
  const std::string text = "Alpha\nBravo\n";
  EXPECT_EQ(scan(text).spines, (std::vector<Spine>{{0, 11, ""}}));
}

TEST(TxtScan, AnEmptyFileHasNone) {
  EXPECT_TRUE(scan("").spines.empty());
  EXPECT_TRUE(scan("\xEF\xBB\xBF").spines.empty());
  EXPECT_TRUE(scan(" \r\n\n　\n").spines.empty());
}

TEST(TxtScan, ASpineBeginsAtEachHeading) {
  const std::string text = "書名\n第一章 雨\n內文\n第二章 雪\n內文";
  const Scanned scanned = scan(text);
  EXPECT_EQ(titles(scanned), (Titles{"", "第一章 雨", "第二章 雪"}));
  EXPECT_EQ(scanned.spines[1].begin, text.find("第一章"));
  EXPECT_EQ(scanned.spines[2].begin, text.find("第二章"));
  EXPECT_EQ(scanned.spines[2].end, text.size());
}

TEST(TxtScan, ASpineTellsItsHeadingsLevel) {
  const Scanned scanned = scan("序\n文\n第一部\n第一卷\n第一章\n" + repeat("內文內文\n", 6000) + "第二章\n內文\n");
  using enum TxtLevel;
  std::vector<TxtLevel> levels;
  for (const Spine& spine : scanned.spines) levels.push_back(spine.level);
  // The third part of the first chapter's text is a spine of its own, and has no heading.
  EXPECT_EQ(levels, (std::vector<TxtLevel>{Chapter, Part, Volume, Chapter, None, Chapter}));
}

TEST(TxtScan, BlankLinesBeforeTheFirstHeadingGoWithIt) {
  const Scanned scanned = scan("\xEF\xBB\xBF\n　\n第一章\n內文\n");
  EXPECT_EQ(titles(scanned), Titles{"第一章"});
  EXPECT_EQ(scanned.spines[0].begin, 0U);
}

TEST(TxtScan, AVolumeAndItsChapterAreTwoSpines) {
  EXPECT_EQ(titles(scan("第一卷 甲\n\n第一章 乙\n內文\n第二章 丙\n內文\n")),
            (Titles{"第一卷 甲", "第一章 乙", "第二章 丙"}));
  EXPECT_EQ(titles(scan("第一部\n第一卷\n第一章\n內文\n")), (Titles{"第一部", "第一卷", "第一章"}));
}

TEST(TxtScan, APartAVolumeAChapterAndASectionAreSpines) {
  EXPECT_EQ(titles(scan("第一篇\n第一章\n第一节\n內文\n")), (Titles{"第一篇", "第一章", "第一节"}));
  EXPECT_EQ(titles(scan("Book I\nPart 1\nChapter 1\nIt rained.\n")), (Titles{"Book I", "Part 1", "Chapter 1"}));
  EXPECT_EQ(titles(scan("第一部\n第一卷\n第一章\n第一節\n內文\n")), (Titles{"第一部", "第一卷", "第一章", "第一節"}));
}

TEST(TxtScan, AHeadingEndsTheFile) { EXPECT_EQ(titles(scan("內文\n第一章")), (Titles{"", "第一章"})); }

// --- a contents list ------------------------------------------------------------------------------------------------

std::string contents(const int chapters) {
  std::string out;
  for (int i = 1; i <= chapters; ++i) out += "第" + std::to_string(i) + "章\n";
  return out;
}

TEST(TxtScan, AContentsListIsNoRunOfChapters) {
  for (const int chapters : {3, 4, 50}) {
    // Text after the list: its last line passes for a chapter, a known limit.
    const Scanned preface = scan("目錄\n" + contents(chapters) + "本書講的是雨。\n第1章\n內文\n");
    EXPECT_EQ(titles(preface), (Titles{"", "第" + std::to_string(chapters) + "章", "第1章"})) << chapters;

    const Scanned chapter = scan("目錄\n" + contents(chapters) + "第1章\n內文\n第2章\n內文\n");
    EXPECT_EQ(titles(chapter), (Titles{"", "第1章", "第2章"})) << chapters;

    const Scanned volume = scan(contents(chapters) + "第一卷\n第1章\n內文\n");
    EXPECT_EQ(titles(volume), (Titles{"", "第一卷", "第1章"})) << chapters;

    const Scanned part = scan(contents(chapters) + "第一部\n第一卷\n第1章\n內文\n");
    EXPECT_EQ(titles(part), (Titles{"", "第一部", "第一卷", "第1章"})) << chapters;
  }
}

// --- spines by size -------------------------------------------------------------------------------------------------

TEST(TxtScan, ALongChapterEndsWithTheLineThatFillsIt) {
  const std::string line = repeat("雨", 33) + "\n";  // 100 bytes
  const std::string text = "第一章\n" + repeat(line, 1500) + "第二章\n內文\n";
  const Scanned scanned = scan(text);
  EXPECT_EQ(titles(scanned), (Titles{"第一章", "", "", "第二章"}));
  // 10 bytes of heading, then the first line end past 64 KB.
  EXPECT_EQ(scanned.spines[0].end, 10U + 656 * 100);
  EXPECT_EQ(text[scanned.spines[0].end - 1], '\n');
  EXPECT_EQ(scanned.spines[1].end - scanned.spines[1].begin, 656U * 100);
}

TEST(TxtScan, AContentsListOfOver64KIsCutToo) {
  const Scanned scanned = scan(contents(12000) + "第1章\n內文\n");
  EXPECT_GT(scanned.spines.size(), 2U);
  for (const Spine& spine : scanned.spines) EXPECT_LE(spine.end - spine.begin, TxtScan::kSpineBytes + 100);
  EXPECT_EQ(scanned.spines.back().title, "第1章");
  EXPECT_EQ(scanned.spines.front().title, "");
}

TEST(TxtScan, ALineWithoutEndIsCutBetweenCharacters) {
  const std::string text = "ab" + repeat("雨", 70000);  // 210 KB
  const Scanned scanned = scan(text);
  ASSERT_EQ(scanned.spines.size(), 2U);
  EXPECT_GE(scanned.spines[0].end, TxtScan::kSpineHardBytes + TxtScan::kWordBytes);
  EXPECT_LT(scanned.spines[0].end, TxtScan::kSpineHardBytes + TxtScan::kWordBytes + 4);
  EXPECT_EQ((scanned.spines[0].end - 2) % 3, 0U);
  EXPECT_EQ(scanned.spines[1].end, text.size());
}

// A file saved without its line ends: a word cut in two reads as two, on two pages.
TEST(TxtScan, ATextWithoutLineEndsIsCutBetweenWords) {
  std::string text;
  while (text.size() < 3 * TxtScan::kSpineHardBytes) text += "words and longer ones ";
  const Scanned scanned = scan(text);
  ASSERT_GE(scanned.spines.size(), 3u);
  for (size_t i = 1; i < scanned.spines.size(); ++i) {
    const uint32_t begin = scanned.spines[i].begin;
    EXPECT_EQ(scanned.spines[i - 1].end, begin);
    EXPECT_EQ(text[begin - 1], ' ') << "spine " << i << " starts inside \"" << text.substr(begin - 6, 12) << '"';
    EXPECT_NE(text[begin], ' ');
    EXPECT_GE(begin - scanned.spines[i - 1].begin, TxtScan::kSpineHardBytes);
    EXPECT_LT(begin - scanned.spines[i - 1].begin, TxtScan::kSpineHardBytes + 8);
  }
}

// The rest of a cut line is a spine of its own whatever it starts with, and none when it is blank.
TEST(TxtScan, TheRestOfACutLine) {
  const std::string head(TxtScan::kSpineHardBytes + TxtScan::kWordBytes, 'a');
  EXPECT_EQ(scan(head + "\n").spines.size(), 1U);
  EXPECT_EQ(scan(head + "   \n").spines.size(), 1U);
  EXPECT_EQ(scan(head + "   b\n").spines.size(), 2U);
  EXPECT_EQ(titles(scan(head + "b\n第一章\n內文")), (Titles{"", "", "第一章"}));
}

TEST(TxtScan, ABlankStretchOfALongLineIsNoSpine) {
  const std::string text = std::string(TxtScan::kSpineHardBytes, 'a') + std::string(300000, ' ');
  EXPECT_EQ(scan(text).spines.size(), 1U);
  const Scanned resumed = scan(text + "b\n");
  EXPECT_EQ(resumed.spines.size(), 2U);
  EXPECT_EQ(resumed.spines[1].begin, text.size()) << "the blanks stay behind the text before them";
  EXPECT_EQ(resumed.spines[1].end, text.size() + 1);
}

// Headings still held back when their text turns out to be one endless line: they are spines before it is cut.
TEST(TxtScan, HeadingsBeforeALineWithoutEnd) {
  const Scanned scanned = scan("內文\n第一卷\n第一章\n" + std::string(300000, 'a') + "\n第二章\n內文\n");
  EXPECT_EQ(titles(scanned), (Titles{"", "第一卷", "第一章", "", "", "第二章"}));
}

// Files put together at random: scan() checks that the spines follow each other whatever the chunks, and here that no
// text is left behind them.
TEST(TxtScan, NoTextIsLostInAnyMixture) {
  std::minstd_rand random(1207);
  const auto below = [&random](const uint32_t n) { return static_cast<uint32_t>(random() % n); };
  const std::vector<std::string> pieces = {
      "第一卷\n", "第一章\n", "第二章 雨\r\n", "Chapter 4\r",        "內文\n", "\n", "　　", "It rained.\n", "\r", "雨",
      "a",        " ",        "\xE9\x9B",      std::string(1, '\0'),
  };
  for (int file = 0; file < 150; ++file) {
    std::string text;
    for (uint32_t i = below(40); i > 0; --i) {
      const std::string& piece = pieces[below(static_cast<uint32_t>(pieces.size()))];
      // Now and then enough of one to pass a cut.
      text += below(25) == 0 ? repeat(piece, static_cast<int>(200000 / piece.size())) : piece;
    }
    const Scanned scanned = scan(text);
    const size_t end = scanned.spines.empty() ? 0 : scanned.spines.back().end;
    EXPECT_EQ(text.find_first_not_of(std::string("\0 \r\n\xE3\x80", 6), end), std::string::npos) << "file " << file;
    if (HasFailure()) break;
  }
}

TEST(TxtScan, PaddingAfterTheTextIsLeftOut) {
  for (const char pad : {'\0', ' ', '\n'}) {
    const Scanned scanned = scan("第一章\n內文" + std::string(1000000, pad));
    EXPECT_EQ(scanned.spines, (std::vector<Spine>{{0, 16, "第一章", TxtLevel::Chapter}})) << int{pad};
  }
}

// --- line ends ------------------------------------------------------------------------------------------------------

TEST(TxtScan, EveryLineEndEndsALine) {
  for (const std::string& end : {std::string("\n"), std::string("\r\n"), std::string("\r")}) {
    const std::string text = "內文" + end + "第一章" + end + "內文" + end + end + "第二章" + end + "內文";
    const Scanned scanned = scan(text);
    EXPECT_EQ(titles(scanned), (Titles{"", "第一章", "第二章"})) << end.size();
    EXPECT_EQ(scanned.spines[1].begin, text.find("第一章"));
    EXPECT_EQ(scanned.spines[2].begin, text.find("第二章"));
  }
  EXPECT_EQ(scan("第一章\r").spines, (std::vector<Spine>{{0, 9, "第一章", TxtLevel::Chapter}}));
}

// --- the shape ------------------------------------------------------------------------------------------------------

TEST(TxtScan, LinesOfOneWidthAreWrapped) {
  const std::string paragraph = repeat(std::string(70, 'a') + "\n", 5) + "end.\n\n";
  EXPECT_EQ(scan(repeat(paragraph, 10)).result.shape, TxtShape::Wrapped);
  EXPECT_EQ(scan(repeat(paragraph, 10)).result.lineColumns, 70);
  const std::string chinese = "　　" + repeat("雨", 33) + "\n" + repeat(repeat("雨", 35) + "\n", 3) + "完。\n";
  EXPECT_EQ(scan(repeat(chinese, 10)).result.shape, TxtShape::Wrapped);
}

TEST(TxtScan, LinesOfAnyWidthAreParagraphs) {
  std::string novel;
  for (int i = 0; i < 60; ++i) novel += repeat("雨", 5 + i % 40) + "\n";
  EXPECT_EQ(scan(novel).result.shape, TxtShape::Lines);
  // Long lines of one width are paragraphs all the same.
  EXPECT_EQ(scan(repeat(repeat("雨", 55) + "\n", 60)).result.shape, TxtShape::Lines);
}

// Verse is as even as wrapped prose. Run together, it would be spoiled.
TEST(TxtScan, VerseIsLines) {
  EXPECT_EQ(scan(repeat("春眠不覺曉，處處聞啼鳥。\n", 24)).result.shape, TxtShape::Lines);
  EXPECT_EQ(scan(repeat("白日依山盡黃河入海流，欲窮千里目更上一層樓。\n", 24)).result.shape, TxtShape::Lines);
  EXPECT_EQ(scan(repeat("Shall I compare thee to a summer's day of May?\n", 28)).result.shape, TxtShape::Lines);
}

TEST(TxtScan, AFewLinesAreParagraphs) {
  const std::string line = std::string(70, 'a') + "\n";
  EXPECT_EQ(scan(repeat(line, 19)).result.shape, TxtShape::Lines);
  EXPECT_EQ(scan(repeat(line, 20)).result.shape, TxtShape::Wrapped);
}

// --- the language ---------------------------------------------------------------------------------------------------

TEST(TxtScan, Language) {
  EXPECT_STREQ(scan("這是他們說的話，沒有什麼關係。").result.language, "zh-Hant");
  EXPECT_STREQ(scan("这是他们说的话，没有什么关系。").result.language, "zh-Hans");
  EXPECT_STREQ(scan("山中下雨").result.language, "zh");
  EXPECT_STREQ(scan("雨が降っていた。彼は傘を持たない。").result.language, "ja");
  EXPECT_STREQ(scan("비가 내리고 있었다. 그는 雨傘이 없다.").result.language, "ko");
  EXPECT_STREQ(scan("It was raining. 雨").result.language, "");
  EXPECT_STREQ(scan("Шёл дождь.").result.language, "");
  EXPECT_STREQ(scan("123").result.language, "");
  // A word weighs as much as a character.
  EXPECT_STREQ(scan("這是他們說的話\n" + repeat("licence\n", 10)).result.language, "zh-Hant");
  EXPECT_STREQ(scan("這是他們說的話\n" + repeat("licence\n", 20)).result.language, "");
}

// A poem can do without all of the common characters that tell the two scripts apart. Taken for Simplified, it showed
// boxes for every character the Simplified font does not have.
TEST(TxtScan, AShortTraditionalTextIsNotSimplified) {
  EXPECT_STREQ(scan("床前明月光，疑是地上霜。\n舉頭望明月，低頭思故鄉。\n").result.language, "zh-Hant");
  EXPECT_STREQ(scan("千山鳥飛絕，萬徑人蹤滅。\n孤舟簑笠翁，獨釣寒江雪。\n").result.language, "zh-Hant");
  EXPECT_STREQ(scan("皇后飛燕").result.language, "zh-Hant") << "an empress is written the same in both";
  // The same poems in Simplified, and one that is written alike in both.
  EXPECT_STREQ(scan("床前明月光，疑是地上霜。\n举头望明月，低头思故乡。\n").result.language, "zh");
  EXPECT_STREQ(scan("千山鸟飞绝，万径人踪灭。\n孤舟蓑笠翁，独钓寒江雪。\n").result.language, "zh");
  EXPECT_STREQ(scan("山高月小，水落石出。").result.language, "zh");
}

TEST(TxtScan, LanguagesOfOtherScripts) {
  EXPECT_STREQ(scan("ירד גשם כל הלילה.").result.language, "he");
  EXPECT_STREQ(scan("יָרַד גֶּשֶׁם").result.language, "he");
  EXPECT_STREQ(scan("كان المطر ينزل.").result.language, "und-Arab");
  EXPECT_STREQ(scan("باران می\u200Cبارید.").result.language, "und-Arab");
  EXPECT_STREQ(scan("रात भर बारिश हुई ।").result.language, "hi");
  EXPECT_STREQ(scan("সারা রাত বৃষ্টি হলো ।").result.language, "bn");
  EXPECT_STREQ(scan("বৃষ্টি । । ।").result.language, "bn") << "the full stop is in the Devanagari block";
  EXPECT_STREQ(scan("ਸਾਰੀ ਰਾਤ ਮੀਂਹ ਪਿਆ").result.language, "pa");
  EXPECT_STREQ(scan("આખી રાત વરસાદ").result.language, "gu");
  EXPECT_STREQ(scan("ରାତି ବର୍ଷା").result.language, "or");
  EXPECT_STREQ(scan("இரவு மழை").result.language, "ta");
  EXPECT_STREQ(scan("రాత్రి వర్షం").result.language, "te");
  EXPECT_STREQ(scan("ರಾತ್ರಿ ಮಳೆ").result.language, "kn");
  EXPECT_STREQ(scan("രാത്രി മഴ").result.language, "ml");
  EXPECT_STREQ(scan("රෑ වැස්ස").result.language, "si");
  EXPECT_STREQ(scan("တစ်ညလုံး မိုးရွာတယ်။").result.language, "my");
  EXPECT_STREQ(scan("Всю ночь шёл дождь.").result.language, "");
  EXPECT_STREQ(scan("ฝนตกทั้งคืน").result.language, "");

  // A licence in English takes nothing away, a word in passing gives nothing.
  EXPECT_STREQ(scan("ירד גשם כל הלילה\n" + repeat("licence\n", 9)).result.language, "he");
  EXPECT_STREQ(scan("ירד גשם כל הלילה\n" + repeat("licence\n", 10)).result.language, "");
  EXPECT_STREQ(scan("Shalom, שלום, is a word for peace.").result.language, "");
  // Burmese is weighed by its consonants: here ten in one run of letters.
  EXPECT_STREQ(scan("ကခဂဃငစဆဇဈည\n" + repeat("licence\n", 20)).result.language, "my");
  // A joiner is inside its word: four words, of thirteen.
  EXPECT_STREQ(
      scan("می\u200Cبارید می\u200Cبارید می\u200Cبارید می\u200Cبارید\n" + repeat("licence\n", 10)).result.language, "");
  // Of two, the one there is more of.
  EXPECT_STREQ(scan("山中下雨 ירד גשם כל הלילה חזק").result.language, "he");
  EXPECT_STREQ(scan("山中下雨了 ירד גשם").result.language, "zh");
}

// The font and the direction hang on these (SdCardFontSystem::setReaderLanguage, TypographyProfile::forLanguage).
TEST(TxtScan, TheLayoutKnowsTheLanguages) {
  EXPECT_TRUE(language_tag::isHebrewScript(scan("גשם").result.language));
  EXPECT_TRUE(language_tag::isArabicScript(scan("مطر").result.language));
  EXPECT_TRUE(language_tag::isMyanmarScript(scan("မိုး").result.language));
  for (const indic::ScriptInfo& script : indic::SCRIPTS) {
    std::string ka(3, '\0');
    txtEncode(script.probe, ka.data());
    EXPECT_EQ(language_tag::indicScriptOf(scan(ka).result.language), &script) << script.name;
  }
}

TEST(TxtScan, VowelMarksTakeNoColumn) {
  const std::string pointed = "יָרַד";  // three letters
  EXPECT_EQ(scan(repeat(repeat(pointed + " ", 17) + "\n", 40)).result.shape, TxtShape::Wrapped);
  EXPECT_EQ(scan(repeat(repeat(pointed + " ", 17) + "\n", 40)).result.lineColumns, 67);
  EXPECT_EQ(txtColumns(0x064E), 0) << "an Arabic fatha";
  EXPECT_EQ(txtColumns(0x0301), 0) << "a combining acute";
  EXPECT_EQ(txtColumns(0x05BE), 1) << "a maqaf, which is no mark";
}

TEST(TxtScan, TheLanguageIsThatOfTheFirst64K) {
  EXPECT_STREQ(scan(std::string(65536, 'a') + "\n" + repeat("這們說", 40000)).result.language, "");
}

// --- what is not text -----------------------------------------------------------------------------------------------

TEST(TxtScan, BadSequencesAreCounted) {
  EXPECT_EQ(scan("雨雪").result.badSequences, 0U);
  EXPECT_EQ(scan("a\xFF"
                 "b\xE9\x9B"
                 "c\x80")
                .result.badSequences,
            3U);
  EXPECT_EQ(scan("a\xE9\x9B").result.badSequences, 1U) << "cut by the end";
  EXPECT_EQ(scan("\xC0\x80").result.badSequences, 2U) << "an overlong NUL";
  EXPECT_EQ(scan("\xED\xA0\x80").result.badSequences, 3U) << "a surrogate";
  EXPECT_EQ(scan("\xF4\x90\x80\x80").result.badSequences, 4U) << "past U+10FFFF";
  EXPECT_EQ(scan("\xF0\xA0\x80\x80").result.badSequences, 0U);
  // 第一章 in GBK.
  EXPECT_GT(scan("\xB5\xDA\xD2\xBB\xD5\xC2\n").result.badSequences, 2U);
}

TEST(TxtScan, Utf16IsToldByItsMark) {
  EXPECT_TRUE(scan(std::string("\xFF\xFE\x31\x00", 4)).result.utf16Bom);
  EXPECT_TRUE(scan(std::string("\xFE\xFF\x00\x31", 4)).result.utf16Bom);
  EXPECT_FALSE(scan("\xEF\xBB\xBF"
                    "1")
                   .result.utf16Bom);
  EXPECT_EQ(scan(std::string("a\0b\0c", 5)).result.nulBytes, 2U);
}

// A download that broke off can end in them. They say nothing about the text before.
TEST(TxtScan, NulsAfterTheLastTextAreNotCounted) {
  const std::string padding(5000, '\0');
  EXPECT_EQ(scan("Rain.\n" + padding).result.nulBytes, 0U);
  EXPECT_EQ(scan("Rain.\n" + padding + "\n \n" + padding).result.nulBytes, 0U);
  EXPECT_EQ(scan("Rain.\n" + padding + "Snow.\n" + padding).result.nulBytes, 5000U);
  EXPECT_EQ(scan(padding + "\n").result.nulBytes, 5000U) << "no text at all";
}

// What the bad bytes are measured against: with the padding in it, a text in another encoding would pass.
TEST(TxtScan, TheTextEndsBeforeThePadding) {
  const std::string padding(5000, '\0');
  EXPECT_EQ(scan("Rain.\n" + padding + "\n \n").result.textBytes, 5U);
  EXPECT_EQ(scan(padding + "Rain." + padding).result.textBytes, 5005U);
  EXPECT_EQ(scan(padding + "\n").result.textBytes, 5000U) << "no text at all";
}

TEST(TxtScan, TheSinkStopsIt) {
  const std::string text = "第一章\n內文\n第二章\n內文\n第三章\n內文\n";
  Collect sink;
  sink.stopAt = 1;
  TxtScan stopped(sink);
  EXPECT_FALSE(stopped.feed(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
  EXPECT_FALSE(stopped.finish());
  EXPECT_EQ(sink.spines.size(), 1U);
}

}  // namespace
