#include <SaxParser/SaxParser.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "yxml.h"

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

struct Event {
  enum class Type { Start, End, Char, Default };
  Type type;
  std::string name;
  std::string text;
};

struct Collector {
  std::vector<Event> events;

  static void onStart(void* ud, const char* name, const char**) {
    static_cast<Collector*>(ud)->events.push_back({Event::Type::Start, name, {}});
  }
  static void onEnd(void* ud, const char* name) {
    static_cast<Collector*>(ud)->events.push_back({Event::Type::End, name, {}});
  }
  static void onChar(void* ud, const char* s, int len) {
    static_cast<Collector*>(ud)->events.push_back({Event::Type::Char, {}, std::string(s, len)});
  }
  static void onDefault(void* ud, const char* s, int len) {
    static_cast<Collector*>(ud)->events.push_back({Event::Type::Default, {}, std::string(s, len)});
  }
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST(SaxParser, ParseMinimalDocument) {
  const char* xml = "<root><child>hello</child></root>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  ASSERT_EQ(c.events.size(), 5u);
  EXPECT_EQ(c.events[0].type, Event::Type::Start);
  EXPECT_EQ(c.events[0].name, "root");
  EXPECT_EQ(c.events[1].type, Event::Type::Start);
  EXPECT_EQ(c.events[1].name, "child");
  EXPECT_EQ(c.events[2].type, Event::Type::Char);
  EXPECT_EQ(c.events[2].text, "hello");
  EXPECT_EQ(c.events[3].type, Event::Type::End);
  EXPECT_EQ(c.events[3].name, "child");
  EXPECT_EQ(c.events[4].type, Event::Type::End);
  EXPECT_EQ(c.events[4].name, "root");
}

TEST(SaxParser, ParseChunked) {
  const char* xml = "<root><a>foo</a><b>bar</b></root>";
  const size_t len = strlen(xml);

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  // Feed 3 bytes at a time
  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  for (size_t i = 0; i < len; i += 3) {
    const size_t chunk = (i + 3 <= len) ? 3 : (len - i);
    ASSERT_TRUE(p.feed(bytes + i, chunk));
  }
  ASSERT_TRUE(p.finalize());

  int starts = 0, ends = 0, chars = 0;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Start)
      starts++;
    else if (e.type == Event::Type::End)
      ends++;
    else if (e.type == Event::Type::Char)
      chars++;
  }
  EXPECT_EQ(starts, 3);  // root, a, b
  EXPECT_EQ(ends, 3);
  // Text is buffered across feed() calls and only split when the 256-byte char buffer fills, so
  // the 3-byte chunks still deliver each text node in one piece.
  EXPECT_EQ(chars, 2);
}

TEST(SaxParser, EarlyStop) {
  const char* xml = "<root><a/><b/><c/></root>";

  struct StopAfterFirst {
    int startCount = 0;
    SaxParser* parser = nullptr;

    static void onStart(void* ud, const char* /*name*/, const char**) {
      auto* s = static_cast<StopAfterFirst*>(ud);
      s->startCount++;
      if (s->startCount == 2) {
        s->parser->stop();
      }
    }
    static void onEnd(void*, const char*) {}
  };

  StopAfterFirst state;
  SaxParser p;
  ASSERT_TRUE(p.init(&state, StopAfterFirst::onStart, StopAfterFirst::onEnd));
  state.parser = &p;

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  p.feed(bytes, strlen(xml));  // may return false after stop — that's fine

  EXPECT_TRUE(p.isStopped());
  EXPECT_EQ(state.startCount, 2);
}

TEST(SaxParser, ParseError) {
  const char* xml = "<root><unclosed>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  p.feed(bytes, strlen(xml));
  const bool ok = p.finalize();

  EXPECT_FALSE(ok);
  EXPECT_GT(strlen(p.errorString()), 0u);
}

TEST(SaxParser, ByteOffsetAdvances) {
  const char* xml = "<root><child>text</child></root>";

  struct OffsetCapture {
    uint32_t offsetAtChild = 0;
    SaxParser* parser = nullptr;
    bool childSeen = false;

    static void onStart(void* ud, const char* name, const char**) {
      auto* s = static_cast<OffsetCapture*>(ud);
      if (strcmp(name, "child") == 0 && !s->childSeen) {
        s->childSeen = true;
        s->offsetAtChild = s->parser->byteOffset();
      }
    }
    static void onEnd(void*, const char*) {}
  };

  OffsetCapture state;
  SaxParser p;
  ASSERT_TRUE(p.init(&state, OffsetCapture::onStart, OffsetCapture::onEnd));
  state.parser = &p;

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // "<root><child>" is 13 bytes. yxml has no end-of-start-tag token, so the start callback waits
  // for the next token -- the 't' of "text" -- and the offset is the byte after it.
  EXPECT_EQ(state.offsetAtChild, 14u);
}

TEST(SaxParser, HtmlEntityRoutedToDefaultCb) {
  // &nbsp; is not an XML built-in, so the yxml backend must intercept it and
  // route it to defaultCb (mirroring expat's DefaultHandlerExpand).  Without
  // the fix, yxml returns YXML_EREF and feed() returns false.
  const char* xml = "<p>Silo&nbsp;1</p>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, Collector::onDefault));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // defaultCb must have received the raw "&nbsp;" text.
  bool sawEntity = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Default && e.text == "&nbsp;") {
      sawEntity = true;
    }
  }
  EXPECT_TRUE(sawEntity) << "defaultCb was not called with &nbsp;";
}

TEST(SaxParser, HtmlEntitySpanningChunks) {
  // Entity reference split across two feed() calls: first chunk ends inside
  // "&nbs", second chunk starts with "p;".
  const char* xml = "<p>x&nbsp;y</p>";
  const size_t split = 7;  // "<p>x&nb" | "sp;y</p>"

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, Collector::onDefault));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, split));
  ASSERT_TRUE(p.feed(bytes + split, strlen(xml) - split));
  ASSERT_TRUE(p.finalize());

  bool sawEntity = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Default && e.text == "&nbsp;") sawEntity = true;
  }
  EXPECT_TRUE(sawEntity) << "cross-chunk &nbsp; not delivered to defaultCb";
}

namespace {
// What the callbacks of one parse get, as one line: <name attribute=[value]>text{what defaultCb got}</name>.
struct Line {
  std::string out;
  static void onStart(void* ud, const char* name, const char** atts) {
    std::string& out = static_cast<Line*>(ud)->out;
    out += "<" + std::string(name);
    for (; atts[0] != nullptr; atts += 2) out += " " + std::string(atts[0]) + "=[" + atts[1] + "]";
    out += ">";
  }
  static void onEnd(void* ud, const char* name) { static_cast<Line*>(ud)->out += "</" + std::string(name) + ">"; }
  static void onChar(void* ud, const char* s, const int len) { static_cast<Line*>(ud)->out.append(s, len); }
  static void onDefault(void* ud, const char* s, const int len) {
    static_cast<Line*>(ud)->out += "{" + std::string(s, len) + "}";
  }
};

// `resolves`: with a defaultCb, as the chapters' parser has one; the parsers of the contents and the OPF have none.
std::string lineOf(const std::string& doc, const bool resolves) {
  Line line;
  SaxParser p;
  if (!p.init(&line, Line::onStart, Line::onEnd, Line::onChar, resolves ? Line::onDefault : nullptr, resolves)) {
    return "no parser";
  }
  if (!p.feed(reinterpret_cast<const uint8_t*>(doc.data()), doc.size()) || !p.finalize()) line.out += "!error";
  return line.out;
}
}  // namespace

// The start of the tag was reported at the entity, with the attributes read so far, and the entity itself as text.
TEST(SaxParser, AnEntityInAnAttributeIsPartOfItsValue) {
  for (const bool resolves : {true, false}) {
    EXPECT_EQ(lineOf("<p><img alt=\"Caf&eacute; &ldquo;A&rdquo;\" src=\"x.jpg\"/>b</p>", resolves),
              "<p><img alt=[Caf\xC3\xA9 \xE2\x80\x9C"
              "A\xE2\x80\x9D] src=[x.jpg]></img>b</p>");
    EXPECT_EQ(lineOf("<p><a title='a&nbsp;b' href='n.html#e1'>1</a></p>", resolves),
              "<p><a title=[a\xC2\xA0"
              "b] href=[n.html#e1]>1</a></p>");
    // The five of XML and numbers, as before.
    EXPECT_EQ(lineOf("<a t=\"&lt;&amp;&quot;&#233;&#x4E2D;\" h=\"1\">x</a>", resolves),
              "<a t=[<&\"\xC3\xA9\xE4\xB8\xAD] h=[1]>x</a>");
  }
}

// A value is kept up to some length. One with entities is cut where the same value with the characters themselves is,
// and what stands behind it is not lost.
TEST(SaxParser, AnEntityAtTheCutOfALongValueIsCutLikeItsCharacter) {
  for (const size_t limit : {383, 2295}) {
    for (size_t before = limit - 8; before <= limit + 2; ++before) {
      const std::string start = "<a title=\"" + std::string(before, 't');
      const std::string end = "\" href=\"n.html\" id=\"i\">x</a>";
      const std::string twin = lineOf(start + "\xC3\xA9\xE2\x80\xA6&amp;foo;&amp;\xE4\xB8\xAD" + end, true);
      EXPECT_EQ(lineOf(start + "&eacute;&hellip;&foo;&&#x4E2D;" + end, true), twin) << before;
      EXPECT_NE(twin.find(" href=[n.html] id=[i]>x</a>"), std::string::npos) << before;
    }
  }
}

