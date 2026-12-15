// How the book index tells books and authors apart, and the order authors file in
// (docs/design/library-index.md, "Identity, first seen and the New order" and "Authors").

#include <LibraryFormat.h>
#include <LibraryKeys.h>
#include <gtest/gtest.h>

#include <string>

namespace {

TEST(LibraryKeys, FoldLowercasesAndReducesLatinLettersToTheirBase) {
  EXPECT_EQ(LibraryKeys::fold("\xC3\x89mile Zola"), "emile zola");  // É
  EXPECT_EQ(LibraryKeys::fold("\xC3\x96"
                              "d\xC3\xB6n von Horv\xC3\xA1th"),
            "odon von horvath");                                                  // Ö ö á
  EXPECT_EQ(LibraryKeys::fold("\xC5\x81ukasz Orbitowski"), "lukasz orbitowski");  // Ł
  EXPECT_EQ(LibraryKeys::fold("Dvo\xC5\x99\xC3\xA1k"), "dvorak");                 // ř á
}

TEST(LibraryKeys, FoldSpellsOutLettersThatAreTwo) {
  EXPECT_EQ(LibraryKeys::fold("Stra\xC3\x9F"
                              "e"),
            "strasse");                                       // ß
  EXPECT_EQ(LibraryKeys::fold("\xC3\x86r\xC3\xB8"), "aero");  // Æ ø
  EXPECT_EQ(LibraryKeys::fold("\xC5\x92uvre"), "oeuvre");     // Œ
}

// macOS writes names decomposed: "O" followed by a combining diaeresis must file with "Ö".
TEST(LibraryKeys, FoldDropsCombiningMarksSoDecomposedNamesMatch) {
  EXPECT_EQ(LibraryKeys::fold("O\xCC\x88zil"), LibraryKeys::fold("\xC3\x96zil"));
  EXPECT_EQ(LibraryKeys::fold("O\xCC\x88zil"), "ozil");
}

// A pretty-printed OPF can leave line breaks inside a name (review minor M2 of plan 1).
TEST(LibraryKeys, FoldCollapsesWhitespaceRuns) {
  EXPECT_EQ(LibraryKeys::fold("  Ursula K.\n   Le\tGuin \xC2\xA0"), "ursula k. le guin");
}

TEST(LibraryKeys, FoldKeepsOtherScriptsAsTheyAre) {
  EXPECT_EQ(LibraryKeys::fold("\xD0\x9B\xD0\xB5\xD0\xB2"), "\xD0\x9B\xD0\xB5\xD0\xB2");  // Лев
}

// The sort key is the folded filing name with commas and full stops dropped, so a file-as written with
// and without them is one key.
TEST(LibraryKeys, FilingKeyFoldsAndDropsCommasAndStops) {
  EXPECT_EQ(LibraryKeys::filingKey("Le Guin, Ursula K."), "le guin ursula k");
  EXPECT_EQ(LibraryKeys::filingKey("Le Guin Ursula K"), "le guin ursula k");
  EXPECT_EQ(LibraryKeys::filingKey("Pratchett, Terry"), "pratchett terry");
  EXPECT_EQ(LibraryKeys::filingKey("\xC3\x89mile  Zola"), "emile zola");
  EXPECT_EQ(LibraryKeys::filingKey(""), "");
}

// The Authors list shows what it is sorted by: the filing name, as readable as the book gives it.
TEST(LibraryKeys, TheFilingNameIsTheFileAsAsWritten) {
  EXPECT_EQ(LibraryKeys::authorFilingName("Ursula K. Le Guin", "Le Guin, Ursula K."), "Le Guin, Ursula K.");
}

TEST(LibraryKeys, ANameWithACommaFilesAsWritten) {
  EXPECT_EQ(LibraryKeys::authorFilingName("Le Guin, Ursula K.", ""), "Le Guin, Ursula K.");
}

TEST(LibraryKeys, OtherwiseTheFilingNamePutsTheLastWordFirst) {
  EXPECT_EQ(LibraryKeys::authorFilingName("Terry Pratchett", ""), "Pratchett, Terry");
  EXPECT_EQ(LibraryKeys::authorFilingName("Homer", ""), "Homer");
  EXPECT_EQ(LibraryKeys::authorFilingName("", ""), "");
}

TEST(LibraryKeys, TheFilingNameTidiesItsSpacing) {
  EXPECT_EQ(LibraryKeys::authorFilingName("  Terry 	 Pratchett ", ""), "Pratchett, Terry");
  EXPECT_EQ(LibraryKeys::authorFilingName("Terry Pratchett", "  Pratchett,   Terry "), "Pratchett, Terry");
}

TEST(LibraryKeys, TheAuthorHashIgnoresCaseAccentsAndSpacing) {
  EXPECT_EQ(LibraryKeys::authorHash("\xC3\x89mile  Zola"), LibraryKeys::authorHash("emile zola"));
  EXPECT_NE(LibraryKeys::authorHash("Emile Zola"), LibraryKeys::authorHash("Emil Zola"));
  EXPECT_EQ(LibraryKeys::authorHash(""), library::AUTHOR_UNKNOWN);
  EXPECT_EQ(LibraryKeys::authorHash(" \n "), library::AUTHOR_UNKNOWN);
  EXPECT_NE(LibraryKeys::authorHash("Terry Pratchett"), library::AUTHOR_PENDING);
}

// One book may write its author surname first ("Abel,Barbara") where another writes "Barbara Abel"
// (seen on a library of 2,000 books, as two rows): one author either way, however the name is spaced
// or punctuated. Without a comma the order is the book's.
TEST(LibraryKeys, TheAuthorHashReadsANameWithOneCommaSurnameFirst) {
  EXPECT_EQ(LibraryKeys::authorHash("Abel,Barbara"), LibraryKeys::authorHash("Barbara Abel"));
  EXPECT_EQ(LibraryKeys::authorHash("Adams, Douglas"), LibraryKeys::authorHash("Douglas Adams"));
  EXPECT_EQ(LibraryKeys::authorHash("Tolkien, J. R. R."), LibraryKeys::authorHash("J.R.R. Tolkien"));
  EXPECT_EQ(LibraryKeys::authorHash("Adler-Olsen, Jussi"), LibraryKeys::authorHash("Jussi Adler Olsen"));
  EXPECT_NE(LibraryKeys::authorHash("Barbara Abel"), LibraryKeys::authorHash("Abel Barbara"));
  EXPECT_NE(LibraryKeys::authorHash("Terry Pratchett"), LibraryKeys::authorHash("Anne Pratchett"));
  EXPECT_EQ(LibraryKeys::authorHash(", "), library::AUTHOR_UNKNOWN);
  EXPECT_EQ(LibraryKeys::authorHash("..."), library::AUTHOR_UNKNOWN);
}

// Other scripts carry no case or punctuation to drop: their characters are the key.
TEST(LibraryKeys, TheAuthorHashKeepsOtherScripts) {
  EXPECT_EQ(LibraryKeys::authorHash("æä¸ æ¥æ¨¹"), LibraryKeys::authorHash("æä¸æ¥æ¨¹"));
  EXPECT_NE(LibraryKeys::authorHash("æä¸"), LibraryKeys::authorHash("æ¥æ¨¹"));
}

// An author written both ways shows one way, whichever entry the list keeps.
TEST(LibraryKeys, AFilingNameWithOneCommaHasOneSpaceAfterIt) {
  EXPECT_EQ(LibraryKeys::authorFilingName("Abel,Barbara", ""), "Abel, Barbara");
  EXPECT_EQ(LibraryKeys::authorFilingName("Barbara Abel", ""), "Abel, Barbara");
  EXPECT_EQ(LibraryKeys::authorFilingName("Terry Pratchett", "Pratchett ,Terry"), "Pratchett, Terry");
  EXPECT_EQ(LibraryKeys::authorFilingName("Smith, John, Jr.", ""), "Smith, John, Jr.");
}

TEST(LibraryKeys, ABooksIdentityIgnoresCaseButNotSizeOrName) {
  EXPECT_EQ(LibraryKeys::bookIdentity("Mort.epub", 1000), LibraryKeys::bookIdentity("MORT.EPUB", 1000));
  EXPECT_NE(LibraryKeys::bookIdentity("Mort.epub", 1000), LibraryKeys::bookIdentity("Mort.epub", 1001));
  EXPECT_NE(LibraryKeys::bookIdentity("Mort.epub", 1000), LibraryKeys::bookIdentity("Mort2.epub", 1000));
}

}  // namespace
