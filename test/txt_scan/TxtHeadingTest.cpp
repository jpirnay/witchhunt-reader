// Which lines of a plain text file are chapter headings (txtHeading), and their levels.
#include <gtest/gtest.h>

#include <string>

#include "TxtHeading.h"

namespace {

struct Case {
  const char* line;
  TxtLevel level;
};
using enum TxtLevel;

TEST(TxtHeading, Headings) {
  constexpr Case kCases[] = {
      {"第十二章", Chapter},
      {"第12章 雨", Chapter},
      {"第１２章", Chapter},
      {"第 十 章 雨", Chapter},
      {"第12章空屋", Chapter},
      {"第一百二十回　標題", Chapter},
      {"第三节", Section},
      {"第三節：雨", Section},
      {"第四話", Chapter},
      {"第四话 雨", Chapter},
      {"第二幕", Chapter},
      {"第一折", Chapter},
      {"第一則　介之推火封妒婦", Chapter},
      {"第一卷", Volume},
      {"第三集（上）", Volume},
      {"第二篇", Volume},
      {"第一部", Part},
      {"第5章 你是誰？", Chapter},
      {"第35章 明證（全書完）", Chapter},
      {"序章", Chapter},
      {"序", Chapter},
      {"楔子 雨夜", Chapter},
      {"后记", Chapter},
      {"番外（一）", Chapter},
      {"番外1", Chapter},
      {"PROLOGUE", Chapter},
      {"Epilogue: After", Chapter},
      {"Chapter 4", Chapter},
      {"chapter iv", Chapter},
      {"CHAPTER IV. The Rabbit Sends in a Little Bill", Chapter},
      {"Chapter 1 The Boy", Chapter},
      {"Chapter 1 - The Beginning", Chapter},
      {"Chapter 3 — Rain", Chapter},
      {"Chapter 3 (Rain)", Chapter},
      {"Chapter 3 ‘Rain’", Chapter},
      {"Chapter 5 Émile", Chapter},
      {"Chapter 6 雨", Chapter},
      {"Chapter 1.5 Rain", Chapter},
      {"Chapter 7—The End", Chapter},
      {"Chapter 4: the boy", Chapter},
      {"Chapter XIV", Chapter},
      {"Chapter I.]", Chapter},
      {"Chapter XLIX", Chapter},
      {"part mcmxcix", Part},
      {"番外篇", Chapter},
      {"番外篇 雨", Chapter},
      {"第一章\u00A0雨", Chapter},
      {"第一章\u2003雨", Chapter},
      {"第3話「雨」", Chapter},
      {"第三回『雨』", Chapter},
      {"Book II", Book},
      {"PART 2: The Road", Part},
      {"제3화", Chapter},
      {"제 1 장", Chapter},
      {"제12장. 비", Chapter},
  };
  for (const Case& c : kCases) {
    const TxtHeading heading = txtHeading(c.line);
    EXPECT_EQ(heading.level, c.level) << c.line;
    EXPECT_EQ(heading.title, c.line);
  }
}

TEST(TxtHeading, NotHeadings) {
  for (const char* line : {
           "",
           " \t　",
           "\xEF\xBB\xBF",
           "第",
           "第章",
           "第十二",
           "第一次見面",
           "第一回合發出的",
           "第三回合，齊夏出了「石頭」",
           "第二回了．",
           "第二部分",
           "第一章說的那件事。",
           "第一章、",
           "番外篇幅很長",
           "序列號",
           "前言不搭後語",
           "Chapter",
           "Chapter one",
           "Chapter 1 was the longest.",
           "Chapters 1",
           "Chapter 5 était long",
           "Part of the",
           "Book I will read",
           "Bookends",
           "Book Mild",
           "Chapter Did",
           "Book Mix",
           "Chapter IIII",
           "Chapter VX",
           "Chapter IIX",
           "part I—though I say it who should not—was glad",
           "part I. he said",
           "제3장에서",
           "他說第一章",
       }) {
    EXPECT_EQ(txtHeading(line).level, None) << line;
    EXPECT_TRUE(txtHeading(line).title.empty()) << line;
  }
}

// 章 may be followed by anything, for 第12章空屋: a line of text that begins so and ends without a full stop passes.
TEST(TxtHeading, KnownLimits) {
  EXPECT_EQ(txtHeading("第一章裡說過這件事").level, Chapter);
  EXPECT_EQ(txtHeading("第一章，他走了").level, Chapter);
}

TEST(TxtHeading, TheSpaceAroundItIsNotInTheTitle) {
  EXPECT_EQ(txtHeading("\xEF\xBB\xBF　　第一章　雨 \t\r").title, "第一章　雨");
}

TEST(TxtHeading, SpaceBeforeItIsOfAnyKind) {
  for (const char* space : {"\u00A0", "\u2003", "　", "\t", "\u00A0 \u2003"}) {
    EXPECT_EQ(txtHeading(std::string(space) + "第一章 雨").title, "第一章 雨");
  }
}

TEST(TxtHeading, SpaceInsideATitleIsOne) {
  const auto title = [](const std::string& text) {
    std::string out(text.size(), '\0');
    out.resize(txtTitle(text, out.data()));
    return out;
  };
  EXPECT_EQ(title("第一則      介之推火封妒婦"), "第一則 介之推火封妒婦");
  EXPECT_EQ(title("第一回　　甄士隱夢幻識通靈　 賈雨村風塵懷閨秀"), "第一回 甄士隱夢幻識通靈 賈雨村風塵懷閨秀");
  EXPECT_EQ(title("Chapter 1\t\tThe Boy"), "Chapter 1 The Boy");
  EXPECT_EQ(title("第一章"), "第一章");
  EXPECT_EQ(title(""), "");
}

TEST(TxtHeading, ALineOfOver80ColumnsIsText) {
  std::string cjk = "第一章";
  for (int i = 0; i < 37; ++i) cjk += "雨";
  EXPECT_EQ(txtHeading(cjk).level, Chapter) << "40 characters, 80 columns";
  EXPECT_EQ(txtHeading(cjk + "　　").level, Chapter) << "space at the end is not counted";
  EXPECT_EQ(txtHeading(cjk + "a").level, None);
  const std::string latin = "Chapter 1 " + std::string(70, 'A');
  EXPECT_EQ(txtHeading(latin).level, Chapter);
  EXPECT_EQ(txtHeading(latin + "A").level, None);
}

// The view may end inside a character: nothing past it is read.
TEST(TxtHeading, ACutCharacterIsNotReadPast) {
  const std::string line = "第一章雨";
  for (size_t length = 0; length <= line.size(); ++length) {
    const std::string exact = line.substr(0, length);
    EXPECT_EQ(txtHeading(std::string_view(line.data(), length)).level, txtHeading(exact).level) << length;
  }
}

TEST(TxtHeading, Columns) {
  EXPECT_EQ(txtColumns('a'), 1);
  EXPECT_EQ(txtColumns(U'é'), 1);
  EXPECT_EQ(txtColumns(U'“'), 1);
  EXPECT_EQ(txtColumns(U'…'), 1);
  EXPECT_EQ(txtColumns(U'雨'), 2);
  EXPECT_EQ(txtColumns(U'　'), 2);
  EXPECT_EQ(txtColumns(U'，'), 2);
  EXPECT_EQ(txtColumns(U'한'), 2);
}

TEST(TxtHeading, Encode) {
  for (const uint32_t cp : {0x41U, 0xE9U, 0x96E8U, 0x20000U}) {
    char out[4];
    const std::string encoded(out, txtEncode(cp, out));
    const std::string want = cp == 0x41 ? "A" : cp == 0xE9 ? "é" : cp == 0x96E8 ? "雨" : "𠀀";
    EXPECT_EQ(encoded, want);
  }
}

}  // namespace