TEST(SaxParser, AnEntityNobodyKnowsStaysAsItIsWritten) {
  EXPECT_EQ(lineOf("<p><a title=\"&foo;\" href=\"h\">t</a>&foo;</p>", true),
            "<p><a title=[&foo;] href=[h]>t</a>{&foo;}</p>");
  EXPECT_EQ(lineOf("<p><a title=\"&foo;\" href=\"h\">t</a>&foo;</p>", false),
            "<p><a title=[&foo;] href=[h]>t</a>&foo;</p>");
}

// It ended the parse, and with it the contents list or the chapter.
TEST(SaxParser, AnAmpersandThatBeginsNoEntityIsOne) {
  for (const bool resolves : {true, false}) {
    EXPECT_EQ(lineOf("<p><a href=\"a?b=1&c=2&d\" id=\"i\">Q&A, AT&T & more && &</a>x</p>", resolves),
              "<p><a href=[a?b=1&c=2&d] id=[i]>Q&A, AT&T & more && &</a>x</p>");
    EXPECT_EQ(lineOf("<p>a&&amp;b&&#65;</p>", resolves), "<p>a&&b&A</p>");
    // Longer than any name.
    EXPECT_EQ(lineOf("<p>&" + std::string(40, 'n') + "; b</p>", resolves), "<p>&" + std::string(40, 'n') + "; b</p>");
  }
}

// Each of these ended the parse. U+E000 to U+E7FD are characters: fonts keep signs of their own there.
TEST(SaxParser, ANumberIsReadHoweverItIsWritten) {
  for (const bool resolves : {true, false}) {
    EXPECT_EQ(lineOf("<p t=\"&#xE000;\">&#xE001;&#59389;</p>", resolves),
              "<p t=[\xEE\x80\x80]>\xEE\x80\x81\xEE\x9F\xBD</p>");
    EXPECT_EQ(lineOf("<p>&#x0001F600;&#00000233;&#XE9;&#x10FFFD;</p>", resolves),
              "<p>\xF0\x9F\x98\x80\xC3\xA9\xC3\xA9\xF4\x8F\xBF\xBD</p>");
    EXPECT_EQ(lineOf("<p>&#60;&#x26;&#0065;</p>", resolves), "<p><&A</p>");
    // No characters: U+FFFD, as in a browser.
    EXPECT_EQ(lineOf("<p>&#0;-&#xD83D;-&#x110000;-&#99999999999999999;</p>", resolves),
              "<p>\xEF\xBF\xBD-\xEF\xBF\xBD-\xEF\xBF\xBD-\xEF\xBF\xBD</p>");
    // Numbers of a Windows PC's characters, as HTML reads them. 129 is none there.
    EXPECT_EQ(lineOf("<p>&#147;It&#146;s&#x94; &#151; &#128;5&#133; &#0159;&#160;&#129;</p>", resolves),
              "<p>\xE2\x80\x9CIt\xE2\x80\x99s\xE2\x80\x9D \xE2\x80\x94 \xE2\x82\xAC"
              "5\xE2\x80\xA6 \xC5\xB8\xC2\xA0\xC2\x81</p>");
    // No numbers.
    EXPECT_EQ(lineOf("<p>&#; &#x; &#12a; &#xyz; &#5</p>", resolves), "<p>&#; &#x; &#12a; &#xyz; &#5</p>");
  }
}

TEST(SaxParser, AParserWithoutAResolverReadsEntitiesInText) {
  EXPECT_EQ(lineOf("<text>Caf&eacute;&nbsp;1 &mdash; 2</text>", false),
            "<text>Caf\xC3\xA9\xC2\xA0"
            "1 \xE2\x80\x94 2</text>");
}

// In a comment or a CDATA section they are not entities. They reached defaultCb, which put them on the page.
TEST(SaxParser, EntitiesInCommentsAndCdataAreLeftAlone) {
  for (const bool resolves : {true, false}) {
    EXPECT_EQ(lineOf("<!-- &nbsp; & --><p>a<!-- &eacute; &foo; R&D --><![CDATA[ &nbsp; & x ]]>b</p>", resolves),
              "<p>a &nbsp; & x b</p>");
  }
}

// Between attributes and around the document they mean nothing. The attributes behind one stay.
TEST(SaxParser, AnEntityWhereNoneCanStandIsPassedOver) {
  EXPECT_EQ(lineOf("&nbsp;<p>a</p>&nbsp;", true), "<p>a</p>");
  EXPECT_EQ(lineOf("<p id=\"1\" &nbsp; class=\"c\">a</p>", true), "<p id=[1] class=[c]>a</p>");
}

// A search shows where in the book a hit is by these bytes, and a font probe ends after so many of them.
TEST(SaxParser, EntitiesDoNotShiftTheBytePosition) {
  const std::string before = "<a t=\"&eacute;&foo;&\">&amp; &nbsp; &hellip; &#233; & c";
  const std::string doc = before + "<b>x</b></a>";
  for (const bool resolves : {true, false}) {
    struct Where {
      SaxParser p;
      uint32_t atB = 0;
    } w;
    ASSERT_TRUE(w.p.init(
        &w,
        [](void* ud, const char* name, const char**) {
          auto* where = static_cast<Where*>(ud);
          if (name[0] == 'b') where->atB = where->p.byteOffset();
        },
        [](void*, const char*) {}, nullptr, resolves ? [](void*, const char*, int) {} : nullptr));
    ASSERT_TRUE(w.p.feed(reinterpret_cast<const uint8_t*>(doc.data()), doc.size()));
    ASSERT_TRUE(w.p.finalize());
    EXPECT_EQ(w.atB, before.size() + strlen("<b>x"));  // reported with the byte after the tag
  }
}

TEST(SaxParser, XmlBuiltinEntitiesPassThrough) {
  // XML built-ins must still be expanded by yxml (not routed to defaultCb).
  const char* xml = "<r>&amp;&lt;&gt;&quot;&apos;</r>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, Collector::onDefault));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // Collect all char data (built-ins are expanded to their characters).
  std::string chars;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Char) chars += e.text;
  }
  EXPECT_EQ(chars, "&<>\"'");

  // None of the built-ins should appear as Default events.
  for (const auto& e : c.events) {
    EXPECT_NE(e.type, Event::Type::Default) << "built-in entity reached defaultCb: " << e.text;
  }

  // Without a charCb the expansions are dropped, and still none of them reaches defaultCb.
  Collector noChars;
  SaxParser q;
  ASSERT_TRUE(q.init(&noChars, Collector::onStart, Collector::onEnd, nullptr, Collector::onDefault));
  ASSERT_TRUE(q.feed(bytes, strlen(xml)));
  ASSERT_TRUE(q.finalize());
  ASSERT_EQ(noChars.events.size(), 2u);
  EXPECT_EQ(noChars.events[0].type, Event::Type::Start);
  EXPECT_EQ(noChars.events[1].type, Event::Type::End);
}

TEST(SaxParser, TruncationFlagsClearForWellSizedDoc) {
  const char* xml = "<root><child a=\"1\" b=\"2\">text</child></root>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // A small, well-formed document stays within every fixed capacity.
  EXPECT_EQ(p.truncationFlags(), 0u);
}

// The attributes of a document's first element, and what the parser says was cut.
struct FirstTag {
  std::vector<std::pair<std::string, std::string>> atts;
  uint32_t cut = 0;

  explicit FirstTag(const std::string& xml, const size_t step = std::string::npos, const bool html = false) {
    SaxParser p;
    if (!p.init(this, onStart, [](void*, const char*) {}, nullptr, nullptr, html)) return;
    for (size_t i = 0; i < xml.size(); i += std::min(step, xml.size() - i)) {
      const size_t n = std::min(step, xml.size() - i);
      EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml.data()) + i, n));
    }
    EXPECT_TRUE(p.finalize());
    cut = p.truncationFlags();
  }

  [[nodiscard]] std::string operator[](const std::string& name) const {
    for (const auto& [n, v] : atts) {
      if (n == name) return v;
    }
    return "(none)";
  }

  static void onStart(void* ud, const char*, const char** atts) {
    auto& self = *static_cast<FirstTag*>(ud);
    if (!self.atts.empty()) return;
    for (int i = 0; atts[i]; i += 2) self.atts.emplace_back(atts[i], atts[i + 1]);
  }
};

TEST(SaxParser, TruncationFlagsReportMaxAttrs) {
  // 17 attributes, one more than kMaxAttrs (16): the last one is dropped, and the flag says so.
  std::string xml = "<e";
  for (int i = 1; i <= 17; ++i) xml += " a" + std::to_string(i) + "='" + std::to_string(i) + "'";
  const FirstTag tag(xml + "/>");
  EXPECT_EQ(tag.atts.size(), 16u);
  EXPECT_EQ(tag["a16"], "16");
  EXPECT_EQ(tag.cut, SaxParser::kTruncMaxAttrs);
}

// A file name in a book is percent-encoded: 9 bytes a Chinese character, 6 a Cyrillic letter. Cut at 383 bytes, it
// named no file of the book, and the chapter did not open.
TEST(SaxParser, ALongFileNameIsNotCut) {
  std::string name;
  while (name.size() < 255 * 9) name += "%E4%B8%AD";
  const std::string xml = "<item id='c1' href='" + name + "' media-type='application/xhtml+xml'/>";
  for (const size_t step : {std::string::npos, size_t{1}, size_t{100}}) {
    const FirstTag tag(xml, step);
    EXPECT_EQ(tag["id"], "c1");
    EXPECT_EQ(tag["href"], name) << "in steps of " << step;
    EXPECT_EQ(tag["media-type"], "application/xhtml+xml");
    EXPECT_EQ(tag.cut, 0u);
  }
}

