// Host tests: an answer that request() keeps in memory, on a heap that has no room for it. The server decides how long
// an answer is, and a string that cannot grow restarts the C3 (-fno-exceptions). A sync server's URL typed wrong is
// enough: a web page answers instead of a few hundred bytes of JSON. The largest free block is the one
// test/epub_pipeline's esp_heap_caps.h reports.

#include <SecureHttpClient.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace {

FakeReply page(const std::string& body, const std::string& headers = "") {
  return {"HTTP/1.1 200 OK\r\n" + headers + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body,
          FakeReply::End::KeepOpen};
}

struct BufferedBody : ::testing::Test {
  crosspoint::SecureHttpClient http;
  void SetUp() override {
    FakeNet::reset();
    http.setTimeout(5000);
  }
};

TEST_F(BufferedBody, KeepsWhatTheHeapHasRoomFor) {
  const std::string html = "<!doctype html>" + std::string(15000, 'x');
  FakeNet::replies().push_back(page(html));
  const HostLargestFreeBlock heap(6000);
  EXPECT_EQ(http.GET("https://sync.example/users/auth"), 200);
  EXPECT_TRUE(http.bodyTruncated());
  EXPECT_LT(http.getBody().capacity(), 6000u);
  ASSERT_GE(http.getBody().size(), 15u);
  EXPECT_EQ(http.getBody(), html.substr(0, http.getBody().size()));
}

// What is not kept is still read, so the connection serves the next request.
TEST_F(BufferedBody, TheConnectionIsKeptAfterACutAnswer) {
  FakeNet::replies().push_back(page(std::string(15000, 'x')));
  FakeNet::replies().push_back(fakeOk());
  {
    const HostLargestFreeBlock heap(6000);
    EXPECT_EQ(http.GET("https://sync.example/a"), 200);
  }
  EXPECT_EQ(http.GET("https://sync.example/b"), 200);
  EXPECT_EQ(http.getBody(), "ok");
  EXPECT_FALSE(http.bodyTruncated());
  EXPECT_EQ(FakeNet::connects(), 1);
}

// An empty answer means something to a caller: a sync server that has nothing stored sends one, and the reader answers
// it with an upload. An answer the heap had no room for must not pass for that.
TEST_F(BufferedBody, AnAnswerWithNoRoomAtAllIsNotAnEmptyOne) {
  const std::string json =
      R"({"document":"abc","progress":"/body/DocFragment[20]","percentage":0.42})" + std::string(200, ' ');
  FakeNet::replies().push_back(page(json));
  const HostLargestFreeBlock heap(120);  // room for a short header line
  EXPECT_EQ(http.GET("https://sync.example/syncs/progress/abc"), 200);
  EXPECT_TRUE(http.bodyTruncated());
  ASSERT_FALSE(http.getBody().empty());
  EXPECT_LT(http.getBody().size(), 120u);
  EXPECT_EQ(http.getBody(), json.substr(0, http.getBody().size()));
}

// Enough of a web page to know it for one: a sync client must not take its 404 for "nothing stored".
TEST_F(BufferedBody, TheStartOfALongPieceIsKeptWhereAllOfItDoesNotFit) {
  const std::string html = "<!doctype html>" + std::string(3000, 'x');
  FakeNet::replies().push_back(
      {"HTTP/1.1 404 Not Found\r\nContent-Length: " + std::to_string(html.size()) + "\r\n\r\n" + html,
       FakeReply::End::KeepOpen});
  const HostLargestFreeBlock heap(400);
  EXPECT_EQ(http.GET("https://sync.example/syncs/progress/abc"), 404);
  EXPECT_TRUE(http.bodyTruncated());
  ASSERT_GE(http.getBody().size(), 128u);
  EXPECT_EQ(http.getBody(), html.substr(0, http.getBody().size()));
}

TEST_F(BufferedBody, AnEmptyAnswerNeedsNoRoom) {
  FakeNet::replies().push_back(page(""));
  const HostLargestFreeBlock heap(120);
  EXPECT_EQ(http.GET("https://sync.example/syncs/progress/abc"), 200);
  EXPECT_FALSE(http.bodyTruncated());
}

// Once cut, nothing later is added: a small last piece would fit, and leave a hole before it.
TEST_F(BufferedBody, NothingIsAddedAfterTheCut) {
  const std::string chunked =
      "64\r\n" + std::string(100, 'a') + "\r\n7d0\r\n" + std::string(2000, 'b') + "\r\n4\r\ntail\r\n0\r\n\r\n";
  FakeNet::replies().push_back(
      {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + chunked, FakeReply::End::KeepOpen});
  const HostLargestFreeBlock heap(1000);
  EXPECT_EQ(http.GET("https://sync.example/a"), 200);
  EXPECT_TRUE(http.bodyTruncated());
  EXPECT_EQ(http.getBody(), (std::string(100, 'a') + std::string(2000, 'b')).substr(0, http.getBody().size()));
}

TEST_F(BufferedBody, TakenBodyIsMovedOut) {
  FakeNet::replies().push_back(page(std::string(3000, 'x')));
  EXPECT_EQ(http.GET("https://sync.example/a"), 200);
  const char* const kept = http.getBody().data();
  const std::string taken = http.takeBody();
  EXPECT_EQ(taken.size(), 3000u);
  EXPECT_EQ(taken.data(), kept) << "a copy needs a second block of that size";
  EXPECT_TRUE(http.getBody().empty());
}

// A header line is the server's to decide as well. One this client ignores is skipped; the answer still arrives.
TEST_F(BufferedBody, AHeaderTheHeapHasNoRoomForIsSkipped) {
  FakeNet::replies().push_back(page("ok", "Content-Security-Policy: " + std::string(3500, 'p') + "\r\n"));
  size_t longest = 0;
  http.setResponseHeaderSink(
      [&longest](const std::string&, const std::string& value) { longest = std::max(longest, value.size()); });
  const HostLargestFreeBlock heap(1000);
  EXPECT_EQ(http.GET("https://sync.example/a"), 200);
  EXPECT_EQ(http.getBody(), "ok");
  EXPECT_LT(longest, 1000u);
}

// One it acts on would be acted on cut short, so the answer is refused, as it is past the line cap.
TEST_F(BufferedBody, AUsedHeaderTheHeapHasNoRoomForRefusesTheAnswer) {
  FakeNet::replies().push_back({"HTTP/1.1 302 Found\r\nLocation: https://cdn.example/" + std::string(3500, 'p') +
                                    "\r\nContent-Length: 0\r\n\r\n",
                                FakeReply::End::KeepOpen});
  FakeNet::replies().push_back(fakeOk());
  const HostLargestFreeBlock heap(1000);
  EXPECT_LT(http.GET("https://sync.example/a"), 0);
}

// Cut before its colon, a line does not even say which header it was. This one says how the body is framed. The status
// line without a reason (Tomcat sends it so) needs no block; one with it has already made room for the name.
TEST_F(BufferedBody, AHeaderCutInItsNameRefusesTheAnswer) {
  FakeNet::replies().push_back(
      {"HTTP/1.1 200 \r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n", FakeReply::End::Close});
  const HostLargestFreeBlock heap(80);
  EXPECT_LT(http.GET("https://sync.example/a"), 0);
}

}  // namespace
