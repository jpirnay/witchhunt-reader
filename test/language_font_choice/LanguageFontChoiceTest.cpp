// Which font draws a book in a script the reader's font may not draw, and which one its open offers to download
// (src/LanguageFontChoice.h): a .cpfont family has the letters of a shaped script and cannot shape them.
#include <gtest/gtest.h>

#include <ostream>

#include "LanguageFontChoice.h"

namespace LanguageFontChoice {

void PrintTo(const Family family, std::ostream* out) {
  *out << (family == Family::None ? "None" : family == Family::First ? "First" : "Second");
}

namespace {

constexpr ReaderFont kReaders[] = {ReaderFont::Lacks, ReaderFont::Cpfont, ReaderFont::Outline};
constexpr Held kHeld[] = {Held::Nothing, Held::Outline, Held::Cpfont, Held::OwnCpfont, Held::Refused, Held::Unread};

Choice chosen(const ReaderFont reader, const bool shapes, const Held first, const Held second) {
  return choose(reader, shapes, [&](const Family family) { return family == Family::First ? first : second; });
}

void expect(const Choice& choice, const Family drawnIn, const Family offer) {
  EXPECT_EQ(choice.drawnIn, drawnIn);
  EXPECT_EQ(choice.offer, offer);
}

// The report: CrossPoint's NotoSerifBengali.cpfont on the card, our NotoSansBengali installed beside it, a serif
// reader font. The book was drawn in the .cpfont family, its conjuncts broken.
TEST(LanguageFontChoice, AnInstalledTrueTypeFamilyGoesBeforeACpfontOfThePreferredStyle) {
  expect(chosen(ReaderFont::Lacks, true, Held::Cpfont, Held::Outline), Family::Second, Family::None);
  expect(chosen(ReaderFont::Lacks, true, Held::OwnCpfont, Held::Outline), Family::Second, Family::None);
}

TEST(LanguageFontChoice, AnInstalledTrueTypeFamilyGoesBeforeAReadersCpfontWithTheLetters) {
  expect(chosen(ReaderFont::Cpfont, true, Held::Outline, Held::Nothing), Family::First, Family::None);
  expect(chosen(ReaderFont::Cpfont, true, Held::Cpfont, Held::Outline), Family::Second, Family::None);
}

// Its letters are better than boxes until the family is there, and the book asks for it.
TEST(LanguageFontChoice, OnlyACpfontFamilyDrawsTheScriptAndTheTrueTypeOneIsOffered) {
  expect(chosen(ReaderFont::Lacks, true, Held::Cpfont, Held::Nothing), Family::First, Family::First);
  expect(chosen(ReaderFont::Lacks, true, Held::Nothing, Held::Cpfont), Family::Second, Family::First);
  expect(chosen(ReaderFont::Lacks, true, Held::Cpfont, Held::Cpfont), Family::First, Family::First);
}

TEST(LanguageFontChoice, AReadersCpfontWithTheLettersStaysUntilThen) {
  expect(chosen(ReaderFont::Cpfont, true, Held::Nothing, Held::Nothing), Family::None, Family::First);
  expect(chosen(ReaderFont::Cpfont, true, Held::Cpfont, Held::Cpfont), Family::None, Family::First);
}

// In our folder it is the reader's own, which an install would replace.
TEST(LanguageFontChoice, NoFamilyIsOfferedOverTheReadersOwnFiles) {
  expect(chosen(ReaderFont::Lacks, true, Held::OwnCpfont, Held::Nothing), Family::First, Family::Second);
  expect(chosen(ReaderFont::Lacks, true, Held::OwnCpfont, Held::Cpfont), Family::First, Family::Second);
  expect(chosen(ReaderFont::Lacks, true, Held::OwnCpfont, Held::OwnCpfont), Family::First, Family::None);
  expect(chosen(ReaderFont::Cpfont, true, Held::OwnCpfont, Held::OwnCpfont), Family::None, Family::None);
}

// One the card could not be read for may well be installed.
TEST(LanguageFontChoice, NothingIsOfferedAfterACardError) {
  for (const bool shapes : {false, true}) {
    expect(chosen(ReaderFont::Lacks, shapes, Held::Unread, Held::Nothing), Family::None, Family::None);
    expect(chosen(ReaderFont::Lacks, shapes, Held::Nothing, Held::Unread), Family::None, Family::None);
    expect(chosen(ReaderFont::Lacks, shapes, Held::Unread, Held::Outline), Family::Second, Family::None);
  }
  expect(chosen(ReaderFont::Lacks, true, Held::Cpfont, Held::Unread), Family::First, Family::None);
}

// The Font Manager takes it for installed: a yes to its offer downloaded nothing, and every open asked again.
TEST(LanguageFontChoice, AFamilyTheReaderCannotUseIsNotOfferedAgain) {
  for (const bool shapes : {false, true}) {
    expect(chosen(ReaderFont::Lacks, shapes, Held::Refused, Held::Nothing), Family::None, Family::Second);
    expect(chosen(ReaderFont::Lacks, shapes, Held::Refused, Held::Refused), Family::None, Family::None);
  }
}

// Chinese, Japanese, Korean and Hebrew are drawn letter by letter, so any family with the letters will do.
TEST(LanguageFontChoice, AScriptThatIsNotShapedTakesTheFirstFamilyThereIs) {
  expect(chosen(ReaderFont::Cpfont, false, Held::Outline, Held::Outline), Family::None, Family::None);
  expect(chosen(ReaderFont::Lacks, false, Held::Cpfont, Held::Outline), Family::First, Family::None);
  expect(chosen(ReaderFont::Lacks, false, Held::OwnCpfont, Held::Outline), Family::First, Family::None);
  expect(chosen(ReaderFont::Lacks, false, Held::Nothing, Held::Cpfont), Family::Second, Family::None);
  expect(chosen(ReaderFont::Lacks, false, Held::Nothing, Held::Nothing), Family::None, Family::First);
}

// Whatever the card holds: a reader's TrueType font with the letters is kept, an installed TrueType family leaves
// nothing to offer, and what is offered is no family that is there already or that is the reader's own.
TEST(LanguageFontChoice, HoldsForEveryCard) {
  for (const ReaderFont reader : kReaders) {
    for (const bool shapes : {false, true}) {
      for (const Held first : kHeld) {
        for (const Held second : kHeld) {
          SCOPED_TRACE(testing::Message() << "reader " << int(reader) << " shapes " << shapes << " first " << int(first)
                                          << " second " << int(second));
          const Choice choice = chosen(reader, shapes, first, second);
          const auto heldOf = [&](const Family family) { return family == Family::First ? first : second; };
          if (reader == ReaderFont::Outline) expect(choice, Family::None, Family::None);
          const bool installed = first == Held::Outline || second == Held::Outline;
          if (installed) {
            EXPECT_EQ(choice.offer, Family::None);
          }
          if (shapes && reader != ReaderFont::Outline && installed) {
            ASSERT_NE(choice.drawnIn, Family::None);
            EXPECT_EQ(heldOf(choice.drawnIn), Held::Outline);
          }
          if (choice.drawnIn != Family::None) {
            EXPECT_NE(heldOf(choice.drawnIn), Held::Nothing);
            EXPECT_NE(heldOf(choice.drawnIn), Held::Refused);
            EXPECT_NE(heldOf(choice.drawnIn), Held::Unread);
          }
          if (choice.offer != Family::None) {
            EXPECT_TRUE(heldOf(choice.offer) == Held::Nothing || heldOf(choice.offer) == Held::Cpfont);
          }
        }
      }
    }
  }
}

TEST(LanguageFontChoice, TheSecondFamilyIsReadOnlyWhenTheFirstDoesNotSettleIt) {
  int reads = 0;
  const auto counted = [&](const Family) {
    ++reads;
    return Held::Outline;
  };
  choose(ReaderFont::Outline, true, counted);
  EXPECT_EQ(reads, 0);
  choose(ReaderFont::Lacks, true, counted);
  EXPECT_EQ(reads, 1);
}

}  // namespace
}  // namespace LanguageFontChoice