// Only an address may be longer than 383 bytes. The chapter parser copies the others into strings and keeps the styles
// and classes it has seen, so what they can take has to stay as small as it was.
TEST(SaxParser, OnlyAnAddressMayBeLong) {
  const std::string blob(6000, 'x');
  for (const char* const name : {"src", "href", "xlink:href", "full-path", "URI", "template"}) {
    const FirstTag tag("<e " + std::string(name) + "='" + blob + "'/>");
    EXPECT_EQ(tag[name], blob.substr(0, 255 * 9)) << name;
    EXPECT_EQ(tag.cut, SaxParser::kTruncAttrValue);
  }
  for (const char* const name : {"style", "class", "id", "title", "alt", "aria-label", "content", "srcset"}) {
    const FirstTag tag("<e " + std::string(name) + "='" + blob + "'/>");
    EXPECT_EQ(tag[name], blob.substr(0, 383)) << name;
    EXPECT_EQ(tag.cut, SaxParser::kTruncAttrValue);
  }
}

// What an address takes beyond its share leaves enough for the attributes after it.
TEST(SaxParser, OverlongValuesAreCutAndLeaveTheOthersWhole) {
  const std::string blob(6000, 'x');
  const std::string share(383, 'y');
  const FirstTag tag("<image href='" + blob + "' style='" + blob + "' xlink:href='" + share + "' alt='" + share +
                     "' class='c' id='i'/>");
  EXPECT_EQ(tag["href"], blob.substr(0, 255 * 9));
  EXPECT_EQ(tag["style"], blob.substr(0, 383));
  EXPECT_EQ(tag["xlink:href"], share);
  EXPECT_EQ(tag["alt"], share);
  EXPECT_EQ(tag["class"], "c");
  EXPECT_EQ(tag["id"], "i");
  EXPECT_EQ(tag.cut, SaxParser::kTruncAttrValue);
}

// As many values as there are places, each far too long: every name arrives, every value is the start of its own.
TEST(SaxParser, ATagThatFillsTheTableStaysInIt) {
  std::vector<std::string> names = {"src", "href", "xlink:href", "full-path", "URI", "template"};
  while (names.size() < 16) names.push_back("a" + std::to_string(names.size()));
  std::string xml = "<e";
  for (int i = 0; i < 16; ++i) xml += " " + names[i] + "='" + std::string(5000, static_cast<char>('a' + i)) + "'";
  const FirstTag tag(xml + "/>");
  ASSERT_EQ(tag.atts.size(), 16u);
  for (int i = 0; i < 16; ++i) {
    const std::string& v = tag.atts[i].second;
    EXPECT_EQ(tag.atts[i].first, names[i]);
    EXPECT_EQ(v, std::string(v.size(), static_cast<char>('a' + i)));
  }
  EXPECT_EQ(tag.cut, SaxParser::kTruncAttrValue);
}

// A page saved from the web can have a dozen data- attributes before a picture's address. Nothing here reads them.
TEST(SaxParser, DataAttributesTakeNoPlace) {
  std::string xml = "<img";
  for (int i = 0; i < 20; ++i) xml += " data-a" + std::to_string(i) + "='" + std::string(500, 'd') + "'";
  xml += " src='p.jpg' aria-label='A picture' DATA-LAST='1' alt='words'/>";
  for (const size_t step : {std::string::npos, size_t{1}, size_t{7}}) {
    const FirstTag tag(xml, step, /*html=*/true);
    const std::vector<std::pair<std::string, std::string>> kept = {
        {"src", "p.jpg"}, {"aria-label", "A picture"}, {"alt", "words"}};
    EXPECT_EQ(tag.atts, kept) << "in steps of " << step;
    EXPECT_EQ(tag.cut, 0u) << "nothing that anyone reads was cut";
  }
}

// Nesting past kMaxDepth (64) flattens the tree instead of shifting it. Before this, the 65th
// level's push was skipped but its callbacks still fired, so every later endCb named the wrong
// element and the innermost closes got no endCb at all (memory audit 2026-09, F5/R4). Now the
// excess elements are simply not reported -- no start, no end -- and their text reaches the
// deepest reported ancestor; the reported events stay a well-formed tree.
TEST(SaxParser, OverDeepNestingIsFlattenedNotShifted) {
  constexpr int kDepth = 70;  // six levels past kMaxDepth
  std::string xml;
  for (int i = 0; i < kDepth; ++i) xml += "<d" + std::to_string(i) + ">";
  xml += "deep text";
  for (int i = kDepth - 1; i >= 0; --i) xml += "</d" + std::to_string(i) + ">";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));
  const auto* bytes = reinterpret_cast<const uint8_t*>(xml.data());
  ASSERT_TRUE(p.feed(bytes, xml.size()));
  ASSERT_TRUE(p.finalize());
  EXPECT_TRUE(p.truncationFlags() & SaxParser::kTruncMaxDepth);

  // Exactly the first 64 levels are reported, opened and closed in order, with the text
  // attributed to the deepest reported element.
  std::vector<std::string> opened, closed;
  std::string text;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Start) opened.push_back(e.name);
    if (e.type == Event::Type::End) closed.push_back(e.name);
    if (e.type == Event::Type::Char) text += e.text;
  }
  ASSERT_EQ(opened.size(), 64u);
  ASSERT_EQ(closed.size(), 64u);
  for (int i = 0; i < 64; ++i) {
    EXPECT_EQ(opened[i], "d" + std::to_string(i));
    EXPECT_EQ(closed[i], "d" + std::to_string(63 - i)) << "end tag " << i << " names the wrong element";
  }
  EXPECT_EQ(text, "deep text");
  // Start/end pairs interleave as a proper tree: the last start precedes the first end.
  size_t lastStart = 0, firstEnd = c.events.size();
  for (size_t i = 0; i < c.events.size(); ++i) {
    if (c.events[i].type == Event::Type::Start) lastStart = i;
    if (c.events[i].type == Event::Type::End && i < firstEnd) firstEnd = i;
  }
  EXPECT_LT(lastStart, firstEnd);
}

// ---------------------------------------------------------------------------
// HTML void-element repair
//
// Real-world EPUB/OPDS content frequently uses HTML-style void elements
// (<br>, <hr>, ...) without the XML-required self-closing slash. yxml is a
// strict well-formed-XML engine, so without repair these fail the parse the
// same way expat did. The pre-processor in SaxParserYxml.cpp turns "<br>"
// into "<br/>" before yxml ever sees it.
// ---------------------------------------------------------------------------

TEST(SaxParser, UnclosedBrIsAutoClosed) {
  const char* xml = "<p>Hello<br>World</p>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  ASSERT_EQ(c.events.size(), 6u);
  EXPECT_EQ(c.events[0].name, "p");
  EXPECT_EQ(c.events[1].text, "Hello");
  EXPECT_EQ(c.events[2].type, Event::Type::Start);
  EXPECT_EQ(c.events[2].name, "br");
  EXPECT_EQ(c.events[3].type, Event::Type::End);
  EXPECT_EQ(c.events[3].name, "br");
  EXPECT_EQ(c.events[4].text, "World");
  EXPECT_EQ(c.events[5].name, "p");

  EXPECT_TRUE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

TEST(SaxParser, UnclosedHrWithAttributeIsAutoClosed) {
  const char* xml = "<div>Section<hr class=\"sep\">Next</div>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  bool sawHrStart = false, sawHrEnd = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Start && e.name == "hr") sawHrStart = true;
    if (e.type == Event::Type::End && e.name == "hr") sawHrEnd = true;
  }
  EXPECT_TRUE(sawHrStart);
  EXPECT_TRUE(sawHrEnd);
  EXPECT_TRUE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

TEST(SaxParser, UnclosedVoidTagIsCaseInsensitive) {
  const char* xml = "<p>Hello<BR>World</p>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  EXPECT_TRUE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

TEST(SaxParser, AlreadySelfClosedVoidTagDoesNotSetRepairFlag) {
  const char* xml = "<p>Hello<br/>World</p>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  EXPECT_FALSE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

TEST(SaxParser, VoidTagRepairIgnoresGreaterThanInAttributeValue) {
  // A '>' inside a quoted attribute value must not be mistaken for the tag
  // terminator that would trigger (or skip) the self-close injection.
  const char* xml = "<p title=\"a>b\">text<br>x</p>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  bool sawBrEnd = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::End && e.name == "br") sawBrEnd = true;
  }
  EXPECT_TRUE(sawBrEnd);
}

TEST(SaxParser, AnUnclosedNonVoidElementKeepsItsContent) {
  // Repair is scoped to known HTML void elements; an unrelated unclosed
  // element (<span>) is not self-closed: it holds what follows, and ends with
  // the element around it. With Errors::Stop it is a genuine parse error.
  const char* xml = "<p>Hello<span>World</p>";
  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));
  EXPECT_TRUE(p.feed(bytes, strlen(xml)));
  EXPECT_TRUE(p.finalize());
  EXPECT_EQ(p.truncationFlags(), static_cast<uint32_t>(SaxParser::kMarkupRepaired));
  ASSERT_EQ(c.events.size(), 6u);
  EXPECT_EQ(c.events[2].name, "span");
  EXPECT_EQ(c.events[3].text, "World");
  EXPECT_EQ(c.events[4].type, Event::Type::End);
  EXPECT_EQ(c.events[4].name, "span");
  EXPECT_EQ(c.events[5].name, "p");

  SaxParser strict;
  ASSERT_TRUE(strict.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr,
                          /*htmlVoidTagRepair=*/true, SaxParser::Profile::Full, SaxParser::Errors::Stop));
  strict.feed(bytes, strlen(xml));
  EXPECT_FALSE(strict.finalize());
}

TEST(SaxParser, UnclosedVoidTagSplitAcrossChunks) {
  // Split the feed right in the middle of "<br>" to make sure the tag-scan
  // state machine survives a chunk boundary mid-tag.
  const char* xml = "<p>Hello<br>World</p>";
  const size_t split = 10;  // "<p>Hello<b" | "r>World</p>"

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, split));
  ASSERT_TRUE(p.feed(bytes + split, strlen(xml) - split));
  ASSERT_TRUE(p.finalize());

  bool sawBrEnd = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::End && e.name == "br") sawBrEnd = true;
  }
  EXPECT_TRUE(sawBrEnd);
  EXPECT_TRUE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

