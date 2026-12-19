#include <gtest/gtest.h>

#include "TxtChapterRules.h"

TEST(TxtChapterRules, RecognizesChineseChapterAndVolumeHeadings) {
  std::string title;
  EXPECT_TRUE(txt_chapters::heading("第一章 初入江湖", title));
  EXPECT_EQ("第一章 初入江湖", title);
  EXPECT_TRUE(txt_chapters::heading("第十二回 风云再起", title));
  EXPECT_TRUE(txt_chapters::heading("卷一", title));
  EXPECT_TRUE(txt_chapters::heading("楔子", title));
  EXPECT_TRUE(txt_chapters::heading("序章", title));
}

TEST(TxtChapterRules, RecognizesEnglishAndNumberedHeadings) {
  std::string title;
  EXPECT_TRUE(txt_chapters::heading("CHAPTER 12: Arrival", title));
  EXPECT_TRUE(txt_chapters::heading("3. The Crossing", title));
  EXPECT_TRUE(txt_chapters::heading("一、初见", title));
}

TEST(TxtChapterRules, TrimsWhitespaceAndRejectsOrdinaryProse) {
  std::string title;
  EXPECT_TRUE(txt_chapters::heading("  Chapter 1  ", title));
  EXPECT_EQ("Chapter 1", title);
  EXPECT_FALSE(txt_chapters::heading("这是第一章发生的事情", title));
  EXPECT_FALSE(txt_chapters::heading("Chapter of the book", title));
  EXPECT_FALSE(txt_chapters::heading(std::string(121, 'x'), title));
}
