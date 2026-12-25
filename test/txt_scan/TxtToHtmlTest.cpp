// A range of a plain text file as HTML (writeTxtHtml). Every conversion runs with reads of 1, 7 and 4096 bytes.
#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

#include "Epub/VisibleText.h"
#include "TxtToHtml.h"

namespace {

class StringPrint final : public Print {
 public:
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    const size_t taken = std::min(size, room - std::min(room, text.size()));
    text.append(reinterpret_cast<const char*>(data), taken);
    return taken;
  }
  std::string text;
  size_t room = SIZE_MAX;
};

struct Source {
  std::string text;
  size_t chunk;
  size_t failAt = SIZE_MAX;
  size_t at = 0;
};

int readSource(void* ctx, uint8_t* buffer, const size_t size) {
  auto& source = *static_cast<Source*>(ctx);
  if (source.at >= source.failAt) return -1;
  const size_t got = std::min({size, source.chunk, source.text.size() - source.at});
  source.text.copy(reinterpret_cast<char*>(buffer), got, source.at);
  source.at += got;
  return static_cast<int>(got);
}

// The body of the document.
std::string html(const std::string& text, const TxtHtmlOptions& options = {}) {
  std::string whole;
  for (const size_t chunk : {4096, 7, 1}) {
    Source source{text, chunk};
    StringPrint out;
    EXPECT_TRUE(writeTxtHtml(readSource, &source, options, out));
    if (whole.empty()) whole = out.text;
    EXPECT_EQ(out.text, whole) << "reads of " << chunk;
  }
  const std::string head = "<html><head><title></title></head><body>\n";
  const std::string foot(kTextHtmlEnd);
  EXPECT_TRUE(whole.starts_with(head)) << whole;
  EXPECT_TRUE(whole.ends_with(foot)) << whole;
  return whole.substr(head.size(), whole.size() - head.size() - foot.size());
}

constexpr TxtHtmlOptions kTitled{TxtShape::Lines, true};
constexpr TxtHtmlOptions kWrapped{TxtShape::Wrapped, false};
constexpr TxtHtmlOptions kWrappedTitled{TxtShape::Wrapped, true};

TEST(TxtToHtml, EachLineIsAParagraph) {
  EXPECT_EQ(html("Alpha\nBravo\n\nCharlie"), "<p>Alpha</p>\n<p>Bravo</p>\n<p>Charlie</p>\n");
  EXPECT_EQ(html(""), "");
  EXPECT_EQ(html(" \n\n"), "");
}

TEST(TxtToHtml, TheFirstLineWithTextIsTheHeading) {
  EXPECT_EQ(html("\n第一章　雨\n第二章\n", kTitled), "<h2>第一章 雨</h2>\n<p>第二章</p>\n");
  EXPECT_EQ(html("第一章\n內文\n", kWrappedTitled), "<h2>第一章</h2>\n<p>內文</p>\n");
}

TEST(TxtToHtml, WrappedLinesAreJoined) {
  EXPECT_EQ(html("one\ntwo\n\nthree\n", kWrapped), "<p>one\ntwo</p>\n<p>three</p>\n");
  EXPECT_EQ(html("one\r\ntwo\r\n\r\nthree\r\n", kWrapped), "<p>one\ntwo</p>\n<p>three</p>\n");
}

TEST(TxtToHtml, AnIndentedLineBeginsAParagraph) {
  EXPECT_EQ(html("　　雨下\n了。\n　　他走\n了。\n", kWrapped), "<p>雨下\n了。</p>\n<p>他走\n了。</p>\n");
  EXPECT_EQ(html("  one\ntwo\n\tthree\n", kWrapped), "<p>one\ntwo</p>\n<p>three</p>\n");
}

// A contents list in a wrapped file is not run together.
TEST(TxtToHtml, AHeadingInAWrappedFileIsAParagraph) {
  EXPECT_EQ(html("one\nChapter 1\nChapter 2\ntwo\n", kWrapped),
            "<p>one</p>\n<p>Chapter 1</p>\n<p>Chapter 2</p>\n<p>two</p>\n");
}

TEST(TxtToHtml, LineEnds) {
  EXPECT_EQ(html("a\rb\r\nc\n\rd"), "<p>a</p>\n<p>b</p>\n<p>c</p>\n<p>d</p>\n");
  EXPECT_EQ(html("a\rb\r\nc", kWrapped), "<p>a\nb\nc</p>\n");
}

TEST(TxtToHtml, SpaceAtTheEndsOfALineGoes) {
  EXPECT_EQ(html(" \tAlpha  bravo 　\n"), "<p>Alpha  bravo</p>\n");
  EXPECT_EQ(html("\xEF\xBB\xBF"
                 "Alpha"),
            "<p>Alpha</p>\n");
}

TEST(TxtToHtml, TheIdeographicSpaceBeforeAParagraphStays) {
  EXPECT_EQ(html("　　雨下了。\n　　\n 　\t　他走了。　\n"), "<p>　　雨下了。</p>\n<p>　　他走了。</p>\n");
  EXPECT_EQ(html("　　第一章\n　　內文\n", kTitled), "<h2>第一章</h2>\n<p>　　內文</p>\n");
  EXPECT_EQ(html("　　雨下\n了。\n", kWrapped), "<p>雨下\n了。</p>\n") << "there it only tells a paragraph's start";
}

