// Host tests: every wait of a request asks the cancel check (SecureHttpClient::setCancelCheck()), so a caller can stop
// a request when it has to rather than when the server answers or the timeout runs out. The X3/X4 sleep-events boot
// stops one for a power press: a monthwallpaper request there once waited 60 s for its answer. Over the scripted
// network of RangeDownloadTest (stubs/WiFiClient.h), whose delay() moves the clock.

#include <Arduino.h>
#include <SecureHttpClient.h>
#include <WiFiClient.h>
#include <gtest/gtest.h>

#include <string>

namespace {

using crosspoint::SecureHttpClient;

unsigned long cancelAt = 0;  // from this time on the check asks to stop
bool cancelFromThen() { return millis() >= cancelAt; }

FakeReply silent() { return {"", FakeReply::End::KeepOpen}; }

struct RequestCancel : ::testing::Test {
  SecureHttpClient http;
  std::string body;

  void SetUp() override {
    FakeNet::reset();
    http.setTimeout(60000);
    http.setCACert("roots");
  }
  void TearDown() override { SecureHttpClient::setCancelCheck(nullptr); }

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
