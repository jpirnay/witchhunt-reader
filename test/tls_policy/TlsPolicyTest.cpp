// Which https requests verify the server, and which may continue unverified when its certificate
// cannot be verified (lib/SecureNet/include/TlsPolicy.h). HttpDownloader resolves every request
// through planTls(), SecureHttpClient every https hop of it through planHop(), and
// SecureClient::connect() retries through retryUnverified().
#include <TlsPolicy.h>
#include <gtest/gtest.h>

using crosspoint::planHop;
using crosspoint::planTls;
using crosspoint::TlsPlan;
using crosspoint::TlsPolicy;
using crosspoint::VerifiedConnectFailure;

namespace {
constexpr bool kSkip = true;
constexpr bool kCredentials = true;
constexpr bool kUnverifiable = true;

bool same(const TlsPlan& a, const TlsPlan& b) {
  return a.verify == b.verify && a.fallbackOnVerifyError == b.fallbackOnVerifyError;
}
constexpr TlsPlan kVerifyOnly{true, false};
constexpr TlsPlan kVerifyThenFallBack{true, true};
constexpr TlsPlan kUnverifiedOnly{false, false};
}  // namespace

// Firmware, and the release check that names it: verified whatever else holds, on every hop.
TEST(TlsPolicy, StrictIsNeverDowngraded) {
  for (const bool skip : {false, true}) {
    for (const bool credentials : {false, true}) {
      const TlsPlan plan = planTls(TlsPolicy::Strict, skip, credentials);
      EXPECT_TRUE(same(plan, kVerifyOnly)) << skip << credentials;
      for (const bool unverifiable : {false, true}) {
        EXPECT_TRUE(same(planHop(plan, credentials, unverifiable), kVerifyOnly)) << skip << credentials << unverifiable;
      }
    }
  }
}

TEST(TlsPolicy, VerifiedHasNoFallbackAndHonoursTheSkipSetting) {
  for (const bool credentials : {false, true}) {
    EXPECT_TRUE(same(planTls(TlsPolicy::Verified, false, credentials), kVerifyOnly));
    EXPECT_TRUE(same(planTls(TlsPolicy::Verified, kSkip, credentials), kUnverifiedOnly));
    EXPECT_TRUE(same(planHop(planTls(TlsPolicy::Verified, false, credentials), false, kUnverifiable), kVerifyOnly))
        << "the memo serves only a request that may fall back";
  }
}

TEST(TlsPolicy, UnverifiedNeverVerifies) {
  EXPECT_TRUE(same(planTls(TlsPolicy::Unverified, false, false), kUnverifiedOnly));
  EXPECT_TRUE(same(planTls(TlsPolicy::Unverified, kSkip, kCredentials), kUnverifiedOnly));
}

// An OPDS catalog without a login: verified first, unverified only if the certificate fails.
TEST(TlsPolicy, AnAnonymousRequestMayFallBack) {
  EXPECT_TRUE(same(planTls(TlsPolicy::VerifiedThenUnverified, false, false), kVerifyThenFallBack));
}

// The point of the policy's name: a password never goes over an unverified connection on its say-so.
TEST(TlsPolicy, ARequestWithCredentialsStaysVerified) {
  const TlsPlan plan = planTls(TlsPolicy::VerifiedThenUnverified, false, kCredentials);
  EXPECT_TRUE(same(plan, kVerifyOnly));
  for (const bool credentials : {false, true}) {
    EXPECT_TRUE(same(planHop(plan, credentials, kUnverifiable), kVerifyOnly))
        << "a server remembered as unverifiable is no reason to send a password unverified, and a hop of "
           "this request to another server, which the credentials do not follow, does not fall back either";
  }
}

// The user's own choice still reaches the policy, for a request with credentials too.
TEST(TlsPolicy, TheSkipSettingStillWorks) {
  EXPECT_TRUE(same(planTls(TlsPolicy::VerifiedThenUnverified, kSkip, false), kUnverifiedOnly));
  EXPECT_TRUE(same(planTls(TlsPolicy::VerifiedThenUnverified, kSkip, kCredentials), kUnverifiedOnly));
}

// A server that already took the fallback this session skips the ~3 s verify it would fail again;
// any other server of the request still verifies first.
TEST(TlsPolicy, AServerThatFailedBeforeGoesStraightToTheFallback) {
  EXPECT_TRUE(same(planHop(kVerifyThenFallBack, false, kUnverifiable), kUnverifiedOnly));
  EXPECT_TRUE(same(planHop(kVerifyThenFallBack, false, false), kVerifyThenFallBack));
}