TEST(SaxParser, PairedMetaParsesWhenRepairDisabled) {
  // EPUB3 OPF metadata pairs <meta> with a real end tag:
  //   <meta refines="#t" property="title-type">main</meta>
  // With repair enabled that opening tag would be self-closed, turning the
  // real </meta> into a mismatched close and killing the whole OPF parse
  // (book fails to open). Strict-XML parsers therefore init with repair off
  // (the default) — this must parse cleanly.
  const char* xml = "<package><metadata><meta refines=\"#t\" property=\"title-type\">main</meta></metadata></package>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  bool sawMetaStart = false, sawMetaEnd = false, sawText = false;
  for (const auto& e : c.events) {
    if (e.type == Event::Type::Start && e.name == "meta") sawMetaStart = true;
    if (e.type == Event::Type::End && e.name == "meta") sawMetaEnd = true;
    if (e.type == Event::Type::Char && e.text == "main") sawText = true;
  }
  EXPECT_TRUE(sawMetaStart);
  EXPECT_TRUE(sawMetaEnd);
  EXPECT_TRUE(sawText);
  EXPECT_FALSE(p.truncationFlags() & SaxParser::kVoidTagRepaired);
}

// ---------------------------------------------------------------------------
// Void elements that the document ALSO closes explicitly
//
// XHTML 1.1 requires a void element to either self-close or be paired, so
// converters targeting it emit "<meta ...></meta>". Repairing the start tag into
// "<meta ... />" leaves that end tag closing nothing, which aborts the parse --
// issue #157, where every content file of a FictionBook->XHTML book began
// <meta ...></meta><link ...></link> and the book would not open on any spine.
// ---------------------------------------------------------------------------

TEST(SaxParser, PairedVoidElementEndTagIsDropped) {
  const char* xml = "<html><head><meta charset=\"UTF-8\"></meta><title>T</title></head></html>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // Exactly one start/end pair for meta -- the synthesized one; the source's own
  // </meta> must not surface as a second end event.
  int metaStarts = 0;
  int metaEnds = 0;
  for (const auto& e : c.events) {
    if (e.name != "meta") continue;
    if (e.type == Event::Type::Start) ++metaStarts;
    if (e.type == Event::Type::End) ++metaEnds;
  }
  EXPECT_EQ(metaStarts, 1);
  EXPECT_EQ(metaEnds, 1);
}

// The head shape from issue_157.epub, reduced: paired <meta> and <link>, both on
// one line, with a real element between and after.
TEST(SaxParser, Issue157HeadWithPairedMetaAndLinkParses) {
  const char* xml =
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
      "<meta http-equiv=\"content-type\" content=\"text/xhtml; charset=UTF-8\"></meta>"
      "<title>Chapter</title>"
      "<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"></link>"
      "<link rel=\"stylesheet\" type=\"text/css\" href=\"unicode_fonts.css\"></link>"
      "</head><body><p>Body text</p></body></html>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  // The body must survive: before the fix the parse died in <head> and no
  // content ever reached the renderer.
  bool sawBodyText = false;
  for (const auto& e : c.events) {
    if (e.text == "Body text") sawBodyText = true;
  }
  EXPECT_TRUE(sawBodyText);
}

TEST(SaxParser, PairedVoidEndTagToleratesWhitespaceBetween) {
  const char* xml = "<head><meta charset=\"UTF-8\">\n  </meta><title>T</title></head>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  int metaEnds = 0;
  for (const auto& e : c.events) {
    if (e.name == "meta" && e.type == Event::Type::End) ++metaEnds;
  }
  EXPECT_EQ(metaEnds, 1);
}

// Suppression must be exact: a DIFFERENT tag following a self-close is replayed
// intact, not swallowed. This is the regression that a naive "skip the next end
// tag" implementation would introduce.
TEST(SaxParser, NonMatchingTagAfterSelfCloseIsReplayed) {
  const char* xml = "<div><br><span>kept</span></div>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  bool sawSpanStart = false;
  bool sawSpanEnd = false;
  bool sawText = false;
  for (const auto& e : c.events) {
    if (e.name == "span" && e.type == Event::Type::Start) sawSpanStart = true;
    if (e.name == "span" && e.type == Event::Type::End) sawSpanEnd = true;
    if (e.text == "kept") sawText = true;
  }
  EXPECT_TRUE(sawSpanStart);
  EXPECT_TRUE(sawSpanEnd);
  EXPECT_TRUE(sawText);
}

// Two void elements of the same name in a row: the second start tag must not be
// mistaken for the first's end tag.
TEST(SaxParser, ConsecutiveSameNameVoidElementsBothSurvive) {
  const char* xml = "<head><meta name=\"a\"><meta name=\"b\"></head>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  int metaStarts = 0;
  for (const auto& e : c.events) {
    if (e.name == "meta" && e.type == Event::Type::Start) ++metaStarts;
  }
  EXPECT_EQ(metaStarts, 2);
}

// The candidate end tag split across feed() chunks — the reason it is buffered in
// the impl rather than decided byte-by-byte.
TEST(SaxParser, PairedVoidEndTagSplitAcrossFeeds) {
  const std::string xml = "<head><meta charset=\"UTF-8\"></meta><title>T</title></head>";
  const size_t split = xml.find("</meta>") + 3;  // mid end-tag

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml.data());
  ASSERT_TRUE(p.feed(bytes, split));
  ASSERT_TRUE(p.feed(bytes + split, xml.size() - split));
  ASSERT_TRUE(p.finalize());

  int metaEnds = 0;
  bool sawTitle = false;
  for (const auto& e : c.events) {
    if (e.name == "meta" && e.type == Event::Type::End) ++metaEnds;
    if (e.name == "title" && e.type == Event::Type::Start) sawTitle = true;
  }
  EXPECT_EQ(metaEnds, 1);
  EXPECT_TRUE(sawTitle);
}

// Not a meta/link special case: EVERY void element breaks the same way when the
// document pairs it. In issue_157.epub the counts across 69 content files were
// </br> 640, </link> 138, </img> 87, </meta> 69 -- so <br></br>, once written off
// in this file as "essentially never emitted by real tools", was the single most
// common form, and </img> meant even a repaired <head> would have died in <body>.
TEST(SaxParser, PairedBrAndImgInBodyAreDropped) {
  const char* xml =
      "<body><p>One<br></br>Two</p>"
      "<p><img src=\"i.png\" alt=\"a\"></img>after</p></body>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml);
  ASSERT_TRUE(p.feed(bytes, strlen(xml)));
  ASSERT_TRUE(p.finalize());

  int brStarts = 0, brEnds = 0, imgStarts = 0, imgEnds = 0;
  bool sawTwo = false, sawAfter = false;
  for (const auto& e : c.events) {
    if (e.name == "br") (e.type == Event::Type::Start ? brStarts : brEnds)++;
    if (e.name == "img") (e.type == Event::Type::Start ? imgStarts : imgEnds)++;
    if (e.text == "Two") sawTwo = true;
    if (e.text == "after") sawAfter = true;
  }
  EXPECT_EQ(brStarts, 1);
  EXPECT_EQ(brEnds, 1);
  EXPECT_EQ(imgStarts, 1);
  EXPECT_EQ(imgEnds, 1);
  // Content after each paired void element must survive.
  EXPECT_TRUE(sawTwo);
  EXPECT_TRUE(sawAfter);
}

// ---------------------------------------------------------------------------
// Trailing data after the root element (crosspoint-reader#3134)
// ---------------------------------------------------------------------------

TEST(SaxParser, TrailingPaddingBytesAfterRootAreIgnored) {
  // Real EPUBs carry padding bytes after </html>. Every callback must still fire,
  // the parse must succeed, and the repair must be reported.
  const std::string xml = std::string("<html><body>hello</body></html>") + std::string(3, '\x05');

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml.data());
  EXPECT_TRUE(p.feed(bytes, xml.size()));
  EXPECT_TRUE(p.finalize());
  EXPECT_TRUE(p.truncationFlags() & SaxParser::kTrailingDataIgnored);

  ASSERT_EQ(c.events.size(), 5u);
  EXPECT_EQ(c.events[2].text, "hello");
  EXPECT_EQ(c.events[4].type, Event::Type::End);
  EXPECT_EQ(c.events[4].name, "html");
}

TEST(SaxParser, TrailingDataToleranceAppliesToStrictParsers) {
  // The latch is the root element close, not a tag name, so the strict-XML
  // parsers (OPF, NCX, container, page-map, OPDS) get the same tolerance.
  const std::string xml = std::string("<package><metadata/></package>") + std::string(2, '\x02');

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));

  const auto* bytes = reinterpret_cast<const uint8_t*>(xml.data());
  EXPECT_TRUE(p.feed(bytes, xml.size()));
  EXPECT_TRUE(p.finalize());
  EXPECT_TRUE(p.truncationFlags() & SaxParser::kTrailingDataIgnored);
  EXPECT_TRUE(p.isStopped());
}

TEST(SaxParser, TrailingDataInASeparateFeedIsIgnored) {
  // The padding usually arrives in the last chunk of the streamed spine, after
  // the chunk that closed the root — and every later chunk must be a no-op too.
  const char* doc = "<html><body>hi</body></html>";
  const char* pad = "\x10\x10\x10";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  ASSERT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(doc), strlen(doc)));
  const size_t eventsAtRootClose = c.events.size();
  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(pad), strlen(pad)));
  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(pad), strlen(pad)));
  EXPECT_TRUE(p.finalize());

  EXPECT_EQ(c.events.size(), eventsAtRootClose);  // no callbacks after the root closed
}

