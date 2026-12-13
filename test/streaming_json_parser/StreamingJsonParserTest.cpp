#include <StreamingJsonParser.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace {
// Every string value of a document, in order, and whether the tokenizer rejected it.
struct Strings {
  std::vector<std::string> values;
  bool error = false;
};

Strings stringsOf(const std::string& json) {
  Strings out;
  JsonCallbacks cb{};
  cb.ctx = &out.values;
  cb.onString = [](void* ctx, const char* value, size_t len) {
    static_cast<std::vector<std::string>*>(ctx)->emplace_back(value, len);
  };
  StreamingJsonParser parser(cb);
  parser.feed(json.data(), json.size());
  out.error = parser.hasError();
  return out;
}
}  // namespace

TEST(StreamingJsonParserUnicode, DecodesBmpEscapesToUtf8) {
  const Strings s = stringsOf(R"(["café", "A", "€", "été"])");
  EXPECT_FALSE(s.error);
  EXPECT_EQ(s.values, (std::vector<std::string>{"caf\xC3\xA9", "A", "\xE2\x82\xAC", "\xC3\xA9t\xC3\xA9"}));
}

TEST(StreamingJsonParserUnicode, JoinsASurrogatePairIntoOneCodePoint) {
  // U+1F4D6 OPEN BOOK, as JSON writes it outside the BMP.
  const Strings s = stringsOf(R"(["📖"])");
  EXPECT_FALSE(s.error);
  EXPECT_EQ(s.values, (std::vector<std::string>{"\xF0\x9F\x93\x96"}));
}

TEST(StreamingJsonParserUnicode, ALoneSurrogateBecomesTheReplacementCharacter) {
  const Strings s = stringsOf(R"(["a\ud83db", "\udcd6", "\ud83d\n", "\ud83d"])");
  EXPECT_FALSE(s.error);
  EXPECT_EQ(s.values, (std::vector<std::string>{"a\xEF\xBF\xBD"
                                                "b",
                                                "\xEF\xBF\xBD", "\xEF\xBF\xBD\n", "\xEF\xBF\xBD"}));
}

TEST(StreamingJsonParserUnicode, AnEscapeSplitAcrossFeedsDecodes) {
  std::vector<std::string> values;
  JsonCallbacks cb{};
  cb.ctx = &values;
  cb.onString = [](void* ctx, const char* value, size_t len) {
    static_cast<std::vector<std::string>*>(ctx)->emplace_back(value, len);
  };
  StreamingJsonParser parser(cb);
  for (const char* part : {"[\"caf\\u0", "0e9\\ud8", "3d\\udc", "d6\"]"}) parser.feed(part, strlen(part));
  EXPECT_FALSE(parser.hasError());
  EXPECT_EQ(values, (std::vector<std::string>{"caf\xC3\xA9\xF0\x9F\x93\x96"}));
}

TEST(StreamingJsonParserUnicode, AnEscapeWithoutFourHexDigitsIsMalformed) {
  EXPECT_TRUE(stringsOf(R"(["\u00g9"])").error);
  EXPECT_TRUE(stringsOf(R"(["\u00e"])").error);
}

TEST(StreamingJsonParserUnicode, KeysDecodeToo) {
  std::string key;
  JsonCallbacks cb{};
  cb.ctx = &key;
  cb.onKey = [](void* ctx, const char* value, size_t len) { static_cast<std::string*>(ctx)->assign(value, len); };
  StreamingJsonParser parser(cb);
  const std::string json = R"({"résumé": 1})";
  parser.feed(json.data(), json.size());
  EXPECT_FALSE(parser.hasError());
  EXPECT_EQ(key, "r\xC3\xA9sum\xC3\xA9");
}
