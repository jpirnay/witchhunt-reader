// Which lines of a plain text file are chapter headings (txtHeading), and their levels.
#include <gtest/gtest.h>

#include <string>

#include "TxtHeading.h"

namespace {

struct Case {
  const char* line;
  int level;
};

TEST(TxtHeading, Headings) {
  constexpr Case kCases[] = {
      {"第十二章", 1},
      {"第12章 雨", 1},
      {"第１２章", 1},
      {"第 十 章 雨", 1},
      {"第12章空屋", 1},
      {"第一百二十回　標題", 1},
      {"第三节", 1},
      {"第三節：雨", 1},
      {"第四話", 1},
      {"第四话 雨", 1},
      {"第二幕", 1},
      {"第一折", 1},
      {"第一則　介之推火封妒婦", 1},
      {"第一卷", 2},
      {"第三集（上）", 2},
      {"第二篇", 2},
      {"第一部", 3},
      {"第5章 你是誰？", 1},
      {"第35章 明證（全書完）", 1},
      {"序章", 1},
      {"序", 1},
      {"楔子 雨夜", 1},
      {"后记", 1},
      {"番外（一）", 1},
      {"番外1", 1},
      {"PROLOGUE", 1},
      {"Epilogue: After", 1},
      {"Chapter 4", 1},
      {"chapter iv", 1},
      {"CHAPTER IV. The Rabbit Sends in a Little Bill", 1},
      {"Chapter 1 The Boy", 1},
      {"Chapter 1 - The Beginning", 1},
      {"Chapter 3 — Rain", 1},
      {"Chapter 3 (Rain)", 1},
      {"Chapter 3 ‘Rain’", 1},
      {"Chapter 5 Émile", 1},
      {"Chapter 6 雨", 1},
      {"第3話「雨」", 1},
      {"第三回『雨』", 1},
      {"Book II", 3},
      {"PART 2: The Road", 3},
      {"제3화", 1},
      {"제 1 장", 1},
      {"제12장. 비", 1},
  };
  for (const Case& c : kCases) {
    const TxtHeading heading = txtHeading(c.line);
    EXPECT_EQ(int{heading.level}, c.level) << c.line;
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
           "番外篇",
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
           "제3장에서",
           "他說第一章",
       }) {
    EXPECT_EQ(int{txtHeading(line).level}, 0) << line;
    EXPECT_TRUE(txtHeading(line).title.empty()) << line;
  }
}

// 章 may be followed by anything, for 第12章空屋: a line of text that begins so and ends without a full stop passes.
TEST(TxtHeading, KnownLimits) {
  EXPECT_EQ(int{txtHeading("第一章裡說過這件事").level}, 1);
  EXPECT_EQ(int{txtHeading("第一章，他走了").level}, 1);
}

TEST(TxtHeading, TheSpaceAroundItIsNotInTheTitle) {
  EXPECT_EQ(txtHeading("\xEF\xBB\xBF　　第一章　雨 \t\r").title, "第一章　雨");
}

TEST(TxtHeading, ALineOfOver80ColumnsIsText) {
  std::string cjk = "第一章";
  for (int i = 0; i < 37; ++i) cjk += "雨";
  EXPECT_EQ(int{txtHeading(cjk).level}, 1) << "40 characters, 80 columns";
  EXPECT_EQ(int{txtHeading(cjk + "　　").level}, 1) << "space at the end is not counted";
  EXPECT_EQ(int{txtHeading(cjk + "a").level}, 0);
  const std::string latin = "Chapter 1 " + std::string(70, 'A');
  EXPECT_EQ(int{txtHeading(latin).level}, 1);
  EXPECT_EQ(int{txtHeading(latin + "A").level}, 0);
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