TEST(SaxParser, MalformedMarkupBeforeRootCloseIsNoTrailingData) {
  // The tolerance must not swallow a real error inside the document: the same
  // class of syntax error one tag earlier is corruption, not trailing junk. What
  // follows it is still read, and with Errors::Stop it fails the parse.
  const char* xml = "<html><body>hello</body></wrong><p>after</p></html>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));
  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  EXPECT_TRUE(p.finalize());
  EXPECT_FALSE(p.isStopped());
  EXPECT_EQ(p.truncationFlags(), static_cast<uint32_t>(SaxParser::kMarkupRepaired));
  ASSERT_EQ(c.events.size(), 8u);
  EXPECT_EQ(c.events[5].text, "after");

  SaxParser strict;
  ASSERT_TRUE(strict.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr,
                          /*htmlVoidTagRepair=*/true, SaxParser::Profile::Full, SaxParser::Errors::Stop));
  EXPECT_FALSE(strict.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  EXPECT_STRNE(strict.errorString(), "");
}

// The text between the last tag and an error that ends the parse is good, and nothing else reports it.
TEST(SaxParser, TextBeforeAnErrorIsReported) {
  const char* xml = "<html><p>one</p><p>two words</oops> three</p></html>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true,
                     SaxParser::Profile::Full, SaxParser::Errors::Stop));

  EXPECT_FALSE(p.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  std::string text;
  for (const Event& e : c.events) text += e.text;
  EXPECT_EQ("onetwo words", text);
}

// So is a start tag read to its '>': it is held back until the next token, and an error or the end of the file came
// instead. A tag the error is in is none yet: its attributes may be cut short.
TEST(SaxParser, AStartTagBeforeAnErrorOrTheEndIsReported) {
  const auto onStart = [](void* ud, const char* name, const char** atts) {
    std::string& out = *static_cast<std::string*>(ud);
    out += name;
    for (size_t i = 0; atts[i]; i += 2) out += std::string(" ") + atts[i] + "=" + atts[i + 1];
    out += ";";
  };
  const std::pair<const char*, const char*> kCases[] = {
      {"<html><p>one</p><h2 id=\"x\"></oops>", "html;p;h2 id=x;"},
      {"<html><p>one</p><h2 id=\"x\" ></oops>", "html;p;h2 id=x;"},
      {"<html><p>one</p><h2></oops>", "html;p;h2;"},
      {"<html><p>one</p><h2 id=\"x\"><$", "html;p;h2 id=x;"},
      {"<html><p>one</p><h2 id=\"x\"><b$", "html;p;h2 id=x;"},
      {"<html><p>one</p><h2 id=\"x\">", "html;p;h2 id=x;"},
      {"<html><p>one</p><h2>", "html;p;h2;"},
      {"<html><p>one</p><h2 id=\"x\"", "html;p;"},
      {"<html><p>one</p><h2 id=\"x\" <b>two</b>", "html;p;"},
      {"<html><p>one</p><h2 id=\"x\"class=\"y\">", "html;p;"},
      {"<html><p>one</p><h2 id=\"x\" $>", "html;p;"},
      {"<html><p>one</p><h2 id=\"x<b>two</b>", "html;p;"},
  };
  for (const auto& [xml, expected] : kCases) {
    SCOPED_TRACE(xml);
    for (const size_t step : {strlen(xml), size_t{1}}) {
      std::string started;
      SaxParser p;
      ASSERT_TRUE(p.init(&started, onStart, nullptr, nullptr, nullptr, /*htmlVoidTagRepair=*/true,
                         SaxParser::Profile::Full, SaxParser::Errors::Stop));
      bool good = true;
      for (size_t at = 0; good && at < strlen(xml); at += step) {
        good = p.feed(reinterpret_cast<const uint8_t*>(xml) + at, step);
      }
      EXPECT_FALSE(good && p.finalize()) << "no whole document";
      EXPECT_EQ(started, expected);
    }
  }
}

TEST(SaxParser, SiblingAfterRootCloseIsIgnoredNotParsed) {
  // A well-formed-looking second root is still past the end of an XML document.
  // yxml rejects it; we stop there rather than failing the whole parse. An HTML
  // document goes on: MarkupErrorTest, AnHtmlDocumentGoesOnBehindItsRoot.
  const char* xml = "<html><body>hi</body></html><html><body>ignored</body></html>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(
      p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/false));

  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  EXPECT_TRUE(p.finalize());
  EXPECT_TRUE(p.isStopped());
  for (const auto& e : c.events) {
    EXPECT_NE(e.text, "ignored");
  }
}

TEST(SaxParser, TrailingWhitespaceKeepsFlagsClear) {
  // Whitespace after the root is legal XML: no error, and nothing to report.
  const char* xml = "<html><body>hi</body></html>\n\n";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr, /*htmlVoidTagRepair=*/true));

  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  EXPECT_TRUE(p.finalize());
  EXPECT_EQ(p.truncationFlags(), 0u);
  EXPECT_FALSE(p.isStopped());
}

TEST(SaxParser, DeepNestingDoesNotLatchRootClosedEarly) {
  // The latch counts opens/closes without a capacity limit, unlike the fixed
  // kMaxDepth name stack: a document nested past that stack must NOT look like
  // it closed its root partway through, or later corruption would be ignored.
  std::string xml = "<r>";
  constexpr int kDeep = 64;  // <r> plus this many: deeper than the element-name stack
  for (int i = 0; i < kDeep; ++i) xml += "<d>";
  for (int i = 0; i < kDeep; ++i) xml += "</d>";
  xml += "</wrong>";  // corruption INSIDE <r>: read past, and no trailing data
  xml += "<e/></r>";

  Collector c;
  SaxParser p;
  ASSERT_TRUE(p.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar));
  EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()));
  EXPECT_TRUE(p.finalize());
  EXPECT_EQ(p.truncationFlags(), static_cast<uint32_t>(SaxParser::kMarkupRepaired | SaxParser::kTruncMaxDepth));
  ASSERT_GE(c.events.size(), 3u);
  EXPECT_EQ(c.events[c.events.size() - 3].name, "e");

  SaxParser strict;
  ASSERT_TRUE(strict.init(&c, Collector::onStart, Collector::onEnd, Collector::onChar, nullptr,
                          /*htmlVoidTagRepair=*/false, SaxParser::Profile::Full, SaxParser::Errors::Stop));
  EXPECT_FALSE(strict.feed(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()));
}

// ---------------------------------------------------------------------------
// Profile::Lean: the KOReader XPath mappers never read attributes, so they parse without the
// ~5 KB attribute table. The tree and the text they see must be the Full profile's exactly.
// ---------------------------------------------------------------------------

namespace {

struct ProfileCollector {
  std::vector<Event> events;
  std::vector<size_t> attributeCounts;  // one per start event

  static void onStart(void* ud, const char* name, const char** atts) {
    auto* self = static_cast<ProfileCollector*>(ud);
    self->events.push_back({Event::Type::Start, name, {}});
    size_t n = 0;
    while (atts && atts[n * 2]) ++n;
    self->attributeCounts.push_back(n);
  }
  static void onEnd(void* ud, const char* name) {
    static_cast<ProfileCollector*>(ud)->events.push_back({Event::Type::End, name, {}});
  }
  static void onChar(void* ud, const char* s, int len) {
    static_cast<ProfileCollector*>(ud)->events.push_back({Event::Type::Char, {}, std::string(s, len)});
  }
  static void onDefault(void* ud, const char* s, int len) {
    static_cast<ProfileCollector*>(ud)->events.push_back({Event::Type::Default, {}, std::string(s, len)});
  }
};

// Parses `xml` in `chunk`-byte feeds with the chapter parser's settings (void-tag repair on).
ProfileCollector parseWith(const SaxParser::Profile profile, const std::string& xml, const size_t chunk) {
  ProfileCollector c;
  SaxParser p;
  EXPECT_TRUE(p.init(&c, ProfileCollector::onStart, ProfileCollector::onEnd, ProfileCollector::onChar,
                     ProfileCollector::onDefault, /*htmlVoidTagRepair=*/true, profile));
  const auto* bytes = reinterpret_cast<const uint8_t*>(xml.data());
  for (size_t i = 0; i < xml.size(); i += chunk) {
    EXPECT_TRUE(p.feed(bytes + i, std::min(chunk, xml.size() - i)));
  }
  EXPECT_TRUE(p.finalize());
  if (profile == SaxParser::Profile::Lean) {
    // Attributes are not kept, so none can be truncated either.
    EXPECT_EQ(
        p.truncationFlags() & (SaxParser::kTruncMaxAttrs | SaxParser::kTruncAttrValue | SaxParser::kTruncAttrName), 0u);
  }
  return c;
}

const std::string kAttributeHeavyChapter =
    "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>T</title>"
    "<link rel=\"stylesheet\" href=\"s.css\"></head><body class=\"b\" id=\"top\">\n"
    "<p class=\"first\" style=\"margin: 0; text-indent: 1em\">One <span id=\"s1\" lang='en'>two</span>"
    " three&nbsp;four<br class=\"x\">five &amp; six</p>\n"
    "<div a1='1' a2='2' a3='3' a4='4' a5='5' a6='6' a7='7' a8='8' a9='9' a10='10' a11='11' a12='12' "
    "a13='13'><img src=\"i.png\" alt=\"pic\"/>after the image</div>\n"
    "<p title=\"" +
    std::string(500, 'v') + "\">long attribute</p>\n</body></html>\n";

}  // namespace

