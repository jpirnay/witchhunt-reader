// The clock from a web server's answer, where a network lets no NTP through (lib/hal/HttpDate.h, used by
// HalClock::syncNtp()). A wrong time is worse than none, so most of this is about what must not be believed.
#include <HttpDate.h>
#include <gtest/gtest.h>

#include <ctime>
#include <string>
#include <string_view>

using http_date::HeadReader;
using http_date::parse;

namespace {

int64_t epochOf(const std::string_view answer) {
  HeadReader head;
  for (const char c : answer) {
    if (!head.feed(c)) break;
  }
  return head.epoch();
}

constexpr int64_t kDec2026 = 1798584566;  // 2026-12-29 22:49:26 UTC

}  // namespace

TEST(HttpDate, ReadsTheFormServersSend) {
  EXPECT_EQ(parse("Sun, 06 Nov 1994 08:49:37 GMT"), 784111777);  // the example of RFC 9110
  EXPECT_EQ(parse("Tue, 29 Dec 2026 22:49:26 GMT"), kDec2026);
  EXPECT_EQ(parse("Tue, 29 Feb 2028 00:00:00 GMT"), 1835395200);
  EXPECT_EQ(parse("Fri, 01 Mar 2030 23:59:59 GMT"), 1898639999);
}

// Every day of the years the clock may be set to, against the C library.
TEST(HttpDate, AgreesWithTheCalendar) {
  constexpr const char* kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  for (time_t t = 1735689600 + 45296; t < 2524608000; t += 86400) {
    struct tm tm = {};
    gmtime_r(&t, &tm);
    char text[64];
    snprintf(text, sizeof(text), "%s, %02d %s %04d %02d:%02d:%02d GMT", kDays[tm.tm_wday], tm.tm_mday,
             kMonths[tm.tm_mon], tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
    ASSERT_EQ(parse(text), static_cast<int64_t>(t)) << text;
  }
}

TEST(HttpDate, RefusesEverythingElse) {
  EXPECT_EQ(parse(""), 0);
  EXPECT_EQ(parse("Sunday, 06-Nov-94 08:49:37 GMT"), 0);  // the two old forms no server may send any more
  EXPECT_EQ(parse("Sun Nov  6 08:49:37 1994"), 0);
  EXPECT_EQ(parse("Tue, 29 Dec 2026 22:49:26 CET"), 0);
  EXPECT_EQ(parse("Tue, 29 Dec 2026 22:49:26 GMT "), 0);
  EXPECT_EQ(parse("Tue, 29 Dez 2026 22:49:26 GMT"), 0);
  EXPECT_EQ(parse("Tue, 2x Dec 2026 22:49:26 GMT"), 0);
  EXPECT_EQ(parse("Tue, 00 Dec 2026 22:49:26 GMT"), 0);
  EXPECT_EQ(parse("Tue, 29 Dec 2026 24:49:26 GMT"), 0);
  EXPECT_EQ(parse("Tue, 29 Dec 2026 22:60:26 GMT"), 0);
}

TEST(HttpDate, TakesTheDateOfAnAnswerWithoutContent) {
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\nServer: x\r\n\r\n"), kDec2026);
  EXPECT_EQ(epochOf("HTTP/1.0 204\ndate:Tue, 29 Dec 2026 22:49:26 GMT  \n\n"), kDec2026);
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\nAge: 0\r\nDATE: Tue, 29 Dec 2026 22:49:26 GMT\r\n\r\n"), kDec2026);
}

// A sign-in page comes with the clock of the router that sent it.
TEST(HttpDate, ASignInPageGivesNoTime) {
  EXPECT_EQ(epochOf("HTTP/1.1 200 OK\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\n\r\n"), 0);
  EXPECT_EQ(epochOf("HTTP/1.1 302 Found\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\n\r\n"), 0);
  EXPECT_EQ(epochOf("Date: Tue, 29 Dec 2026 22:49:26 GMT\r\n\r\n"), 0);
}

TEST(HttpDate, AnAnswerFromACacheGivesNoTime) {
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\nAge: 86400\r\n\r\n"), 0);
}

// The connection ended, or the time for the answer did: Age could still have followed.
TEST(HttpDate, ACutHeadGivesNoTime) {
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\n"), 0);
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\n\r\n"), 0);  // no date at all
  EXPECT_EQ(epochOf(""), 0);
}

// Lines past the buffer are cut, and what they hold beyond it is not taken for a header of its own.
TEST(HttpDate, LongLinesDoNotDisturb) {
  const std::string filler(500, 'x');
  EXPECT_EQ(epochOf("HTTP/1.1 204 No Content\r\nReport-To: " + filler +
                    "Age: 9\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\n" + filler + "\r\n\r\n"),
            kDec2026);
}

TEST(HttpDate, NothingIsReadPastTheHead) {
  HeadReader head;
  const std::string_view answer = "HTTP/1.1 204 No Content\r\nDate: Tue, 29 Dec 2026 22:49:26 GMT\r\n\r\n";
  for (size_t i = 0; i + 1 < answer.size(); ++i) ASSERT_TRUE(head.feed(answer[i])) << i;
  EXPECT_FALSE(head.feed(answer.back()));
  EXPECT_FALSE(head.feed('x'));
  EXPECT_EQ(head.epoch(), kDec2026);
}