// Whatever a caller asks for, a hop that sends credentials neither falls back nor takes the memo's
// shortcut: planTls() never gives such a request the fallback, and planHop() holds it per hop.
TEST(TlsPolicy, AHopWithCredentialsNeverFallsBack) {
  EXPECT_TRUE(same(planHop(kVerifyThenFallBack, kCredentials, false), kVerifyOnly));
  EXPECT_TRUE(same(planHop(kVerifyThenFallBack, kCredentials, kUnverifiable), kVerifyOnly));
}

// The fallback answers a certificate that cannot be verified, never a timeout, DNS or other error.
TEST(TlsPolicy, OnlyACertificateFailureIsRetriedUnverified) {
  EXPECT_TRUE(crosspoint::retryUnverified(kVerifyThenFallBack, VerifiedConnectFailure::Certificate));
  EXPECT_FALSE(crosspoint::retryUnverified(kVerifyThenFallBack, VerifiedConnectFailure::Other));
  EXPECT_FALSE(crosspoint::retryUnverified(kVerifyOnly, VerifiedConnectFailure::Certificate));
  const TlsPlan anonymous = planTls(TlsPolicy::VerifiedThenUnverified, false, false);
  const TlsPlan withLogin = planTls(TlsPolicy::VerifiedThenUnverified, false, kCredentials);
  EXPECT_TRUE(crosspoint::retryUnverified(anonymous, VerifiedConnectFailure::Certificate));
  EXPECT_FALSE(crosspoint::retryUnverified(withLogin, VerifiedConnectFailure::Certificate));
  EXPECT_FALSE(
      crosspoint::retryUnverified(planTls(TlsPolicy::Strict, false, false), VerifiedConnectFailure::Certificate));
}

// A cancelled handshake (SecureClient::setCancelCheck(): the X3/X4 sleep-events boot stops for a power press) is not
// tried again in any form: each retry is another handshake of up to 15 s.
TEST(TlsPolicy, ACancelledConnectIsNotRetriedUnverified) {
  EXPECT_FALSE(crosspoint::retryUnverified(kVerifyThenFallBack, VerifiedConnectFailure::Cancelled));
}

TEST(TlsPolicy, OnlyAFailureOutsideTheCertificateIsRetriedInTls12) {
  // Some TLS-1.2-only servers choke on a 1.3-capable hello; a certificate failure would only fail again.
  EXPECT_TRUE(crosspoint::retryInTls12(VerifiedConnectFailure::Other));
  EXPECT_FALSE(crosspoint::retryInTls12(VerifiedConnectFailure::Certificate));
  EXPECT_FALSE(crosspoint::retryInTls12(VerifiedConnectFailure::Cancelled));
}

// The plugin relay's request carries what the page gives it. A password grant sends its secret in the body with no
// header, and a cross-origin 307 or 308 keeps the body while the page drops the headers: judged by the headers alone,
// either went over the unverified fallback. A body, or a method that acts on the server, is a credential too.
TEST(TlsPolicy, ABodyOrAWriteIsACredential) {
  using crosspoint::requestCarriesCredentials;
  EXPECT_FALSE(requestCarriesCredentials("GET", false, false));
  EXPECT_FALSE(requestCarriesCredentials("HEAD", false, false));
  EXPECT_FALSE(requestCarriesCredentials("get", false, false));  // methods compare without case
  EXPECT_TRUE(requestCarriesCredentials("GET", true, false));    // an Authorization header, a cookie
  EXPECT_TRUE(requestCarriesCredentials("POST", false, true));   // a password grant's form
  EXPECT_TRUE(requestCarriesCredentials("GET", false, true));    // a body is a body, whatever the method
  for (const char* method : {"POST", "PUT", "PATCH", "DELETE", "OPTIONS", "MKCOL", "PROPFIND", "MOVE", "COPY"}) {
    EXPECT_TRUE(requestCarriesCredentials(method, false, false)) << method;
  }
  EXPECT_TRUE(requestCarriesCredentials("", false, false));  // no method named: not taken for a read
  // What planTls() then makes of the relay's policy.
  EXPECT_TRUE(same(planTls(TlsPolicy::VerifiedThenUnverified, false, requestCarriesCredentials("POST", false, true)),
                   kVerifyOnly));
  EXPECT_TRUE(same(planTls(TlsPolicy::VerifiedThenUnverified, false, requestCarriesCredentials("GET", false, false)),
                   kVerifyThenFallBack));
}