TEST(SaxParser, LeanProfileReportsTheSameTreeAndTextWithEmptyAttributes) {
  for (const size_t chunk : {size_t{1}, size_t{7}, size_t{4096}}) {
    const ProfileCollector full = parseWith(SaxParser::Profile::Full, kAttributeHeavyChapter, chunk);
    const ProfileCollector lean = parseWith(SaxParser::Profile::Lean, kAttributeHeavyChapter, chunk);
    ASSERT_EQ(lean.events.size(), full.events.size()) << "chunk " << chunk;
    for (size_t i = 0; i < full.events.size(); ++i) {
      EXPECT_EQ(lean.events[i].type, full.events[i].type) << "chunk " << chunk << " event " << i;
      EXPECT_EQ(lean.events[i].name, full.events[i].name) << "chunk " << chunk << " event " << i;
      EXPECT_EQ(lean.events[i].text, full.events[i].text) << "chunk " << chunk << " event " << i;
    }
    // The full profile saw the attributes; the lean one gets an empty list at every start.
    EXPECT_GT(std::count_if(full.attributeCounts.begin(), full.attributeCounts.end(), [](size_t n) { return n > 0; }),
              0);
    for (size_t i = 0; i < lean.attributeCounts.size(); ++i) {
      EXPECT_EQ(lean.attributeCounts[i], 0u) << "chunk " << chunk << " start " << i;
    }
  }
}

TEST(SaxParser, LeanProfileStateIsAtLeast4KBSmaller) {
  EXPECT_LE(SaxParser::stateBytes(SaxParser::Profile::Lean), SaxParser::stateBytes(SaxParser::Profile::Full) - 4096);
  EXPECT_EQ(SaxParser::stateBytes(), SaxParser::stateBytes(SaxParser::Profile::Full));
  RecordProperty("stateBytesFull", static_cast<int>(SaxParser::stateBytes(SaxParser::Profile::Full)));
  RecordProperty("stateBytesLean", static_cast<int>(SaxParser::stateBytes(SaxParser::Profile::Lean)));
}

TEST(SaxParser, LeanProfileFitsAndUsesExternalStateOfItsOwnSize) {
  // An offered block of exactly the lean size is enough for a lean parser (and too small for a
  // full one, which then falls back to the heap): the size check follows the profile.
  alignas(std::max_align_t) static unsigned char block[32 * 1024];
  const size_t leanBytes = SaxParser::stateBytes(SaxParser::Profile::Lean);
  std::memset(block, 0xAB, leanBytes);
  ProfileCollector c;
  SaxParser p;
  p.setExternalState(block, leanBytes);
  ASSERT_TRUE(p.init(&c, ProfileCollector::onStart, ProfileCollector::onEnd, ProfileCollector::onChar, nullptr,
                     /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean));
  EXPECT_TRUE(std::any_of(block, block + leanBytes, [](unsigned char b) { return b != 0xAB; }))
      << "the lean state did not go into the offered block";
  const char* xml = "<p class=\"c\">text</p>";
  ASSERT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(xml), strlen(xml)));
  ASSERT_TRUE(p.finalize());
  ASSERT_EQ(c.events.size(), 3u);
  EXPECT_EQ(c.events[1].text, "text");
  EXPECT_EQ(c.attributeCounts.front(), 0u);
}

// ---------------------------------------------------------------------------
// Plain runs: feed() takes text and attribute values a run at a time (yxml_contentrun / yxml_attrvalrun). Fed one
// byte per call it never does, since a run only follows a byte of the same feed() -- so a one-byte feed is the
// byte-by-byte parse, and every other way of feeding a document must give exactly its callbacks.
// ---------------------------------------------------------------------------

namespace {

// Feeds `s` to a fresh yxml byte by byte from `prefix`, then the same bytes to another one as one run after the
// prefix, and checks that both end alike.
enum class RunKind { kContent, kAttribute, kName };

void expectRunMatchesBytes(const std::string& prefix, const std::string& s, const RunKind kind, const size_t want) {
  alignas(8) unsigned char stackA[256];
  alignas(8) unsigned char stackB[256];
  yxml_t a;
  yxml_t b;
  std::memset(stackA, 0, sizeof(stackA));
  std::memset(stackB, 0, sizeof(stackB));
  yxml_init(&a, stackA, sizeof(stackA));
  yxml_init(&b, stackB, sizeof(stackB));
  for (const char ch : prefix) {
    ASSERT_GE(yxml_parse(&a, ch), YXML_OK);
    ASSERT_GE(yxml_parse(&b, ch), YXML_OK);
  }
  const auto* bytes = reinterpret_cast<const unsigned char*>(s.data());
  const size_t run = kind == RunKind::kAttribute ? yxml_attrvalrun(&b, bytes, s.size())
                     : kind == RunKind::kName    ? yxml_namerun(&b, bytes, s.size())
                                                 : yxml_contentrun(&b, bytes, s.size());
  ASSERT_EQ(run, want) << s;
  for (size_t i = 0; i < run; ++i) {
    switch (kind) {
      case RunKind::kContent:
      case RunKind::kAttribute:
        ASSERT_EQ(yxml_parse(&a, s[i]), kind == RunKind::kContent ? YXML_CONTENT : YXML_ATTRVAL) << "byte " << i;
        ASSERT_EQ(a.data[0], s[i]);
        ASSERT_EQ(a.data[1], '\0');
        break;
      case RunKind::kName:
        ASSERT_EQ(yxml_parse(&a, s[i]), YXML_OK) << "byte " << i;
        break;
    }
  }
  EXPECT_EQ(b.total, a.total);
  EXPECT_EQ(b.byte, a.byte);
  EXPECT_EQ(b.line, a.line);
  EXPECT_EQ(b.state, a.state);
  if (run > 0 && kind != RunKind::kName) {
    EXPECT_EQ(std::string(b.data), std::string(a.data));
  }
  EXPECT_EQ(b.stacklen, a.stacklen);
  EXPECT_EQ(std::string(b.elem), std::string(a.elem));
  EXPECT_EQ(0, std::memcmp(stackA, stackB, a.stacklen + 1));
  // Whatever follows parses alike in both.
  for (size_t i = run; i < s.size(); ++i) {
    const yxml_ret_t ra = yxml_parse(&a, s[i]);
    ASSERT_EQ(yxml_parse(&b, s[i]), ra) << "byte " << i;
    if (ra < 0) break;
  }
}

}  // namespace

TEST(SaxParser, AContentRunCountsLikeTheBytesItTakes) {
  expectRunMatchesBytes("<a>", "plain text, \"quoted\" & more", RunKind::kContent, 21);
  // Lines counted, and the column restarts after the last '\n'.
  expectRunMatchesBytes("<a>", "one\ntwo\n\nthree<b/>", RunKind::kContent, 14);
  expectRunMatchesBytes("<a>", "line\r\nnext", RunKind::kContent, 4);  // '\r' is normalized byte by byte
  expectRunMatchesBytes("<a>", "]]> is text here</a>", RunKind::kContent, 16);
  expectRunMatchesBytes("<a>", "<b/>", RunKind::kContent, 0);
  expectRunMatchesBytes("<a>", "&amp;x", RunKind::kContent, 0);
  expectRunMatchesBytes("<a><![CDATA[", "inside cdata]]>", RunKind::kContent, 0);  // not the content state
  expectRunMatchesBytes("<a ", "x='1'/>", RunKind::kContent, 0);
  expectRunMatchesBytes("<a>\r", "\nrest", RunKind::kContent, 0);  // the '\n' of a "\r\n" is yxml's to drop
  expectRunMatchesBytes("<a>", "caf\xC3\xA9 na\xC3\xAFve", RunKind::kContent, 12);
}

TEST(SaxParser, AnAttributeRunCountsLikeTheBytesItTakes) {
  expectRunMatchesBytes("<a x=\"", "value with 'single' quotes\"/>", RunKind::kAttribute, 26);
  expectRunMatchesBytes("<a x='", "value with \"double\" quotes'/>", RunKind::kAttribute, 26);
  expectRunMatchesBytes("<a x=\"", "tab\there\"/>", RunKind::kAttribute, 3);  // yxml_dataattr() turns '\t' into ' '
  expectRunMatchesBytes("<a x=\"", "a&amp;b\"/>", RunKind::kAttribute, 1);
  expectRunMatchesBytes("<a x=\"", "a<b\"/>", RunKind::kAttribute, 1);
  expectRunMatchesBytes("<a x=", "\"v\"/>", RunKind::kAttribute, 0);  // before the quote: not in a value yet
  expectRunMatchesBytes("<a>", "text", RunKind::kAttribute, 0);
}

TEST(SaxParser, ANameRunCountsAndKeepsLikeTheBytesItTakes) {
  expectRunMatchesBytes("<n", "avPoint id=\"1\"/>", RunKind::kName, 7);
  expectRunMatchesBytes("<a i", "d.x:y-z_1=\"1\"/>", RunKind::kName, 9);  // attribute name
  expectRunMatchesBytes("<ab><c/></a", "b>", RunKind::kName, 1);          // end tag, checked against <ab>
  expectRunMatchesBytes("<ab></a", "x>", RunKind::kName, 0);              // yxml reports the mismatch
  expectRunMatchesBytes("<abc></a", "b>", RunKind::kName, 1);             // too short: yxml reports it at '>'
  expectRunMatchesBytes("<a", "\xC3\xA9t\xC3\xA9>x</a\xC3\xA9t\xC3\xA9>", RunKind::kName, 5);
  expectRunMatchesBytes("<a>", "text", RunKind::kName, 0);  // not in a name
  // A name that fills the 256-byte stack: the run stops where a byte would overflow it, and yxml reports that.
  expectRunMatchesBytes("<a", std::string(300, 'b') + ">", RunKind::kName, 253);
}

