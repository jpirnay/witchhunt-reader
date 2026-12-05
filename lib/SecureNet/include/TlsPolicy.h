#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Which https transfers verify the server, and what happens when its certificate cannot be
// verified. The policy is chosen at each call site (HttpDownloader::TlsPolicy); planTls() turns it
// into what one request does. Kept apart from the TLS code so it can be host-tested.
namespace crosspoint {

enum class TlsPolicy : uint8_t {
  // Verify against the curated roots and abort if that fails, unless the user has turned "Skip
  // HTTPS validation (risky)" on. Named by a caller whose URL must not be reached unverified:
  // OPDS catalogs with a login, KOSync, and fonts, whose manifest holds the checksums of the files.
  Verified,
  // Always verified; the skip setting does not apply. For firmware, which the device executes, and
  // the release check that names it.
  Strict,
  // Never verified: no roots, no hostname check, one handshake. For public read-only data with no
  // secret to leak and nothing to authenticate (weather, geocoding, timezone, the hash-pinned web
  // bundle); also much cheaper, since the chain verify dominates a handshake on this chip.
  Unverified,
  // Verified first; a certificate that cannot be verified (no trusted root, a bad signature, a
  // name or date mismatch -- not a timeout, DNS or other connection failure) is retried once
  // unverified, and logged. Only for a request that carries no credentials: planTls() falls back
  // to Verified for one that does. HttpDownloader's default: anonymous OPDS, whose feeds and books
  // are public, and the plugin relay and fetch, whose hosts the curated roots need not cover. A
  // secret carried in a URL is not a credential here, so such a URL has to name Verified.
  VerifiedThenUnverified,
};

// What one request does under a policy.
struct TlsPlan {
  bool verify = true;                  // load the curated roots and verify the peer
  bool fallbackOnVerifyError = false;  // retry once unverified if the certificate cannot be verified
};

// skipValidation: the user's "Skip HTTPS validation (risky)" setting. sendsCredentials: the request
// carries a username or a password, or comes from a server entry that has either, or
// requestCarriesCredentials() says so.
TlsPlan planTls(TlsPolicy policy, bool skipValidation, bool sendsCredentials);

// Whether a request whose headers and body its caller passes on (the plugin relay, fetch-to-SD) is a
// credentialed one: it has headers (an Authorization, a cookie), a body (a password grant's form, a
// WebDAV PUT's file), or a method other than GET and HEAD, which acts on the server on the user's
// behalf. Judged by the headers alone, a password grant with none, or a body the page sent on after
// dropping the headers at a cross-origin 307 or 308, went over the unverified fallback. Methods
// compare without case.
bool requestCarriesCredentials(std::string_view method, bool hasHeaders, bool hasBody);

// What one https hop of a request does: a redirect can lead to another server, so SecureHttpClient
// decides this at each connect, for the server that connect reaches. The request's plan, except:
// - a hop that sends credentials never falls back, whatever the plan (planTls() gives such a request
//   no fallback anyway);
// - where the plan allows the fallback, a server whose certificate already failed to verify this
//   session (peerUnverifiable, UnverifiableHosts) goes straight to the unverified connection the
//   fallback would make: its verify would fail again and only cost time.
TlsPlan planHop(const TlsPlan& request, bool hopSendsCredentials, bool peerUnverifiable);

// Why a verified connect failed: in certificate verification, or anywhere else (DNS, TCP, a
// timeout, the handshake itself). Only the first is worth an unverified retry.
enum class VerifiedConnectFailure : uint8_t { Certificate, Other, Cancelled };

// Whether a verified connect that failed is retried once unverified (SecureClient::connect()).
inline bool retryUnverified(const TlsPlan& plan, const VerifiedConnectFailure failure) {
  return plan.fallbackOnVerifyError && failure == VerifiedConnectFailure::Certificate;
}

// Whether a connect attempt that failed is tried again TLS-1.2-only (SecureClient::connectAtVerify()): some
// TLS-1.2-only servers choke on a 1.3-capable hello. Not a certificate failure, which would fail again, nor a cancel.
inline bool retryInTls12(const VerifiedConnectFailure failure) { return failure == VerifiedConnectFailure::Other; }

// How the TLS log lines and UnverifiableHosts name a server: "host:port", the port always given, so
// a request to https://example.org/ and a redirect to https://example.org:443/ name one server.
std::string tlsPeer(std::string_view host, uint16_t port);

// tlsPeer() of the server a URL names: "https://user:pw@example.org/x" is "example.org:443". The user info is
// dropped, so the name is safe to log; the port is the scheme's (443, or 80 for http) unless the URL gives one.
std::string urlPeer(std::string_view url);

// The servers whose certificate could not be verified this session, for VerifiedThenUnverified: a
// later hop to one skips the verify it would fail, about 3 s of a handshake on this chip (planHop()).
// Checked and filled by SecureHttpClient at each https connect, under the server's tlsPeer() name.
// In RAM only, a few bytes: the FNV-1a hashes of up to kCapacity names, compared without case, the
// oldest replaced first. Never persisted, so a reboot verifies again.
class UnverifiableHosts {
 public:
  static constexpr size_t kCapacity = 4;

  bool contains(std::string_view host) const;
  void add(std::string_view host);
  void clear() { count_ = next_ = 0; }

 private:
  static uint32_t hashOf(std::string_view host);

  uint32_t hashes_[kCapacity] = {};
  uint8_t count_ = 0;
  uint8_t next_ = 0;  // the slot add() fills once all are taken
};

}  // namespace crosspoint
