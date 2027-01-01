// A document with an error in its markup is read on past it, as a browser does (SaxParser::Errors::ReadOn): what each
// kind of damage comes to. Every document is fed whole and in small pieces, and to both profiles: the KOReader mappers
// and the layout have to see the same tree and the same text.

#include <SaxParser/SaxParser.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

enum class Document : uint8_t { Html, Strict };

struct Reading {
  std::string tree;  // the elements with their attributes, and the text
  std::string bare;  // without the attributes, which Profile::Lean does not have
  uint32_t flags = 0;
  bool whole = false;  // no error stood

  bool operator==(const Reading& o) const {
    return tree == o.tree && bare == o.bare && flags == o.flags && whole == o.whole;
  }
};

Reading readWith(const std::string& doc, const Document kind, const SaxParser::Profile profile, const size_t step,
                 const SaxParser::Errors errors) {
  Reading got;
  SaxParser p;
  const bool ready = p.init(
      &got,
      [](void* ud, const char* name, const char** atts) {
        auto& r = *static_cast<Reading*>(ud);
        r.tree += '<' + std::string(name);
        for (; atts[0] != nullptr; atts += 2) r.tree += ' ' + std::string(atts[0]) + '=' + atts[1];
        r.tree += '>';
        r.bare += '<' + std::string(name) + '>';
      },
      [](void* ud, const char* name) {
        auto& r = *static_cast<Reading*>(ud);
        r.tree += "</" + std::string(name) + '>';
        r.bare += "</" + std::string(name) + '>';
      },
      [](void* ud, const char* s, const int len) {
        static_cast<Reading*>(ud)->tree.append(s, len);
        static_cast<Reading*>(ud)->bare.append(s, len);
      },
      nullptr, kind == Document::Html, profile, errors);
  EXPECT_TRUE(ready);
  bool good = ready;
  for (size_t at = 0; good && at < doc.size(); at += step) {
    good = p.feed(reinterpret_cast<const uint8_t*>(doc.data()) + at, std::min(step, doc.size() - at));
  }
  got.whole = good && p.finalize();
  got.flags = p.truncationFlags();
  return got;
}

// What `doc` comes to, however it is fed and whatever is kept of its tags.
Reading read(const std::string& doc, const Document kind = Document::Html,
             const SaxParser::Errors errors = SaxParser::Errors::ReadOn) {
  const Reading first = readWith(doc, kind, SaxParser::Profile::Full, doc.size(), errors);
  for (size_t step = 1; step <= 9; ++step) {
    const Reading full = readWith(doc, kind, SaxParser::Profile::Full, step, errors);
    EXPECT_TRUE(full == first) << doc << "\nin pieces of " << step << ": " << full.tree << "\nwhole: " << first.tree;
    const Reading lean = readWith(doc, kind, SaxParser::Profile::Lean, step, errors);
    EXPECT_EQ(lean.bare, first.bare) << doc << "\nlean, in pieces of " << step;
    EXPECT_EQ(lean.whole, first.whole) << doc << "\nlean, in pieces of " << step;
  }
  return first;
}

struct Case {
  const char* doc;
  const char* tree;
};