TEST(TxtToHtml, MarkupIsText) {
  EXPECT_EQ(html("a < b && c > d <p>"), "<p>a &lt; b &amp;&amp; c &gt; d &lt;p&gt;</p>\n");
}

TEST(TxtToHtml, WhatIsNotText) {
  EXPECT_EQ(html(std::string("a\0b", 3)), "<p>ab</p>\n");
  EXPECT_EQ(html("a\x01"
                 "b\x0C\n\x0C"
                 "c\td"),
            "<p>a b</p>\n<p>c\td</p>\n");
  EXPECT_EQ(html("a\xFF"
                 "b\xE9\x9B"),
            "<p>a�b�</p>\n");
  EXPECT_EQ(html("\xEF\xBF\xBE\xEF\xBF\xBF"), "<p>��</p>\n");
}

TEST(TxtToHtml, ALineLongerThanTheBuffers) {
  const std::string line(10000, 'a');
  EXPECT_EQ(html(line + "\n" + line), "<p>" + line + "</p>\n<p>" + line + "</p>\n");
  EXPECT_EQ(html(line + "\n" + line, kWrapped), "<p>" + line + "\n" + line + "</p>\n");
  EXPECT_EQ(html("a" + std::string(5000, ' ') + "b"), "<p>a" + std::string(32, ' ') + "b</p>\n");
}

// What the section build counts as the text of a document's body.
size_t visibleIn(std::string body) {
  for (size_t at = 0; (at = body.find('<', at)) != std::string::npos;) body.erase(at, body.find('>', at) - at + 1);
  for (const auto& [entity, character] : {std::pair{"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}}) {
    for (size_t at = 0; (at = body.find(entity, at)) != std::string::npos; ++at) {
      body.replace(at, std::string(entity).size(), character);
    }
  }
  return VisibleText::visibleBytes(body.data(), static_cast<int>(body.size()));
}

// Fed up to a byte, the writer tells how much text is before it, less the space it may yet leave out: as much as a
// document that ends there has. Within a character that is the text before the character.
TEST(TxtToHtml, WhereAByteOfTheFileIsInTheText) {
  const std::string text =
      "\xEF\xBB\xBF"
      "第一章　雨 \r\n\n　　a < b && c　\t　d 　\n" +
      std::string("\0x\x01y\xFFz\n", 7) + "  一\n二\r三&　四\n第二章\n" + std::string(300, 'k') + "　" +
      std::string(60, ' ') + "五\n";
  size_t checked = 0;
  for (const TxtHtmlOptions& options : {TxtHtmlOptions{}, kTitled, kWrapped, kWrappedTitled}) {
    uint32_t before = 0;
    for (size_t at = 0; at < text.size(); ++at) {
      const auto byte = static_cast<uint8_t>(text[at]);
      StringPrint out;
      const auto writer = std::make_unique<TxtHtmlWriter>(options, out);
      EXPECT_TRUE(writer->feed(reinterpret_cast<const uint8_t*>(text.data()), at));
      const uint32_t visible = writer->visibleBytes();
      EXPECT_GE(visible, before) << "byte " << at;
      before = visible;
      if ((byte & 0xC0) == 0x80) continue;
      EXPECT_EQ(visible, visibleIn(html(text.substr(0, at), options))) << "byte " << at;
      checked++;
    }
  }
  EXPECT_GT(checked, 1000U);
}

// The TOC and the page call a chapter the same.
TEST(TxtToHtml, TheHeadingReadsAsItsTitle) {
  class Sink final : public TextScanSink {
   public:
    bool onHeading(const TextHeading& heading) override {
      title = heading.title;
      return true;
    }
    bool onSpine(const TextSpine&) override { return true; }
    std::string title;
  };
  for (const std::string& line : {
           std::string("　第一則      介之推 　"),
           std::string("第一章\xEF\xBF\xBE雨\xEF\xBF\xBF"),
           std::string("第一章\x01\u00A0\xFF雨"),
           std::string("第一章\0 \0雨", 15),
       }) {
    Sink sink;
    const auto scan = std::make_unique<TxtScan>(sink);
    scan->feed(reinterpret_cast<const uint8_t*>(line.data()), line.size());
    scan->finish();
    EXPECT_FALSE(sink.title.empty());
    EXPECT_EQ(html(line, kTitled), "<h2>" + sink.title + "</h2>\n");
  }
}

TEST(TxtToHtml, FailuresAreTold) {
  const std::string text(20000, 'a');
  Source unread{text, 4096, 8192};
  StringPrint out;
  EXPECT_FALSE(writeTxtHtml(readSource, &unread, {}, out));
  for (const size_t room : {0, 10, 5000}) {
    Source source{text, 4096};
    StringPrint full;
    full.room = room;
    EXPECT_FALSE(writeTxtHtml(readSource, &source, {}, full)) << room;
  }
}

}  // namespace
