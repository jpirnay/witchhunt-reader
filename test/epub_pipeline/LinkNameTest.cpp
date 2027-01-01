// The name a page keeps for a link (FootnoteEntry::number): the first 31 bytes of its text, which the list of the
// page's links shows and the reader looks for among the page's words, to take a tap on them. It ended inside a
// character wherever the 31st byte did: a broken character in the list. Ended before it, the name is shorter than 31
// bytes and still only the front of the link's last word.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "PlacedChapter.h"
#include "src/activities/reader/PageLinkBoxes.h"

namespace {

struct LinkName : PlacedChapter {
  std::vector<std::string> names;  // of the chapter's links
  std::vector<std::string> taps;   // the words in the box where each takes a tap, none for a link without a box

  void layOut(const std::string& body) {
    names.clear();
    taps.clear();
    const std::vector<SyntheticFile> files = {{"other.xhtml", "application/xhtml+xml", "<html><body/></html>"}};
    const std::string epub = syntheticBook(work, books, body, files, language)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
          std::vector<GfxRenderer::TextDraw> draws;
          renderer.textDraws = &draws;
          page.render(renderer, profile.fontId, 0, 0);
          renderer.textDraws = nullptr;
          struct Box {
            int left, top, right, bottom;
          };
          std::map<size_t, Box> boxes;
          visitPageLinkBoxes(
              renderer, page, page.footnotes, profile.fontId, 0, 0,
              [](void* ctx, const int left, const int top, const int right, const int bottom, const size_t link) {
                static_cast<std::map<size_t, Box>*>(ctx)->emplace(link, Box{left, top, right, bottom});
              },
              &boxes);
          for (size_t i = 0; i < page.footnotes.size(); ++i) {
            names.emplace_back(page.footnotes[i].number);
            std::string words;
            if (const auto box = boxes.find(i); box != boxes.end()) {
              const Box& b = box->second;
              for (const auto& draw : draws) {
                if (draw.x < b.left || draw.x >= b.right || draw.y < b.top || draw.y >= b.bottom) continue;
                words += (words.empty() ? "" : " ") + draw.text;
              }
            }
            taps.push_back(words);
          }
        }));
  }

  // A paragraph with a link of this text, and a short one behind it: a link that is not found keeps every later one of
  // its page from being found.
  void layOutLink(const std::string& text) {
    layOut("<p>See <a href=\"other.xhtml#a\">" + text + "</a> or <a href=\"other.xhtml#b\">7</a>.</p>");
  }
};

using Strings = std::vector<std::string>;

}  // namespace

TEST_F(LinkName, ACyrillicNameEndsAtAWholeLetter) {
  layOutLink("Записки о Шерлоке Холмсе");  // the 31st byte is the first of "е"
  EXPECT_EQ(names, (Strings{"Записки о Шерлок", "7"}));
  EXPECT_EQ(taps, (Strings{"Записки о Шерлоке", "7"}));
}

TEST_F(LinkName, ACjkNameEndsAtAWholeCharacter) {
  layOutLink("第一章中国古代文学史的发展");  // ten characters of three bytes, and one of the next
  EXPECT_EQ(names, (Strings{"第一章中国古代文学史", "7"}));
  EXPECT_EQ(taps, (Strings{"第 一 章 中 国 古 代 文 学 史", "7"}));
  layOutLink("x第一章中国古代文学史的发展");  // none left over
  EXPECT_EQ(names, (Strings{"x第一章中国古代文学史", "7"}));
  layOutLink("xy第一章中国古代文学史的发展");  // two bytes of 史
  EXPECT_EQ(names, (Strings{"xy第一章中国古代文学", "7"}));
  EXPECT_EQ(taps.back(), "7");
}

TEST_F(LinkName, ANameOfFourByteCharactersToo) {
  const std::string clef = "\xF0\x9D\x84\x9E";
  std::string text, name;
  for (int i = 0; i < 9; ++i) text += clef;
  for (int i = 0; i < 7; ++i) name += clef;
  layOutLink(text);
  EXPECT_EQ(names, (Strings{name, "7"}));
  EXPECT_EQ(taps, (Strings{text, "7"}));
}