// --- UnverifiableHosts ---------------------------------------------------------------------------

TEST(UnverifiableHosts, RemembersHostsWithoutRegardToCase) {
  crosspoint::UnverifiableHosts hosts;
  EXPECT_FALSE(hosts.contains("www.gutenberg.org"));
  hosts.add("www.gutenberg.org");
  EXPECT_TRUE(hosts.contains("www.gutenberg.org"));
  EXPECT_TRUE(hosts.contains("WWW.Gutenberg.ORG"));
  EXPECT_FALSE(hosts.contains("m.gutenberg.org"));
  EXPECT_FALSE(hosts.contains(""));
  hosts.add("");
  EXPECT_FALSE(hosts.contains(""));
  hosts.clear();
  EXPECT_FALSE(hosts.contains("www.gutenberg.org"));
}

TEST(UnverifiableHosts, ForgetsTheOldestWhenFull) {
  crosspoint::UnverifiableHosts hosts;
  const char* names[] = {"a.example", "b.example", "c.example", "d.example", "e.example"};
  for (const char* name : names) hosts.add(name);
  EXPECT_FALSE(hosts.contains("a.example")) << "replaced by the fifth";
  for (int i = 1; i < 5; i++) EXPECT_TRUE(hosts.contains(names[i])) << names[i];
  hosts.add("c.example");  // already there: nothing moves
  hosts.add("f.example");
  EXPECT_FALSE(hosts.contains("b.example"));
  EXPECT_TRUE(hosts.contains("c.example"));
  EXPECT_TRUE(hosts.contains("f.example"));
}

// --- tlsPeer -------------------------------------------------------------------------------------

// The fallback line, the "earlier this session" line and the memo all name a server this way.
TEST(TlsPeer, IsTheHostAndAlwaysThePort) {
  EXPECT_EQ(crosspoint::tlsPeer("www.gutenberg.org", 443), "www.gutenberg.org:443");
  EXPECT_EQ(crosspoint::tlsPeer("192.168.0.113", 8443), "192.168.0.113:8443");
  EXPECT_EQ(crosspoint::tlsPeer("opds.example", 80), "opds.example:80");
}

// --- urlPeer -------------------------------------------------------------------------------------

// The certificate-date waiver line names the server a request goes to, never the credentials in its URL.
TEST(UrlPeer, NamesTheServerWithItsSchemesPort) {
  EXPECT_EQ(crosspoint::urlPeer("https://sync.crosspointreader.com/users/auth"), "sync.crosspointreader.com:443");
  EXPECT_EQ(crosspoint::urlPeer("https://sync.crosspointreader.com"), "sync.crosspointreader.com:443");
  EXPECT_EQ(crosspoint::urlPeer("http://192.168.0.113/opds?q=x#top"), "192.168.0.113:80");
  EXPECT_EQ(crosspoint::urlPeer("https://kosync.example:8443/syncs/progress"), "kosync.example:8443");
  EXPECT_EQ(crosspoint::urlPeer("https://opds.example?token=secret"), "opds.example:443");
}

TEST(UrlPeer, DropsTheUserInfo) {
  EXPECT_EQ(crosspoint::urlPeer("https://alice:p%40ss@calibre.example:8080/opds"), "calibre.example:8080");
  EXPECT_EQ(crosspoint::urlPeer("https://bob@calibre.example/"), "calibre.example:443");
}

TEST(UrlPeer, KeepsAnIpv6LiteralWhole) {
  EXPECT_EQ(crosspoint::urlPeer("https://[fd00::1]:8443/x"), "[fd00::1]:8443");
  EXPECT_EQ(crosspoint::urlPeer("http://[fd00::1]/x"), "[fd00::1]:80");
}

TEST(UrlPeer, IgnoresAPortThatIsNotOne) {
  EXPECT_EQ(crosspoint::urlPeer("https://example.org:99999/"), "example.org:443");
  EXPECT_EQ(crosspoint::urlPeer("https://example.org:http/"), "example.org:443");
  EXPECT_EQ(crosspoint::urlPeer("https://example.org:/"), "example.org:443");
  EXPECT_EQ(crosspoint::urlPeer("example.org/path"), "example.org:443");
}
