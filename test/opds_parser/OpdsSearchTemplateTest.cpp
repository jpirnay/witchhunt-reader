#include <OpdsSearchTemplate.h>
#include <gtest/gtest.h>

using OpdsSearchTemplate::expand;
using OpdsSearchTemplate::percentEncode;

TEST(OpdsSearchTemplate, FillsAnOpenSearchTemplate) {
  EXPECT_EQ(expand("/search?q={searchTerms}", "jules%20verne"), "/search?q=jules%20verne");
  // Optional OpenSearch parameters expand to nothing.
  EXPECT_EQ(expand("/search?q={searchTerms}&page={startPage?}&n={count}", "x"), "/search?q=x&page=&n=");
  EXPECT_EQ(expand("/search?q={atom:searchTerms}", "x"), "/search?q=x");
}

TEST(OpdsSearchTemplate, FillsAnRfc6570FormStyleTemplate) {
  EXPECT_EQ(expand("/opds/search{?query}", "verne"), "/opds/search?query=verne");
  EXPECT_EQ(expand("https://h/search{?query,title,author}", "verne"), "https://h/search?query=verne");
  EXPECT_EQ(expand("/search?lang=fr{&query}", "verne"), "/search?lang=fr&query=verne");
  EXPECT_EQ(expand("/search{?title,author}", "verne"), "/search");  // no query variable: nothing to fill
}

TEST(OpdsSearchTemplate, LeavesAnUnbalancedBraceAsItIs) {
  EXPECT_EQ(expand("/search?q={searchTerms", "x"), "/search?q={searchTerms");
}

TEST(OpdsSearchTemplate, PercentEncodesAllButTheUnreservedCharacters) {
  EXPECT_EQ(percentEncode("Jules Verne"), "Jules%20Verne");
  EXPECT_EQ(percentEncode("a-b_c.d~e"), "a-b_c.d~e");
  EXPECT_EQ(percentEncode("caf\xC3\xA9/&?"), "caf%C3%A9%2F%26%3F");
}