// Each document has an error, and is read to its end.
void expectMended(const std::vector<Case>& cases, const Document kind = Document::Html) {
  for (const auto& [doc, tree] : cases) {
    const Reading got = read(doc, kind);
    EXPECT_EQ(got.tree, tree) << doc;
    EXPECT_TRUE(got.whole) << doc;
    EXPECT_TRUE(got.flags & SaxParser::kMarkupRepaired) << doc;
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// End tags
// ---------------------------------------------------------------------------

TEST(MarkupError, AnEndTagOfAnElementFurtherOutEndsTheOnesInsideIt) {
  expectMended({
      {"<html><p>a <i>b</p><p>c</p></html>", "<html><p>a <i>b</i></p><p>c</p></html>"},
      {"<html><p>a <i>b <b>c</p>d</html>", "<html><p>a <i>b <b>c</b></i></p>d</html>"},
      {"<html><div><p>a</div><p>b</p></html>", "<html><div><p>a</p></div><p>b</p></html>"},
      // Crossed: the outer one's end tag ends both, and the inner one's then has nothing to end.
      {"<html><p><b>a<i>b</b>c</i>d</p></html>", "<html><p><b>a<i>b</i></b>cd</p></html>"},
      {"<html><body><p>a</body></html>", "<html><body><p>a</p></body></html>"},
      {"<html><P>a <I>b</P><p>c</p></html>", "<html><p>a <i>b</i></p><p>c</p></html>"},
  });
}

TEST(MarkupError, AnEndTagThatNothingOpenedIsPassedOver) {
  expectMended({
      {"<html><p>a</p></p><p>b</p></html>", "<html><p>a</p><p>b</p></html>"},
      {"<html><body><p>a</b> b</p></body></html>", "<html><body><p>a b</p></body></html>"},
      // Every way a name can differ: another letter, more of them, fewer, none the same.
      {"<html><ab>a</ax>b</ab></html>", "<html><ab>ab</ab></html>"},
      {"<html><ab>a</abc>b</ab></html>", "<html><ab>ab</ab></html>"},
      {"<html><abc>a</ab>b</abc></html>", "<html><abc>ab</abc></html>"},
      {"<html><abc>a</ab >b</abc></html>", "<html><abc>ab</abc></html>"},
      {"<html><ab>a</x>b</ab></html>", "<html><ab>ab</ab></html>"},
      // The name that matched in part is that of an element further out.
      {"<html><bo><body><i>a</bo>b</html>", "<html><bo><body><i>a</i></body></bo>b</html>"},
  });
}

TEST(MarkupError, AnEndTagThatIsNoneIsPassedOver) {
  expectMended({
      {"<html><p>a</>b</p></html>", "<html><p>ab</p></html>"},
      {"<html><p>a</3>b</p></html>", "<html><p>ab</p></html>"},
      {"<html><p>a</ p>b</html>", "<html><p>a</p>b</html>"},
      {"<html><p>a</p,>b</html>", "<html><p>a</p>b</html>"},
      {"<html><p>a</p x='1'>b</html>", "<html><p>a</p>b</html>"},
      {"<html><p>a</p/>b</html>", "<html><p>a</p>b</html>"},
  });
}

// A cell's end tag for an element around the table would take the table with it; an item's, the list around its own.
TEST(MarkupError, AWrongEndTagInACellOrAnItemLeavesWhatIsAroundItOpen) {
  expectMended({
      {"<html><div><table><tr><td>a</div>b</td><td>c</td></tr></table></div></html>",
       "<html><div><table><tr><td>ab</td><td>c</td></tr></table></div></html>"},
      {"<html><p><table><caption>a</p>b</caption></table></p></html>",
       "<html><p><table><caption>ab</caption></table></p></html>"},
      {"<html><ul><li><ul></li><li>a</li></ul></li></ul></html>", "<html><ul><li><ul><li>a</li></ul></li></ul></html>"},
      {"<html><table><tr><td><table></td><tr><td>a</td></tr></table></td></tr></table></html>",
       "<html><table><tr><td><table><tr><td>a</td></tr></table></td></tr></table></html>"},
      // A row's and a table's end their own cells.
      {"<html><table><tr><td>a</tr><tr><td>b</table>c</html>",
       "<html><table><tr><td>a</td></tr><tr><td>b</td></tr></table>c</html>"},
      {"<html><body><table><tr><td>a</body></html>", "<html><body><table><tr><td>a</td></tr></table></body></html>"},
  });
}

// Without this the rest of the chapter would be one heading.
TEST(MarkupError, AHeadingEndsAtTheEndTagOfAnotherLevel) {
  expectMended({
      {"<html><h2>a</h3><p>b</p></html>", "<html><h2>a</h2><p>b</p></html>"},
      {"<html><h2><i>a</h1><p>b</p></html>", "<html><h2><i>a</i></h2><p>b</p></html>"},
      {"<html><h1>a</h1><p>b</h2>c</p></html>", "<html><h1>a</h1><p>bc</p></html>"},
      {"<html><h2>a</h7>b</h2></html>", "<html><h2>ab</h2></html>"},
  });
}

TEST(MarkupError, AnEndTagThatAScriptWritesEndsNothingAroundIt) {
  expectMended({
      {"<html><p>a<script>write('</p>')</script>b</p></html>", "<html><p>a<script>write('')</script>b</p></html>"},
      {"<html><head><style>p {}</head><body>a</body></html>",
       "<html><head><style>p {}</style></head><body>a</body></html>"},
  });
}

TEST(MarkupError, ALoneLineBreakEndTagIsALineBreak) {
  expectMended({{"<html><p>a</br>b</p></html>", "<html><p>a<br></br>b</p></html>"}});
  expectMended({{"<r><p>a</br>b</p></r>", "<r><p>ab</p></r>"}}, Document::Strict);
}

TEST(MarkupError, AStrictDocumentIsReadOnAsWell) {
  expectMended(
      {
          {"<ncx><navPoint><text>a</navPoint><navPoint><text>b</text></navPoint></ncx>",
           "<ncx><navPoint><text>a</text></navPoint><navPoint><text>b</text></navPoint></ncx>"},
          // Case tells names apart there.
          {"<ncx><navPoint>a</navpoint><navPoint>b</navPoint></ncx>",
           "<ncx><navPoint>a<navPoint>b</navPoint></navPoint></ncx>"},
      },
      Document::Strict);
}

// A converter that leaves out the last end tags: nothing of the book is missing.
TEST(MarkupError, ADocumentWithoutTheEndTagsOfItsFrameIsWhole) {
  expectMended({
      {"<html><body><p>a</p>", "<html><body><p>a</p></body></html>"},
      {"<html><body><div><section><p>a</p>\n ", "<html><body><div><section><p>a</p>\n </section></div></body></html>"},
      {"<html><body><p>a</p></body>", "<html><body><p>a</p></body></html>"},
      {"<html><body><p>a<br></p>", "<html><body><p>a<br></br></p></body></html>"},
  });
}

// One that breaks off in an element of the text, or in a tag, has lost what came then.
TEST(MarkupError, ADocumentThatBreaksOffSaysSo) {
  const Case kCases[] = {
      {"<html><body><p>a</p><p>b", "<html><body><p>a</p><p>b"},
      {"<html><body><p>a <i>b</i>", "<html><body><p>a <i>b</i>"},
      {"<html><body><p>a</p>b", "<html><body><p>a</p>b"},
      {"<html><body><p>a</p>\n b", "<html><body><p>a</p>\n b"},
      {"<html><body><p>a</p>&am", "<html><body><p>a</p>"},
      {"<html><body><p>a</p><", "<html><body><p>a</p>"},
      {"<html><body><p>a</p></bod", "<html><body><p>a</p>"},
      {"<html><body><p>a</p><!-- b", "<html><body><p>a</p>"},
      {"<html><body><p>a</p><div>", "<html><body><p>a</p><div>"},
      {"<html><body>", "<html><body>"},
      {"<html><body><table><tr><td>a</td>", "<html><body><table><tr><td>a</td>"},
  };
  for (const auto& [doc, tree] : kCases) {
    const Reading got = read(doc);
    EXPECT_EQ(got.tree, tree) << doc;
    EXPECT_FALSE(got.whole) << doc;
  }
  EXPECT_FALSE(read("<package><item/>", Document::Strict).whole) << "no frame is known there";
}

TEST(MarkupError, AnEndTagTooLongForTheStackStillEndsTheParse) {
  const Reading got = read("<html><p>a</" + std::string(2100, 'n') + ">b</p></html>");
  EXPECT_EQ(got.tree, "<html><p>a");
  EXPECT_FALSE(got.whole);
}

// The end tag of an element past the reported depth, and one that ends many at once.
TEST(MarkupError, AnEndTagEndsElementsPastTheReportedDepth) {
  std::string doc = "<html>";
  std::string tree = "<html>";
  for (int i = 1; i < 70; ++i) {
    doc += i == 60 ? "<b>" : "<i>";
    if (i < 64) tree += i == 60 ? "<b>" : "<i>";
  }
  doc += "x</b>y</html>";
  tree += "x</i></i></i></b>y";
  for (int i = 1; i < 60; ++i) tree += "</i>";
  tree += "</html>";
  const Reading got = read(doc);
  EXPECT_EQ(got.tree, tree);
  EXPECT_TRUE(got.whole);
}

// A caller that has what it came for stops in any callback, also in one of several that a single tag brings.
TEST(MarkupError, NothingIsReportedAfterAStopInsideAnEndTag) {
  struct Stopper {
    SaxParser parser;
    std::string tree;
  } s;
  ASSERT_TRUE(s.parser.init(
      &s, [](void* ud, const char* name, const char**) { static_cast<Stopper*>(ud)->tree += '<' + std::string(name); },
      [](void* ud, const char* name) {
        auto& self = *static_cast<Stopper*>(ud);
        self.tree += '/' + std::string(name);
        if (std::string(name) == "i") self.parser.stop();
      },
      nullptr, nullptr, /*htmlVoidTagRepair=*/true));
  const std::string doc = "<html><p><b><i>a</p><p>b</p></html>";
  EXPECT_TRUE(s.parser.feed(reinterpret_cast<const uint8_t*>(doc.data()), doc.size()));
  EXPECT_TRUE(s.parser.finalize());
  EXPECT_EQ(s.tree, "<html<p<b<i/i");
}

// ---------------------------------------------------------------------------
// Start tags
// ---------------------------------------------------------------------------

TEST(MarkupError, AnUnquotedValueIsRead) {
  expectMended({
      {"<html><p class=a>b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><p class=a id=b >c</p></html>", "<html><p class=a id=b>c</p></html>"},
      {"<html><p class= a>b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><a href=http://a.b/c?d=1&e=2#f>g</a></html>", "<html><a href=http://a.b/c?d=1&e=2#f>g</a></html>"},
      {"<html><a href=a&b/c>d</a></html>", "<html><a href=a&b/c>d</a></html>"},
      {"<html><a title=a&amp;b&eacute;c>d</a></html>",
       "<html><a title=a&b\xC3\xA9"
       "c>d</a></html>"},
      {"<html><a title=&quot;a>d</a></html>", "<html><a title=\"a>d</a></html>"},
      {"<html><p class=>a</p></html>", "<html><p class=>a</p></html>"},
      // One quote of the two.
      {"<html><p class=a\">b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><p class=a b\" id='c'>d</p></html>", "<html><p class=a b= id=c>d</p></html>"},
  });
}

// "/>" behind an unquoted value: of an element that is always empty, and of a strict document's, it is the end. Another
// one's value ends in the '/', as in every browser: an address often does.
TEST(MarkupError, ASlashBehindAnUnquotedValueClosesWhatCanBeEmpty) {
  expectMended({
      {"<html><p>a<img src=b.jpg/>c</p></html>", "<html><p>a<img src=b.jpg></img>c</p></html>"},
      {"<html><p>a<img src=b.jpg>c</p></html>", "<html><p>a<img src=b.jpg></img>c</p></html>"},
      {"<html><p>a<img src=b&c/>d</p></html>", "<html><p>a<img src=b&c></img>d</p></html>"},
      {"<html><p>a<br clear=/>c</p></html>", "<html><p>a<br clear=></br>c</p></html>"},
      {"<html><a href=http://a.b/>c</a>d</html>", "<html><a href=http://a.b/>c</a>d</html>"},
  });
  expectMended({{"<r><item href=a.b/><item href=c/d /><item id=''/></r>",
                 "<r><item href=a.b></item><item href=c/d></item><item id=></item></r>"}},
               Document::Strict);
}

TEST(MarkupError, AnAttributeWithoutAValueHasAnEmptyOne) {
  expectMended({
      {"<html><td nowrap>a</td></html>", "<html><td nowrap=>a</td></html>"},
      {"<html><td nowrap >a</td></html>", "<html><td nowrap=>a</td></html>"},
      {"<html><td nowrap id='x'>a</td></html>", "<html><td nowrap= id=x>a</td></html>"},
      {"<html><p>a<input disabled checked>b</p></html>", "<html><p>a<input disabled= checked=></input>b</p></html>"},
      {"<html><p>a<input disabled/>b</p></html>", "<html><p>a<input disabled=></input>b</p></html>"},
  });
}

TEST(MarkupError, AttributesWithoutASpaceBetweenThemAreTwo) {
  expectMended({
      {"<html><p class=\"a\"id=\"b\">c</p></html>", "<html><p class=a id=b>c</p></html>"},
      {"<html><p class='a'\"id='b'>c</p></html>", "<html><p class=a id=b>c</p></html>"},
      {"<html><p>a<img src=\"b\"alt=\"c\"/>d</p></html>", "<html><p>a<img src=b alt=c></img>d</p></html>"},
  });
}

TEST(MarkupError, WhatIsNoAttributeIsPassedOver) {
  expectMended({
      {"<html><p \"a\">b</p></html>", "<html><p a=>b</p></html>"},
      {"<html><p id='a' $ = class='b'>c</p></html>", "<html><p id=a class=b>c</p></html>"},
      {"<html><p>a<br \">b<br>c</p></html>", "<html><p>a<br></br>b<br></br>c</p></html>"},
      {"<html><p>a<br '/>b<br>c</p></html>", "<html><p>a<br></br>b<br></br>c</p></html>"},
      {"<html><p>a<br/ >b</p></html>", "<html><p>a<br></br>b</p></html>"},
      {"<html><p>a<br / / >b</p></html>", "<html><p>a<br></br>b</p></html>"},
      {"<html><p / class='a'>b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><p cl$ass='a'>b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><p < class='a'>b</p></html>", "<html><p class=a>b</p></html>"},
      {"<html><p>a<br <>b</p></html>", "<html><p>a<br></br>b</p></html>"},
  });
}

TEST(MarkupError, AStartTagWithoutItsEndEndsAtTheNextTag) {
  expectMended({
      {"<html><p <b>a</b></p></html>", "<html><p><b>a</b></p></html>"},
      {"<html><p class='a'<b>b</b></p></html>", "<html><p class=a><b>b</b></p></html>"},
      {"<html><p class='a' <b>b</b></p></html>", "<html><p class=a><b>b</b></p></html>"},
      {"<html><p nowrap<b>b</b></p></html>", "<html><p nowrap=><b>b</b></p></html>"},
      {"<html><p class=<b>b</b></p></html>", "<html><p class=><b>b</b></p></html>"},
      {"<html><p class=a<b>b</b></p></html>", "<html><p class=a><b>b</b></p></html>"},
      {"<html><p>a<img src='b' <br>c</p></html>", "<html><p>a<img src=b></img><br></br>c</p></html>"},
      {"<html><p>a<img src='b' </p><p>c</p></html>", "<html><p>a<img src=b></img></p><p>c</p></html>"},
      {"<html><p>a<img src='b'/<br/>c</p></html>", "<html><p>a<img src=b></img><br></br>c</p></html>"},
      {"<html><p id='a' <!-- b -->c</p></html>", "<html><p id=a>c</p></html>"},
  });
}

TEST(MarkupError, AnEndTagWithoutItsEndEndsAtTheNextTag) {
  expectMended({
      {"<html><p>a</p<p>b</p></html>", "<html><p>a</p><p>b</p></html>"},
      {"<html><p>a</p <p>b</p></html>", "<html><p>a</p><p>b</p></html>"},
      {"<html><p>a</b<i>b</i></p></html>", "<html><p>a<i>b</i></p></html>"},
      {"<html><p>a</<i>b</i></p></html>", "<html><p>a<i>b</i></p></html>"},
  });
}

// ---------------------------------------------------------------------------
// A missing quote
// ---------------------------------------------------------------------------

// The value runs on to the next quote, over the '>' and the text. What was read of it from the '>' on is the text.
TEST(MarkupError, AValueWithoutItsClosingQuoteEndsWithItsTag) {
  expectMended({
      {"<html><p class=\"a>b c</p><p class=\"d\">e</p></html>", "<html><p class=a>b c</p><p class=d>e</p></html>"},
      {"<html><p class='a>b <i>c</i></p></html>", "<html><p class=a>b <i>c</i></p></html>"},
      {"<html><p class=\">b</p></html>", "<html><p class=>b</p></html>"},
      {"<html><p id='x' class=\"a>b</p></html>", "<html><p id=x class=a>b</p></html>"},
      // What is in the text comes as it would there.
      {"<html><p class=\"a>b > c < d &amp; e&eacute;&bogus;\nf</p></html>",
       "<html><p class=a>b > c < d & e\xC3\xA9&bogus; f</p></html>"},
      // The text has quotes, which then end the value, or a '<' behind one.
      {"<html><p class=\"a>He said \"yes\" and</p></html>", "<html><p class=a>He said \"yes\" and</p></html>"},
      {"<html><p class='a>It's <b>b</b></p></html>", "<html><p class=a>It's <b>b</b></p></html>"},
      {"<html><p class=\"a>\"b,\"<b>c</b></p></html>", "<html><p class=a>\"b,\"<b>c</b></p></html>"},
      {"<html><p class=\"a>b\"</p></html>", "<html><p class=a>b\"</p></html>"},
      {"<html><p class=\"a>b \"&copy;c&amp;</p></html>",
       "<html><p class=a>b \"\xC2\xA9"
       "c&</p></html>"},
      // Elements that are always empty.
      {"<html><p><img src=\"a.jpg>b</p></html>", "<html><p><img src=a.jpg></img>b</p></html>"},
      {"<html><p><img src=\"a.jpg/>b</p></html>", "<html><p><img src=a.jpg></img>b</p></html>"},
      {"<html><p><img src='c' alt=\"a.jpg />b<br>c</p></html>",
       "<html><p><img src=c alt=a.jpg ></img>b<br></br>c</p></html>"},
      {"<html><p><a href=\"http://a.b/>c</a></p></html>", "<html><p><a href=http://a.b/>c</a></p></html>"},
  });
  expectMended({{"<r><item href='a.b/><item href='c'/></r>", "<r><item href=a.b></item><item href=c></item></r>"},
                {"<r><text id='a>b</text></r>", "<r><text id=a>b</text></r>"}},
               Document::Strict);
}

// A value whose quotes are right holds whatever it likes, if nothing behind it says otherwise.
TEST(MarkupError, AGoodValueWithAGreaterThanStaysWhole) {
  const Case kCases[] = {
      {"<html><p title=\"a > b\">c</p></html>", "<html><p title=a > b>c</p></html>"},
      {"<html><p title=\"a > b\" id='d'>c</p></html>", "<html><p title=a > b id=d>c</p></html>"},
      {"<html><p>a<img alt='->'/>c</p></html>", "<html><p>a<img alt=->></img>c</p></html>"},
      {"<html><p>a<img alt='->'>c</p></html>", "<html><p>a<img alt=->></img>c</p></html>"},
      {"<html><p title=\"a &lt; b > &lt;c\">c</p></html>", "<html><p title=a < b > <c>c</p></html>"},
  };
  for (const auto& [doc, tree] : kCases) {
    const Reading got = read(doc);
    EXPECT_EQ(got.tree, tree) << doc;
    EXPECT_TRUE(got.whole) << doc;
    EXPECT_FALSE(got.flags & SaxParser::kMarkupRepaired) << doc;
  }
  // Nor is a value with markup in it one without its quote: the '<' comes first there.
  expectMended({
      {"<html><p title=\"<i>a</i> b\">c</p></html>", "<html><p title=<i>a</i> b>c</p></html>"},
      {"<html><p title=\"a < b > c\" id='d'>e</p></html>", "<html><p title=a < b > c id=d>e</p></html>"},
      {"<html><p title='a <b' id='d'>e</p></html>", "<html><p title=a <b id=d>e</p></html>"},
      {"<html><p title='a <&amp; b'>e</p></html>", "<html><p title=a <& b>e</p></html>"},
  });
}

// As much of such a text is kept as the name stack has room for. Where that is not all, the document says so.
TEST(MarkupError, ALongTextInAValueIsKeptOrReportedMissing) {
  const std::string fits(1800, 'x');
  const Reading kept = read("<html><p class=\"a>" + fits + "</p><p>b</p></html>");
  EXPECT_EQ(kept.tree, "<html><p class=a>" + fits + "</p><p>b</p></html>");
  EXPECT_TRUE(kept.whole);
  EXPECT_FALSE(kept.flags & SaxParser::kTextLost);

  std::string longer;
  while (longer.size() < 3000) longer += "\xE4\xB8\xAD";
  const Reading cut = read("<html><p class=\"a>" + longer + "</p><p>b</p></html>");
  EXPECT_TRUE(cut.flags & SaxParser::kTextLost);
  const std::string head = "<html><p class=a>";
  const std::string tail = "</p><p>b</p></html>";
  ASSERT_GT(cut.tree.size(), head.size() + tail.size() + 1900);
  EXPECT_EQ(cut.tree.substr(0, head.size()), head);
  EXPECT_EQ(cut.tree.substr(cut.tree.size() - tail.size()), tail) << "what follows is read";
  const std::string text = cut.tree.substr(head.size(), cut.tree.size() - head.size() - tail.size());
  EXPECT_EQ(text.size() % 3, 0u) << "no piece of a character";
  EXPECT_EQ(text, longer.substr(0, text.size()));

  // Nothing is missing where the value was right after all.
  const Reading right = read("<html><p title=\"a>" + longer + "\">b</p></html>");
  EXPECT_TRUE(right.whole);
  EXPECT_FALSE(right.flags & SaxParser::kTextLost);
}

// ---------------------------------------------------------------------------
// The text, comments, and what is no text at all
// ---------------------------------------------------------------------------

TEST(MarkupError, ALessThanThatBeginsNoTagIsText) {
  expectMended({
      {"<html><p>a < b</p></html>", "<html><p>a < b</p></html>"},
      {"<html><p>a <3 b <> c <= d</p></html>", "<html><p>a <3 b <> c <= d</p></html>"},
      {"<html><p><$a</p></html>", "<html><p><$a</p></html>"},
      {"<html><p>a<<b>b</b></p></html>", "<html><p>a<<b>b</b></p></html>"},
      {"<html><p>a<<br>b</p></html>", "<html><p>a<<br></br>b</p></html>"},
      // A name behind it makes no tag yet, and keeps its letters.
      {"<html><p>A<Bc, d<E+f</p></html>", "<html><p>A<Bc, d<E+f</p></html>"},
      {"<html><p>a<b<c<i>d</i></p></html>", "<html><p>a<b<c<i>d</i></p></html>"},
      {"<html><p><Name@Example.org> <http://Example.org/a></p></html>",
       "<html><p><Name@Example.org> <http://Example.org/a></p></html>"},
      // A reference behind it.
      {"<html><p>a <&amp; b<&bogus; c<d&amp;e</p></html>", "<html><p>a <& b<&bogus; c<d&e</p></html>"},
  });
  expectMended({{"<r><title>A < B<C, d</title></r>", "<r><title>A < B<C, d</title></r>"}}, Document::Strict);
}

TEST(MarkupError, ACommentEndsWhereABrowserEndsIt) {
  expectMended({
      {"<html><p>a<!-- b -- c -->d</p></html>", "<html><p>ad</p></html>"},
      {"<html><p>a<!-- b --->d</p></html>", "<html><p>ad</p></html>"},
      {"<html><p>a<!------ b ------>d</p></html>", "<html><p>ad</p></html>"},
      {"<html><p>a<!-- b --!>d</p></html>", "<html><p>ad</p></html>"},
      {"<html><p>a<!- b ->c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<!b>c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<? b>c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<?b$>c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<?xml version='1.0'?>c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<?xml?>c<?b?c?\?>d</p></html>", "<html><p>acd</p></html>"},
  });
}

TEST(MarkupError, ANulIsPassedOver) {
  const std::string nul(1, '\0');
  for (const auto& [doc, tree] : std::vector<std::pair<std::string, std::string>>{
           {"<html><p>a" + nul + "b</p>" + nul + nul + "<p>c</p></html>", "<html><p>ab</p><p>c</p></html>"},
           {"<html><p cl" + nul + "ass='a" + nul + "b'" + nul + ">c</p></html>", "<html><p class=ab>c</p></html>"},
           {"<html><p>a</" + nul + "p" + nul + "><!-- " + nul + "--" + nul + ">b</html>", "<html><p>a</p>b</html>"},
           {nul + "<html><p>a</p></html>", "<html><p>a</p></html>"},
           {"<html><p>a<b" + nul + "r>b&a" + nul + "mp;<hr></h" + nul + "r>c</p></html>",
            "<html><p>a<br></br>b&<hr></hr>c</p></html>"},
       }) {
    const Reading got = read(doc);
    EXPECT_EQ(got.tree, tree) << doc;
    EXPECT_TRUE(got.whole) << doc;
    EXPECT_TRUE(got.flags & SaxParser::kMarkupRepaired) << doc;
  }
}

// ---------------------------------------------------------------------------
// The frame of the file
// ---------------------------------------------------------------------------

TEST(MarkupError, WhatComesBeforeTheRootIsPassedOver) {
  const std::string body = "<html><p>a</p></html>";
  for (const char* const before : {
           "x<?xml version='1.0'?>",                         // stray letters
           "\xEF\xBB\xBF\xEF\xBB\xBF<?xml version='1.0'?>",  // two byte order marks
           "\xEF\xBB",                                       // half a one
           "\xFF\xFE",                                       // another encoding's
           "< ",
           "<<",
           "</p>",
           "<b,>",
           "<![if x]>",
           "<!DOCUMENT>",
           "<! >",
           "<?>",
           "<? xml?>",
           "&nbsp;",
           "<?xml version='1.0' encoding=utf-8?>",
           "<?xml version='2.0'?>",
           "<?xml version=1.0?>",
           "<?xml version='1.0'encoding='utf-8'?>",
           "<?xml encoding='utf-8'?>",
           "<?xml version='1.0' standalone='maybe'?>",
           "<?xml version='1.0'>",
           "<?xml$?>",
           "<?xml?>",
           // A DOCTYPE that has lost a quote, or its end.
           "<!DOCTYPE html PUBLIC '-//W3C//DTD XHTML 1.1//EN\">",
           "<!DOCTYPE html PUBLIC '-//W3C//DTD XHTML 1.1//EN' 'http://www.w3.org/x.dtd><!-- it's -->",
           "<!DOCTYPE html ",
           "<!DOCTYPE html\n<!-- a -->\n",
       }) {
    for (const Document kind : {Document::Html, Document::Strict}) {
      const Reading got = read(before + body, kind);
      EXPECT_EQ(got.tree, "<html><p>a</p></html>") << before;
      EXPECT_TRUE(got.whole) << before;
      // What stands for a character there means nothing, and was always passed over.
      EXPECT_EQ((got.flags & SaxParser::kMarkupRepaired) != 0, before[0] != '&') << before;
    }
  }
}

TEST(MarkupError, AnAsciiTextInUtf16IsRead) {
  const std::string doc = "<?xml version='1.0' encoding='utf-16'?>\n<html><p>a b</p></html>\n";
  for (const bool bigEndian : {false, true}) {
    std::string wide = bigEndian ? "\xFE\xFF" : "\xFF\xFE";
    for (const char c : doc) {
      if (bigEndian) wide += '\0';
      wide += c;
      if (!bigEndian) wide += '\0';
    }
    const Reading got = read(wide);
    EXPECT_EQ(got.tree, "<html><p>a b</p></html>");
    EXPECT_TRUE(got.whole);
  }
}

// A spine can hold a picture. None of its bytes is text.
TEST(MarkupError, AFileThatIsNoDocumentStaysOne) {
  const std::string html = "<html><p>a</p></html>";
  for (const std::string& doc :
       {std::string("\xFF\xD8\xFF\xE0\0\x10JFIF\0\x01", 12) + html, "\x89PNG\r\n\x1A\n" + html,
        "GIF89a\x20\x03\x58\x02" + html, "\x05" + html, std::string("no tag at all"), std::string("1 < 2")}) {
    const Reading got = read(doc);
    EXPECT_EQ(got.tree, "");
    EXPECT_FALSE(got.whole);
  }
}

// What Word leaves in its files.
TEST(MarkupError, AConditionInTheTextIsNone) {
  expectMended({
      {"<html><p>a<![if !supportLists]><b>b</b><![endif]>c</p></html>", "<html><p>a<b>b</b>c</p></html>"},
      {"<html><p>a<![CDAT[b]]>c</p></html>", "<html><p>ac</p></html>"},
      {"<html><p>a<?xml:namespace prefix = o ns = \"urn:x\" />b</p><p>c?>d</p></html>",
       "<html><p>ab</p><p>c?>d</p></html>"},
      {"<?xml:namespace prefix = o /><html><p>a</p></html>", "<html><p>a</p></html>"},
  });
  // XML has instructions of that name, and ends them as any other.
  const Reading strict = read("<a>b<?c:d e > f?>g</a>", Document::Strict);
  EXPECT_EQ(strict.tree, "<a>bg</a>");
  EXPECT_EQ(strict.flags, 0u);
}

TEST(MarkupError, AHeadEndsWhereTheTextBegins) {
  expectMended({
      {"<html><head><title>T</title><body><p>a</p></body></html>",
       "<html><head><title>T</title></head><body><p>a</p></body></html>"},
      {"<html><head><title>T<body><p>a</p></body></html>",
       "<html><head><title>T</title></head><body><p>a</p></body></html>"},
      // A <body> as well: the text is counted from there.
      {"<html><head><title>T</title><p>a</p><p>b</p></html>",
       "<html><head><title>T</title></head><body><p>a</p><p>b</p></body></html>"},
      {"<html><HEAD><META a=b><H1>a</H1></BODY></html>",
       "<html><head><meta a=b></meta></head><body><h1>a</h1></body></html>"},
  });
  for (const char* const good :
       {"<html><head><title>T</title><x:y><z/></x:y><script>a</script><noscript><p>b</p></noscript>"
        "</head><body><p>c</p></body></html>",
        "<html><p>a</p></html>", "<html><body><header><p>a</p></header></body></html>",
        "<html><head><script>'<body></body>'</script></head><body>a</body></html>"}) {
    EXPECT_EQ(read(good).flags, 0u) << good;
  }
}

// HTML lets a writer leave these out. In XML the second would be inside the first, and that is what the two mean in a
// document without an error: so it takes one, or more of them inside each other than anybody means.
TEST(MarkupError, AnEndTagThatHtmlLetsOneLeaveOutIsPutIn) {
  const std::string broken = "<html></x>";
  for (const auto& [doc, tree] : std::vector<Case>{
           {"<p>a<p>b<br/><p>c", "<p>a</p><p>b<br></br></p><p>c</p>"},
           {"<ul><li>a<li><p>b<li>c<ul><li>d</ul><li>e</ul>",
            "<ul><li>a</li><li><p>b</p></li><li>c<ul><li>d</li></ul></li><li>e</li></ul>"},
           {"<dl><dt>a<dd>b<dt>c</dl>", "<dl><dt>a</dt><dd>b</dd><dt>c</dt></dl>"},
           {"<table><tr><td>a<td><i>b<tr><th>c<td>d</table>",
            "<table><tr><td>a</td><td><i>b</i></td></tr><tr><th>c</th><td>d</td></tr></table>"},
           {"<table><thead><tr><th>a<tbody><tr><td>b</table>",
            "<table><thead><tr><th>a</th></tr></thead><tbody><tr><td>b</td></tr></tbody></table>"},
           // Not over the edge of a list or a table, nor a paragraph over another element.
           {"<ul><li>a<ul><li>b</ul></ul>", "<ul><li>a<ul><li>b</li></ul></li></ul>"},
           {"<table><tr><td>a<table><tr><td>b</table></table>",
            "<table><tr><td>a<table><tr><td>b</td></tr></table></td></tr></table>"},
           {"<p>a<div><p>b</div>", "<p>a<div><p>b</p></div></p>"},
       }) {
    const Reading got = read(broken + doc + "</html>");
    EXPECT_EQ(got.tree, "<html>" + std::string(tree) + "</html>") << doc;
    EXPECT_TRUE(got.whole) << doc;
  }
  // Without an error before it: up to three inside each other can be meant.
  const Reading three = read("<html><p>a<p>b<p>c</p></p></p></html>");
  EXPECT_EQ(three.tree, "<html><p>a<p>b<p>c</p></p></p></html>");
  EXPECT_EQ(three.flags, 0u);
  expectMended({
      {"<html><p>a<p>b<p>c<p>d<p>e</html>", "<html><p>a<p>b<p>c</p></p></p><p>d</p><p>e</p></html>"},
      {"<html><table><tr><td>a<tr><td>b<tr><td>c<tr><td>d</table></html>",
       "<html><table><tr><td>a<tr><td>b<tr><td>c</td></tr></td></tr></td></tr><tr><td>d</td></tr></table></html>"},
  });
  // A list of a thousand would have been too much for the name stack.
  std::string list = "<html><ul>";
  std::string items = "<html><ul><li>x<li>x<li>x</li></li></li>";
  for (int i = 0; i < 1000; ++i) {
    list += "<li>x";
    if (i >= 3) items += "<li>x</li>";
  }
  const Reading many = read(list + "</ul></html>");
  EXPECT_EQ(many.tree, items + "</ul></html>");
  EXPECT_TRUE(many.whole);
  EXPECT_FALSE(many.flags & SaxParser::kTruncMaxDepth);
}

// One that begins in the middle of a document takes over that errors came before.
TEST(MarkupError, AParserInTheMiddleOfADocumentIsToldOfItsErrors) {
  const std::string doc = "<table><tr><td>a<td>b</table>";
  for (const bool told : {false, true}) {
    std::string tree;
    SaxParser p;
    ASSERT_TRUE(p.init(
        &tree, [](void* ud, const char* name, const char**) { *static_cast<std::string*>(ud) += name; }, nullptr,
        nullptr, nullptr, /*htmlVoidTagRepair=*/true));
    if (told) p.expectErrors();
    EXPECT_TRUE(p.feed(reinterpret_cast<const uint8_t*>(doc.data()), doc.size()));
    EXPECT_TRUE(p.finalize());
    EXPECT_EQ(tree, "tabletrtdtd");
    EXPECT_EQ((p.truncationFlags() & SaxParser::kRepairNeedsStart) != 0, told);
  }
}

// Behind the root there is nothing in XML, and a browser shows it.
TEST(MarkupError, AnHtmlDocumentGoesOnBehindItsRoot) {
  expectMended({
      // No root at all: each element is one. The text is counted from the <body>.
      {"<h1>a</h1>\n<p>b</p>\n<p>c</p>", "<h1>a</h1><body><p>b</p>\n<p>c</p></body>"},
      {"<html><body><p>a</p></body></html><p>b</p><p>c</p>",
       "<html><body><p>a</p></body></html><body><p>b</p><p>c</p></body>"},
      {"<html><p>a</p></html></html><div><p>b</div></body>", "<html><p>a</p></html><body><div><p>b</p></div></body>"},
      // Two files in one.
      {"<?xml version='1.0'?><!DOCTYPE html><html><body>a</body></html>\n<?xml version='1.0'?><!DOCTYPE html>"
       "<html><body>b</body></html>\n",
       "<html><body>a</body></html><html><body>b</body></html>"},
      {"<html><p>a</p></html> b <i>c</i> d", "<html><p>a</p></html><body>b <i>c</i> d</body>"},
      {"<html><p>a</html>b</p>c</body></html>\n", "<html><p>a</p></html><body>bc</body>"},
      {"<html><p>a</p></html>x", "<html><p>a</p></html><body>x</body>"},
      {"<p>a<p>b<p>c<p>d</p>", "<p>a<p>b<p>c</p></p></p><body><p>d</p></body>"},
  });
  for (const char* const rest :
       {"<", "</", "</bod", "<b,", "&amp;", "&", "& <!x", "\xEF\xBB\xBF", "\xEF\xBB\xBF<?xml?>", "\x05\x05<p>b</p>"}) {
    const Reading got = read(std::string("<html><p>a</p></html>") + rest);
    EXPECT_EQ(got.tree, "<html><p>a</p></html>") << rest;
    EXPECT_TRUE(got.whole) << rest;
  }
  for (const char* const rest : {"<p>b</p>", "x<p>b</p>", "</p><p>b</p>", "<!DOCTYPE a><p>b</p>"}) {
    const Reading strict = read(std::string("<a>c</a>") + rest, Document::Strict);
    EXPECT_EQ(strict.tree, "<a>c</a>") << rest;
    EXPECT_TRUE(strict.whole) << rest;
    EXPECT_EQ(strict.flags, static_cast<uint32_t>(SaxParser::kTrailingDataIgnored)) << rest;
  }
  // Comments and white space are no error there.
  const Reading good = read("<html><p>a</p></html>\n<!-- b --><?c d?>\n");
  EXPECT_TRUE(good.whole);
  EXPECT_EQ(good.flags, 0u);
}

// ---------------------------------------------------------------------------
// What is lost
// ---------------------------------------------------------------------------

// A tag or a "<!" that lacks its '>' takes what is behind it, in a browser up to the next '>'. Here it ends at the next
// '<', and the text in it is reported lost.
TEST(MarkupError, TextThatATagWithoutItsEndTookIsReportedLost) {
  for (const auto& [doc, tree] : std::vector<Case>{
           {"<html><p>a <b c d</p><p>e</p></html>", "<html><p>a <b c= d=></b></p><p>e</p></html>"},
           {"<html><p>a</p b c<p>d</p></html>", "<html><p>a</p><p>d</p></html>"},
           {"<html><p>a</x b c<i>d</i></p></html>", "<html><p>a<i>d</i></p></html>"},
           {"<html><p>a <! b c</p><p>d</p></html>", "<html><p>a </p><p>d</p></html>"},
           {"<html><p>a <? b c</p><p>d</p></html>", "<html><p>a </p><p>d</p></html>"},
           {"Chapter One, in which <p>a</p>", "<p>a</p>"},
       }) {
    const Reading got = read(doc);
    EXPECT_EQ(got.tree, tree) << doc;
    EXPECT_TRUE(got.whole) << doc;
    EXPECT_TRUE(got.flags & SaxParser::kTextLost) << doc;
  }
  // None of this was text.
  for (const char* const doc : {
           "<html><p>a<br</p><p>b</p></html>",
           "<html><table><tr><td nowrap<b>a</b></td></tr></table></html>",
           "<html><p>a</p b='c'><p>d</p x ></html>",
           "<html><p>a<![if !b]>c<!DOCTYPE html>d<? e ?>f</p></html>",
           "<html><p a b c d>e</p></html>",
           "\xEF\xBB\xBF\xC3\xAF\xC2\xBB\xC2\xBF<?xml version=1.0<html><p>a</p></html>",
           "<html><p>a</p></html><! b c<p>d</p>",
       }) {
    const Reading got = read(doc);
    EXPECT_TRUE(got.whole) << doc;
    EXPECT_TRUE(got.flags & SaxParser::kMarkupRepaired) << doc;
    EXPECT_FALSE(got.flags & SaxParser::kTextLost) << doc;
  }
}

// ---------------------------------------------------------------------------
// Errors::Stop
// ---------------------------------------------------------------------------

TEST(MarkupError, AParserThatStopsAtErrorsReadsNothingPastOne) {
  const Case kCases[] = {
      {"<html><p>a <i>b</p><p>c</p></html>", "<html><p>a <i>b"},
      {"<html><p>a</p></p><p>b</p></html>", "<html><p>a</p>"},
      {"<html><p>a</ p>b</html>", "<html><p>a"},
      {"<html><body><p>a</p>", "<html><body><p>a</p>"},
      {"<html><p>a</p><p>b < c</p></html>", "<html><p>a</p><p>b "},
      {"<html><p>a</p><p class=b>c</p></html>", "<html><p>a</p>"},
      {"<html><p>a</p><p class='b'id='c'>c</p></html>", "<html><p>a</p>"},
      {"<html><p>a</p><p class='b>c</p><p class='d'>e</p></html>", "<html><p>a</p>"},
      {"<html><p>a</p><!-- b -- c --><p>c</p></html>", "<html><p>a</p>"},
      {"x<html><p>a</p></html>", ""},
      {"<!DOCTYPE html PUBLIC 'a><html><p>b</p></html>", ""},
      {"<html><p>a</p><![if b]><p>c</p></html>", "<html><p>a</p>"},
      {"<html><head><p>a</p><body><p>b<p>c<p>d<p>e</body></html>", "<html><head><p>a</p><body><p>b<p>c<p>d<p>e"},
  };
  for (const auto& [doc, tree] : kCases) {
    for (const Document kind : {Document::Html, Document::Strict}) {
      const Reading got = read(doc, kind, SaxParser::Errors::Stop);
      EXPECT_EQ(got.tree, tree) << doc;
      EXPECT_FALSE(got.whole) << doc;
      EXPECT_FALSE(got.flags & SaxParser::kMarkupRepaired) << doc;
    }
  }
}

// What a document without an error comes to does not depend on it, and nothing is flagged.
TEST(MarkupError, AGoodDocumentIsReadTheSameEitherWay) {
  const std::string doc =
      "<?xml version='1.0' encoding='utf-8'?><!DOCTYPE html PUBLIC 'a' \"b\" [<!ENTITY c '<d>'>]><html><head><meta "
      "a='b'></head><body><table><tr><td><ul><li>a<br>b</li></ul>"
      "</td></tr></table><!-- c --><p x='1'>d &amp; e</p></body></html>\n";
  const Reading on = read(doc);
  EXPECT_TRUE(on == read(doc, Document::Html, SaxParser::Errors::Stop));
  EXPECT_TRUE(on.whole);
  EXPECT_EQ(on.flags, static_cast<uint32_t>(SaxParser::kVoidTagRepaired));
}