namespace {

// Everything a caller can see of a parse, in order: each callback with what it got, the byte offsets at it, and how
// the parse ended.
struct Tracer {
  SaxParser* parser = nullptr;
  std::string out;
  int stopAtChar = 0;  // stop() from the n-th text callback (0: never)
  int stopAtStart = 0;
  int chars = 0;
  int starts = 0;

  void where() {
    out += " @" + std::to_string(parser->byteOffset()) + "/" + std::to_string(parser->elementStart()) + "\n";
  }
  static void onStart(void* ud, const char* name, const char** atts) {
    auto* t = static_cast<Tracer*>(ud);
    t->out += "S ";
    t->out += name;
    for (const char** a = atts; *a; a += 2) {
      t->out += " ";
      t->out += a[0];
      t->out += "=[";
      t->out += a[1];
      t->out += "]";
    }
    t->where();
    if (++t->starts == t->stopAtStart) t->parser->stop();
  }
  static void onEnd(void* ud, const char* name) {
    auto* t = static_cast<Tracer*>(ud);
    t->out += "E ";
    t->out += name;
    t->where();
  }
  static void onChar(void* ud, const char* s, int len) {
    auto* t = static_cast<Tracer*>(ud);
    t->out += "C" + std::to_string(len) + "[" + std::string(s, len) + "]";
    t->where();
    if (++t->chars == t->stopAtChar) t->parser->stop();
  }
  static void onDefault(void* ud, const char* s, int len) {
    auto* t = static_cast<Tracer*>(ud);
    t->out += "D[" + std::string(s, len) + "]";
    t->where();
  }
};

struct TraceSetup {
  bool text = true;      // a charCb
  bool entities = true;  // a defaultCb
  bool repair = false;   // htmlVoidTagRepair
  SaxParser::Profile profile = SaxParser::Profile::Full;
  int stopAtChar = 0;
  int stopAtStart = 0;
};

// Feeds `doc` in pieces of the sizes in `chunks`, taken in turn (one piece of all of it when empty), until a feed
// fails.
std::string traceOf(const std::string& doc, const TraceSetup& setup, const std::vector<size_t>& chunks) {
  SaxParser p;
  Tracer t;
  t.parser = &p;
  t.stopAtChar = setup.stopAtChar;
  t.stopAtStart = setup.stopAtStart;
  EXPECT_TRUE(p.init(&t, Tracer::onStart, Tracer::onEnd, setup.text ? Tracer::onChar : nullptr,
                     setup.entities ? Tracer::onDefault : nullptr, setup.repair, setup.profile));
  const auto* bytes = reinterpret_cast<const uint8_t*>(doc.data());
  size_t pos = 0;
  size_t k = 0;
  bool fed = true;
  while (fed && pos < doc.size()) {
    const size_t n = chunks.empty() ? doc.size() : std::min(chunks[k++ % chunks.size()], doc.size() - pos);
    fed = p.feed(bytes + pos, n);
    pos += n;
  }
  const bool finished = fed && p.finalize();
  t.out += "end fed=" + std::to_string(fed) + " finished=" + std::to_string(finished) +
           " stopped=" + std::to_string(p.isStopped()) + " flags=" + std::to_string(p.truncationFlags()) +
           " line=" + std::to_string(p.errorLine()) + " error=" + p.errorString() + "\n";
  return t.out;
}

std::vector<std::vector<size_t>> feedPatterns() {
  std::vector<size_t> uneven;
  uint32_t seed = 12345;
  for (int i = 0; i < 64; ++i) {
    seed = seed * 1103515245u + 12345u;
    uneven.push_back(1 + (seed >> 16) % 600);
  }
  return {{}, {2}, {7}, {255}, {256}, {257}, {4096}, uneven};
}

// The document as it is, with LF line ends and with lone CRs: yxml normalizes both to '\n' byte by byte.
std::vector<std::string> lineEndingVariants(const std::string& doc) {
  std::string lf;
  std::string cr;
  for (size_t i = 0; i < doc.size(); ++i) {
    if (doc[i] == '\r' && i + 1 < doc.size() && doc[i + 1] == '\n') continue;
    lf += doc[i];
  }
  for (const char ch : lf) cr += ch == '\n' ? '\r' : ch;
  std::string crlf;
  for (const char ch : lf) {
    if (ch == '\n') crlf += '\r';
    crlf += ch;
  }
  return {lf, cr, crlf};
}

void expectEveryFeedTracesAlike(const std::string& name, const std::string& doc,
                                const std::vector<TraceSetup>& setups) {
  for (const std::string& variant : lineEndingVariants(doc)) {
    for (size_t s = 0; s < setups.size(); ++s) {
      const std::string byteByByte = traceOf(variant, setups[s], {1});
      for (const auto& pattern : feedPatterns()) {
        const std::string fed = traceOf(variant, setups[s], pattern);
        if (fed != byteByByte) {
          // The first differing line, not two whole traces.
          size_t at = 0;
          while (at < fed.size() && at < byteByByte.size() && fed[at] == byteByByte[at]) ++at;
          const size_t from = byteByByte.rfind('\n', at) == std::string::npos ? 0 : byteByByte.rfind('\n', at) + 1;
          ADD_FAILURE() << name << " setup " << s << " pieces of " << (pattern.empty() ? 0 : pattern[0])
                        << ": byte by byte\n  " << byteByByte.substr(from, 200) << "\nfed\n  " << fed.substr(from, 200);
          return;
        }
      }
    }
  }
}

std::vector<TraceSetup> everySetup() {
  std::vector<TraceSetup> setups;
  for (const bool repair : {false, true}) {
    TraceSetup s;
    s.repair = repair;
    setups.push_back(s);  // the chapter parser's (with repair), the OPF/NCX parsers' (without)
    s.profile = SaxParser::Profile::Lean;
    setups.push_back(s);
    s.profile = SaxParser::Profile::Full;
    s.text = false;
    s.entities = false;
    setups.push_back(s);
    s.text = true;
    s.entities = true;
    for (const int n : {1, 2, 3, 9}) {
      s.stopAtChar = n;
      setups.push_back(s);
    }
    s.stopAtChar = 0;
    s.stopAtStart = 4;
    setups.push_back(s);
  }
  return setups;
}

}  // namespace

namespace {
std::string namesOf(const std::string& doc, const bool html) {
  std::string out;
  SaxParser p;
  const bool ready = p.init(
      &out,
      [](void* ud, const char* name, const char** atts) {
        auto& text = *static_cast<std::string*>(ud);
        text += '<' + std::string(name);
        for (; atts[0] != nullptr; atts += 2) text += ' ' + std::string(atts[0]) + '=' + atts[1];
        text += '>';
      },
      [](void* ud, const char* name) { *static_cast<std::string*>(ud) += "</" + std::string(name) + '>'; },
      [](void* ud, const char* s, const int len) { static_cast<std::string*>(ud)->append(s, len); }, nullptr, html);
  if (!ready || !p.feed(reinterpret_cast<const uint8_t*>(doc.data()), doc.size()) || !p.finalize()) out += "!error";
  return out;
}
}  // namespace

// Names only: an attribute's value (a class, an id, a file name) keeps its case.
TEST(SaxParser, AnHtmlDocumentsNamesComeInSmallLetters) {
  EXPECT_EQ(namesOf("<HTML><BODY Class=\"Aa\" XLINK:HREF='B.png'>Text<BR>More<Img SRC=\"X\"></BODY></HTML>", true),
            "<html><body class=Aa xlink:href=B.png>Text<br></br>More<img src=X></img></body></html>");
}

TEST(SaxParser, AnHtmlEndTagClosesItsElementInEitherCase) {
  EXPECT_EQ(namesOf("<html><P>a</p><p>b</P><Div>c</dIV></HTML>", true), "<html><p>a</p><p>b</p><div>c</div></html>");
  EXPECT_EQ(namesOf("<html><P>a</Q>b</html>", true), "<html><p>ab</p></html>") << "another name ends nothing";
}

// XML names are case-sensitive, and the strict parsers' documents (OPF, NCX, OPDS) hold camelCase ones.
TEST(SaxParser, AStrictDocumentsNamesKeepTheirCase) {
  EXPECT_EQ(namesOf("<ncx><navPoint playOrder=\"1\">x</navPoint></ncx>", false),
            "<ncx><navPoint playOrder=1>x</navPoint></ncx>");
  EXPECT_EQ(namesOf("<ncx><navPoint>x</navpoint>y</navPoint></ncx>", false), "<ncx><navPoint>xy</navPoint></ncx>")
      << "the end tag of another element";
}

