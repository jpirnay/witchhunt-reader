// Host tests: every wait of a request asks the cancel check (SecureHttpClient::setCancelCheck()), so a caller can stop
// a request when it has to rather than when the server answers or the timeout runs out. The X3/X4 sleep-events boot
// stops one for a power press: a monthwallpaper request there once waited 60 s for its answer. Over the scripted
// network of RangeDownloadTest (stubs/WiFiClient.h), whose delay() moves the clock.

#include <Arduino.h>
#include <RangeDownload.h>
#include <SecureHttpClient.h>
#include <WiFiClient.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using crosspoint::SecureHttpClient;

unsigned long cancelAt = 0;  // from this time on the check asks to stop
bool cancelFromThen() { return millis() >= cancelAt; }

// A press the watch accepted while bytes were flowing, so no wait asked yet: true once the body has begun.
const std::string* watchedBody = nullptr;
bool cancelOnceTheBodyBegan() { return watchedBody != nullptr && !watchedBody->empty(); }

FakeReply silent() { return {"", FakeReply::End::KeepOpen}; }

struct RequestCancel : ::testing::Test {
  SecureHttpClient http;
  std::string body;

  void SetUp() override {
    FakeNet::reset();
    http.setTimeout(60000);
    http.setCACert("roots");
  }
  void TearDown() override {
    SecureHttpClient::setCancelCheck(nullptr);
    watchedBody = nullptr;
  }

  void cancelIn(const unsigned long ms) {
    cancelAt = millis() + ms;
    SecureHttpClient::setCancelCheck(cancelFromThen);
  }
  int get(const char* url) {
    return http.get(url, [this](const uint8_t* d, const size_t n) {
      body.append(reinterpret_cast<const char*>(d), n);
      return true;
    });
  }
};

TEST_F(RequestCancel, WithoutACheckASilentServerIsWaitedOutToTheTimeout) {
  FakeNet::replies().push_back(silent());
  const unsigned long start = millis();
  EXPECT_EQ(get("http://quiet.example/x"), SecureHttpClient::ERR_TIMEOUT);
  EXPECT_GE(millis() - start, 60000u);
}

TEST_F(RequestCancel, AWaitForTheAnswerEndsAtTheCancel) {
  FakeNet::replies().push_back(silent());
  cancelIn(500);
  EXPECT_EQ(get("http://quiet.example/x"), SecureHttpClient::ERR_ABORTED);
  EXPECT_LT(millis() - cancelAt, 100u);
  EXPECT_EQ(FakeNet::requests().size(), 1u);
}