// As a contents page has it: the dash or the apostrophe is what does not fit.
TEST_F(LinkName, APunctuationMarkThatDoesNotFitIsLeftOut) {
  layOutLink("Chapter 1 \u2013 The Typographer\u2019s Dilemma");
  EXPECT_EQ(names, (Strings{"Chapter 1 \u2013 The Typographer", "7"}));
  EXPECT_EQ(taps, (Strings{"Chapter 1 \u2013 The Typographer\u2019s", "7"}));
}

// A tag inside the link ends a piece of its text, here inside the word that is cut and right behind the cut.
TEST_F(LinkName, NothingBehindTheCutIsAdded) {
  layOutLink("Записки о Шерло<i>ке</i> x");
  EXPECT_EQ(names, (Strings{"Записки о Шерлок", "7"}));
  EXPECT_EQ(taps, (Strings{"Записки о Шерло ке", "7"}));
  layOutLink("Записки о Шерлоке<i> x</i>");
  EXPECT_EQ(names, (Strings{"Записки о Шерлок", "7"}));
}

// The bracket before the cut is not the link's end, and the one that opens there has nothing of its word behind it.
TEST_F(LinkName, ABracketAtTheCutKeepsTheTap) {
  layOutLink("The notes of the editor, [12]\u2013[15]");  // 29 bytes before the dash
  EXPECT_EQ(names, (Strings{"The notes of the editor, [12]", "7"}));
  EXPECT_EQ(taps, (Strings{"The notes of the editor, [12]\u2013", "7"}));
  layOutLink("The notes of the editor, n [12]a");  // 31
  EXPECT_EQ(names, (Strings{"The notes of the editor, n [12]", "7"}));
  EXPECT_EQ(taps, (Strings{"The notes of the editor, n [12]a", "7"}));
  layOutLink("The notes of the one editors [\u00C9tude]");  // 30 with the bracket
  EXPECT_EQ(names, (Strings{"The notes of the one editors [", "7"}));
  EXPECT_EQ(taps, (Strings{"The notes of the one editors", "7"}));
}

// A whole name of 28 to 30 bytes is no front of a longer word: nothing kept the next digit out.
TEST_F(LinkName, AWholeNameIsNotTakenForACutOne) {
  layOut("<p>Примечание к гл 12.</p><p><a href=\"other.xhtml#a\">Примечание к гл 1</a>.</p>");
  ASSERT_EQ(names, (Strings{"Примечание к гл 1"}));
  ASSERT_EQ(names[0].size(), 30u);
  EXPECT_EQ(taps, (Strings{"Примечание к гл 1"}));
}

// Wherever the cut falls in a word, and wherever the layout splits the word.
TEST_F(LinkName, EveryCutKeepsTheTapAtEveryWidth) {
  language = "ru";
  int overTwoLines = 0;
  for (const bool hyphenation : {true, false}) {
    profile.hyphenationEnabled = hyphenation;
    for (int width = 90; width <= 480; width += 15) {
      profile.viewportWidth = static_cast<uint16_t>(width);
      for (const std::string& text :
           {std::string("Достопримечательности города"), std::string("О достопримечательностях города"),
            std::string("Из достопримечательностей"), std::string("Chapter 1, достопримечательности"),
            std::string("Das \u00DCbersetzungsb\u00FCro\u2013Verzeichnis f\u00FCr"),
            std::string("第一章中国古代文学史的发展")}) {
        for (const char* before : {"", "x", "xy", "xy "}) {
          SCOPED_TRACE(std::to_string(width) + (hyphenation ? " hyphenated: " : ": ") + before + text);
          layOutLink(before + text);
          ASSERT_EQ(names.size(), 2u);
          EXPECT_EQ(static_cast<size_t>(utf8SafeTruncateBuffer(names[0].data(), static_cast<int>(names[0].size()))),
                    names[0].size())
              << names[0];
          EXPECT_EQ((before + text).compare(0, names[0].size(), names[0]), 0) << names[0];
          EXPECT_FALSE(taps[0].empty());
          EXPECT_FALSE(taps[1].empty());
          if (taps[0].find("- ") != std::string::npos) ++overTwoLines;
        }
      }
    }
  }
  EXPECT_GT(overTwoLines, 0) << "no word was split";
}
