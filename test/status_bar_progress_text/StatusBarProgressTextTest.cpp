// The status bar's page counter and book percentage (StatusBarProgressText.h). A chapter file without a page of its
// own (an empty one, or one whose text is all hidden) was counted as page "1/0".
#include <gtest/gtest.h>

#include <string>

#include "components/StatusBarProgressText.h"

namespace {

using StatusBarProgressText::Parts;

std::string text(const Parts& parts) {
  char out[StatusBarProgressText::kMaxSize];
  StatusBarProgressText::format(out, sizeof(out), parts);
  return out;
}

Parts onPage3Of12(const bool counter, const bool percentage) {
  Parts parts;
  parts.counter = counter;
  parts.percentage = percentage;
  parts.page = 3;
  parts.pageCount = 12;
  parts.percent = 45;
  return parts;
}

TEST(StatusBarProgressText, ShowsWhatIsSwitchedOn) {
  EXPECT_EQ("3/12  45%", text(onPage3Of12(true, true)));
  EXPECT_EQ("3/12", text(onPage3Of12(true, false)));
  EXPECT_EQ("45%", text(onPage3Of12(false, true)));
  EXPECT_EQ("", text(onPage3Of12(false, false)));
}

TEST(StatusBarProgressText, MarksAnEstimatedCount) {
  Parts parts = onPage3Of12(true, true);
  parts.approximate = true;
  EXPECT_EQ("3/~12  45%", text(parts));
}

TEST(StatusBarProgressText, AChapterWithoutPagesHasNoCounter) {
  Parts parts = onPage3Of12(true, false);
  parts.page = 1;
  parts.pageCount = 0;
  EXPECT_EQ("", text(parts));
  parts.percentage = true;
  EXPECT_EQ("45%", text(parts)) << "the book's percentage stays";
}

TEST(StatusBarProgressText, TheTimeLeftComesLast) {
  Parts parts = onPage3Of12(true, true);
  parts.timeLeft = "~25m";
  EXPECT_EQ("3/12  45%  ~25m", text(parts));
  parts.percentage = false;
  EXPECT_EQ("3/12  ~25m", text(parts));
  parts.counter = false;
  EXPECT_EQ("~25m", text(parts));
}

TEST(StatusBarProgressText, TheLongestTextFits) {
  Parts parts = onPage3Of12(true, true);
  parts.page = parts.pageCount = 65535;
  parts.approximate = true;
  parts.percent = 100;
  parts.timeLeft = "~1193046h 28m";
  EXPECT_EQ("65535/~65535  100%  ~1193046h 28m", text(parts));
}

TEST(StatusBarProgressText, ATextTooLongIsCut) {
  Parts parts = onPage3Of12(true, true);
  parts.timeLeft = "~25m";
  char out[8];
  StatusBarProgressText::format(out, sizeof(out), parts);
  EXPECT_STREQ("3/12  4", out);
}

}  // namespace