TEST_F(RequestCancel, AStalledBodyEndsAtTheCancel) {
  FakeNet::replies().push_back({"HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n0123456789", FakeReply::End::KeepOpen});
  cancelIn(500);
  EXPECT_EQ(get("https://slow.example/x"), SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(body, "0123456789");
  EXPECT_LT(millis() - cancelAt, 100u);
}

TEST_F(RequestCancel, APostWaitingForItsAnswerEndsAtTheCancel) {
  FakeNet::replies().push_back(silent());
  cancelIn(500);
  EXPECT_EQ(http.request("POST", "http://quiet.example/progress", std::string_view("{}"),
                         [](const uint8_t*, size_t) { return true; }),
            SecureHttpClient::ERR_ABORTED);
  EXPECT_LT(millis() - cancelAt, 100u);
}

TEST_F(RequestCancel, ACancelBeforeTheRequestMakesNoConnection) {
  cancelIn(0);
  EXPECT_EQ(get("http://any.example/x"), SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(FakeNet::connects(), 0);
}

TEST_F(RequestCancel, ABodyCutAfterTheCancelEndsAsACancel) {
  // The drop is seen before any wait asks; a pending cancel still names the end, so no caller retries it.
  FakeNet::replies().push_back({"HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n0123456789", FakeReply::End::Close});
  watchedBody = &body;
  SecureHttpClient::setCancelCheck(cancelOnceTheBodyBegan);
  EXPECT_EQ(get("https://slow.example/x"), SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(body, "0123456789");
}

TEST_F(RequestCancel, APostAnswerCutAfterTheCancelEndsAsACancel) {
  FakeNet::replies().push_back({"HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n0123456789", FakeReply::End::Close});
  watchedBody = &body;
  SecureHttpClient::setCancelCheck(cancelOnceTheBodyBegan);
  EXPECT_EQ(http.request("POST", "https://slow.example/progress", std::string_view("{}"),
                         [this](const uint8_t* d, const size_t n) {
                           body.append(reinterpret_cast<const char*>(d), n);
                           return true;
                         }),
            SecureHttpClient::ERR_ABORTED);
}

TEST_F(RequestCancel, ACancelBeforeAnOpenMakesNoConnection) {
  // open() connects ahead of a download's requests: a handshake there would hold the press to its end.
  cancelIn(0);
  EXPECT_FALSE(http.open("https://any.example/x"));
  EXPECT_EQ(FakeNet::connects(), 0);
}

size_t largestForChunks() { return 16372; }  // RangeDownloadTest's X3 figure: the download goes in ranges

TEST_F(RequestCancel, ADownloadCutAfterTheCancelIsNotReconnected) {
  // A range download reconnects (a full TLS handshake) after a dropped connection; not once the cancel came.
  std::string resource(20000, 'r');
  FakeNet::resource() = resource;
  FakeNet::serving() = true;
  FakeNet::faults()[0] = {1000, FakeReply::End::Close};
  watchedBody = &body;
  SecureHttpClient::setCancelCheck(cancelOnceTheBodyBegan);
  crosspoint::DownloadSink sink;
  sink.write = [this](const uint8_t* d, const size_t n) {
    body.append(reinterpret_cast<const char*>(d), n);
    return true;
  };
  sink.rewind = [this] {
    body.clear();
    return true;
  };
  crosspoint::ChunkSession session;
  EXPECT_EQ(crosspoint::downloadToSink(http, "https://slow.example/big.bmp", sink, session, &largestForChunks),
            SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(FakeNet::connects(), 1);
}

// The check says stop from its second ask on: the first is the request's own, before it connects; the second comes
// from inside the handshake (SecureClient::setCancelCheck()).
int asks = 0;
bool cancelFromTheSecondAsk() { return ++asks >= 2; }

TEST_F(RequestCancel, AHandshakeCancelledMidwayEndsTheRequestAsACancel) {
  FakeNet::replies().push_back(fakeOk());
  asks = 0;
  SecureHttpClient::setCancelCheck(cancelFromTheSecondAsk);
  EXPECT_EQ(get("https://slow.example/x"), SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(FakeNet::handshakes(), std::vector<std::string>{"slow.example:443 cancelled"});
  EXPECT_TRUE(FakeNet::requests().empty());
}

TEST_F(RequestCancel, AHandshakeCancelledMidwayFailsTheOpen) {
  asks = 0;
  SecureHttpClient::setCancelCheck(cancelFromTheSecondAsk);
  EXPECT_FALSE(http.open("https://slow.example/x"));
  EXPECT_EQ(FakeNet::handshakes(), std::vector<std::string>{"slow.example:443 cancelled"});
}

TEST_F(RequestCancel, ACancelledWaitOnAReusedConnectionIsNotRetried) {
  // A kept-alive connection that fails earns one more attempt on a fresh connection; a cancel does not.
  FakeNet::replies().push_back(fakeOk());
  ASSERT_EQ(get("http://quiet.example/a"), 200);
  FakeNet::replies().push_back(silent());
  cancelIn(500);
  EXPECT_EQ(get("http://quiet.example/b"), SecureHttpClient::ERR_ABORTED);
  EXPECT_EQ(FakeNet::requests().size(), 2u);
  EXPECT_EQ(FakeNet::connects(), 1);
}

}  // namespace