TEST(SaxParser, EveryWayOfFeedingGivesTheByteByByteCallbacks) {
  const std::string longText = std::string(300, 'x') + "\n" + std::string(600, 'y');
  const std::vector<std::pair<std::string, std::string>> docs = {
      {"text sizes", "<r><a>" + std::string(255, 'a') + "</a><b>" + std::string(256, 'b') + "</b><c>" +
                         std::string(257, 'c') + "</c><d>" + std::string(512, 'd') + "</d><e>" + std::string(513, 'e') +
                         "</e><f>" + longText + "</f></r>"},
      {"lines", "<r>\n  <p>one\ntwo\n\nthree</p>\n  <p>four</p>\n</r>\n"},
      {"attributes", "<r><a x=\"plain\" y='single \"in\" it' z=\"tab\there\nand line\" w=\"a&amp;b&#x41;c\" v=\"" +
                         std::string(500, 'v') +
                         "\"/><b k1='1' k2='2' k3='3' k4='4' k5='5' k6='6' k7='7' k8='8' k9='9' " +
                         "k10='10' k11='11' k12='12' k13='thirteen'>t</b></r>"},
      {"entities",
       "<r><p>a&nbsp;b &amp; c &#233; d &#x4E2D; e &lt;&gt;&quot;&apos; f</p><p x=\"&amp;&#65;\">g</p></r>"},
      {"unknown entity", "<r><p>f &bogus g</p></r>"},
      {"long entity", "<r><p>h &" + std::string(30, 'n') + "; i</p></r>"},
      {"markup", "<?xml version=\"1.0\"?><!DOCTYPE r><r><!-- a comment --><?pi some data?><![CDATA[ x ]] y ]]]>" +
                     std::string("<p>after</p></r>")},
      {"void tags",
       "<html><head><meta charset=\"utf-8\"></meta><link rel=\"s\" href=\"a.css\"></head><body><p>a<br>b<img "
       "src=\"x>y\" alt='q/'>c<hr/>d</p><p>e<br></br>f</p></body></html>"},
      {"deep",
       [] {
         std::string d;
         for (int i = 0; i < 70; ++i) d += "<d>t" + std::to_string(i);
         for (int i = 0; i < 70; ++i) d += "</d>";
         return d;
       }()},
      {"utf8", "<r><p>caf\xC3\xA9 na\xC3\xAFve \xE4\xB8\xAD\xE6\x96\x87 \xF0\x9F\x98\x80</p></r>"},
      {"trailing data", "<r><p>done</p></r>\n\x05\x05\x05"},
      {"error in text", "<r><p>text</b></r>"},
      {"nul in text", std::string("<r><p>before") + '\0' + "after</p></r>"},
      {"lt in attribute", "<r><a x=\"1<2\"/></r>"},
      {"truncated", "<r><p>never closed"},
      {"names", "<root><my.tag a.b='1' x:y=\"2\" _u='3'>t</my.tag><_under>u</_under><n\xC3\xA9>v</n\xC3\xA9>" +
                    std::string("<p ") + std::string(40, 'q') + "='long attribute name'>w</p><" + std::string(40, 'e') +
                    ">x</" + std::string(40, 'e') + "><br.x>y<hr data-x='1'>z</root>"},
      {"end tag too short", "<root><abc>t</ab></root>"},
      {"end tag too long", "<root><ab>t</abc></root>"},
      {"end tag other", "<root><ab>t</ax></root>"},
      {"name past the stack", "<root><" + std::string(2100, 'n') + ">t</root>"},
      {"capitals",
       "<HTML><Body CLASS='a B' xLink:Href=\"C#D\">One<BR>Two<P ID='X'>Three</p><mY-Tag9>Four</My-tAG9></BODY></html>"},
      {"capitals, end tag other", "<HTML><P>t</Q></HTML>"},
      {"end tags crossed", "<html><body><p>a <b>b <i>c</b> d</i></p><div>e</body></html>"},
      {"end tags missing", "<html><body><div><p>a</p>\n"},
      {"end tags that are none", "<html><p>a</>b</ p>c</p,>d</br>e</html>"},
      {"attributes without quotes",
       "<html><p class=a id=b&c/d x = 'e'f=g>h<img src=i/>j<td nowrap k>l</td></p></html>"},
      {"quote missing", "<html><p class=\"a>" + std::string(700, 'b') + "\n&amp; <i>c</i></p><p id='d>It's</p></html>"},
      {"quote missing, no room", "<html><p class=\"a>" + longText + longText + longText + "</p><p>b</p></html>"},
      {"lt in text", "<html><p>a < b<c, d<&amp;<br <b>e</b></p></html>"},
      {"comments", "<html><p>a<!-- b -- c --->d<!e>f<? g>h<?xml i?>j</p></html>"},
      {"frame broken",
       "x\xEF\xBB<?xml version=1?><!DOCTYPE a '><html><head><title>b<body><p>c<![if d]>e</html></x> f<p>g"},
      {"end tags left out",
       "<p>a<p>b<p>c<p>d<ul><li>e<li>f</ul><table><tr><td>g<td>h<tr><td>i</table><dl><dt>j<dd>k</dl>"},
  };
  const std::vector<TraceSetup> setups = everySetup();
  for (const auto& [name, doc] : docs) expectEveryFeedTracesAlike(name, doc, setups);
}

TEST(SaxParser, EveryWayOfFeedingGivesTheByteByByteCallbacksForRealBooks) {
  // Moby-Dick from Project Gutenberg: two chapters, its NCX, OPF and container.
  for (const char* file : {"chapter-large.xhtml", "chapter-medium.xhtml", "toc.ncx", "content.opf", "container.xml"}) {
    std::ifstream in(std::string(SAX_FIXTURE_DIR) + "/" + file, std::ios::binary);
    ASSERT_TRUE(in) << file;
    const std::string doc((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ASSERT_GT(doc.size(), 100u) << file;
    TraceSetup chapter;
    chapter.repair = true;
    TraceSetup strict;
    TraceSetup stopping = chapter;
    stopping.stopAtChar = 40;
    expectEveryFeedTracesAlike(file, doc, {chapter, strict, stopping});
  }
}

// ---------------------------------------------------------------------------
// reportSource()
// ---------------------------------------------------------------------------

namespace {
// The callbacks in one line: text as it comes, "<a" and ">" for elements, "{&nbsp;}" from the default callback, and
// what reportSource() adds: "{+5}" before a character the source writes as a reference, "{!}" where a comment or a
// CDATA section begins or ends and "{?}" at an instruction.
std::string flatTrace(const std::string& doc, const size_t feed, const bool reported) {
  std::string out;
  SaxParser p;
  EXPECT_TRUE(p.init(
      &out, [](void* ud, const char* name, const char**) { *static_cast<std::string*>(ud) += std::string("<") + name; },
      [](void* ud, const char*) { *static_cast<std::string*>(ud) += ">"; },
      [](void* ud, const char* s, int len) { static_cast<std::string*>(ud)->append(s, len); },
      [](void* ud, const char* s, int len) { *static_cast<std::string*>(ud) += "{" + std::string(s, len) + "}"; },
      /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean));
  if (reported) {
    p.reportSource([](void* ud, uint32_t more) { *static_cast<std::string*>(ud) += "{+" + std::to_string(more) + "}"; },
                   [](void* ud, bool instruction) { *static_cast<std::string*>(ud) += instruction ? "{?}" : "{!}"; });
  }
  for (size_t i = 0; i < doc.size(); i += feed) {
    EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(doc.data()) + i, std::min(feed, doc.size() - i)));
  }
  EXPECT_TRUE(p.finalize());
  return out;
}
}  // namespace

// Past an error of the markup the text and what is reported of it still tell where a KOReader position is.
TEST(SaxParser, ReportsTheSourceBehindAnErrorOfTheMarkup) {
  const std::string doc =
      "<r>a<b x='1<!--2' y='<?3'>c</b>d 5 < 6 &amp; 7<!x>e</i>f<!-- -- -->g<b x=1<!--h-->i</b>j&#233;</r>";
  for (size_t feed = 1; feed <= doc.size(); ++feed) {
    EXPECT_EQ(flatTrace(doc, feed, false), "<ra<bc>d 5 < 6 & 7efg<bi>j\xC3\xA9>") << feed;
    EXPECT_EQ(flatTrace(doc, feed, true), "<ra<bc>d 5 < 6 {+4}& 7{!}ef{!}{!}g<b{!}i>j{+5}\xC3\xA9>") << feed;
  }
  // A file without its last end tags is as whole as it is for who does not ask for this (finalize() in flatTrace).
  const std::string noEnd = "<html><body><p>a</p>\r\n<!-- b -->\r\n";
  for (size_t feed = 1; feed <= noEnd.size(); ++feed) {
    EXPECT_EQ(flatTrace(noEnd, feed, true), "<html<body<pa>\n\r{!}{!}\n\r>>") << feed;
  }
}

TEST(SaxParser, ReportsWhatTheTextDoesNotShowOfTheSource) {
  const std::string doc =
      "<r\r\na='&#233;\r\n'>&#233;a&#x2014;&amp;b&nbsp;c&#60;\r\nd\re\n\r\n<!-- \r\n&#233; --><![CDATA[f\r\n&amp;]]>"
      "<br>\r\n&bogus; &#xZ; g & h</r>\r\n";
  for (size_t feed = 1; feed <= doc.size(); ++feed) {
    EXPECT_EQ(flatTrace(doc, feed, false),
              "<r\xC3\xA9"
              "a\xE2\x80\x94&b{&nbsp;}c<\nd\ne\n\nf\n&amp;<br>\n{&bogus;} &#xZ; g & h>")
        << feed;
    EXPECT_EQ(flatTrace(doc, feed, true),
              "<r{+5}\xC3\xA9"
              "a{+7}\xE2\x80\x94{+4}&b{&nbsp;}c{+4}<\n\rd\ne\n\n\r{!}{!}{!}f\n\r&amp;{!}<br>\n\r{&bogus;} &#xZ; g & h>")
        << feed;
  }
  // Between texts, in an element's start, right after an element that needs no end tag, and where the reader of an '&'
  // or of an end tag holds bytes back. Not for what looks like one inside another.
  const std::string breaks =
      "<?xml version='1.0'?><r><!-- <?a?> <! > -->a<?pb n=\"1>2\"?>b<br><!--x--><p><![CDATA[<!--]]]]>c&d<!---->!</p> "
      "> ?</r>";
  for (size_t feed = 1; feed <= breaks.size(); ++feed) {
    EXPECT_EQ(flatTrace(breaks, feed, false), "<rab<br><p<!--]]c&d!> > ?>") << feed;
    EXPECT_EQ(flatTrace(breaks, feed, true), "{?}<r{!}{!}a{?}b<br>{!}{!}<p{!}<!--]]{!}c&d{!}{!}!> > ?>") << feed;
  }
  // The '\r' finds the text buffer full.
  const std::string line(255, 'x');
  EXPECT_EQ(flatTrace("<r>" + line + "\r\ny</r>", 7, true), "<r" + line + "\n\ry>");
}
