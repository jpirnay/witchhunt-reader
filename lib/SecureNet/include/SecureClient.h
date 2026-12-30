#pragma once

// WitchReader SecureNet — TLS 1.3 secure client.
//
// Vendored/adapted from Free-Ink/freeink-sdk (MIT), libs/network/SecureNet,
// and crosspoint-reader PR #2475. This file is MIT; wolfSSL is GPL-2.0-or-later, so a
// firmware linked with it is passed on under the GPL-3.0 (LICENSES/README.md).
//
// WHY: the precompiled mbedTLS shipped in the pioarduino ESP-IDF package has
// TLS 1.3 compiled out as empty stubs, so esp_http_client / WiFiClientSecure
// cannot reach TLS-1.3-only servers (e.g. KOSync at sync.koreader.rocks).
// SecureClient is an Arduino Client wrapping a wolfSSL session over a plain
// WiFiClient transport, independent of the system mbedTLS.
//
// Cert policy (WitchReader): verified-first. connect() verifies the peer against
// the curated root set (see CrossPointRoots.h). On a *verification-class*
// failure it can log the fact and retry once with verification disabled
// (setAllowInsecureFallback(true); off by default, and only HttpDownloader's
// TlsPolicy::VerifiedThenUnverified turns it on, for requests without
// credentials). Non-verification failures (DNS/TCP/handshake) never trigger
// the insecure retry.
//
// OPT-IN: enable with -DFREEINK_NET_WOLFSSL=1 and add wolfSSL to lib_deps. With
// the flag off, this compiles to an inert stub (connect() returns 0) so the
// firmware builds without the wolfSSL dependency present.

#include <Arduino.h>
#include <Client.h>
#include <WiFiClient.h>

#include <cstddef>
#include <cstdint>

namespace crosspoint {

// True when `host` (a name or an IP literal) resolves; logs a failure. Asked before connecting
// because NetworkClient::connect(host) tests hostByName() with `!`, and a failed lookup returns a
// negative code: it goes on to connect to 0.0.0.0 and waits out the timeout. Ported from
// Free-Ink/freeink-sdk 7ca28e5 (Arthur Tazhitdinov).
bool hostResolves(const char* host);

class SecureClient : public Client {
 public:
  SecureClient() = default;
  ~SecureClient() override;

  // Certificate / verification configuration (applied before connect()).
  // rootCA is a (concatenated) PEM string; not copied — must outlive the client.
  void setCACert(const char* rootCA) { _rootCA = rootCA; }
  // Skip peer verification entirely: no trust store, no hostname check, and
  // lastConnectWasInsecure() reports it. Takes a bool because the client is reused
  // across requests, so the caller must be able to turn it back off.
  void setInsecure(bool insecure = true) { _insecure = insecure; }
  // When true and a CA is set, a verification-class handshake failure is retried
  // once with verification disabled (logged). Off by default: fail closed.
  void setAllowInsecureFallback(bool allow) { _allowInsecureFallback = allow; }
  // Keep CA-chain, signature, and hostname verification enabled, but tolerate certificate
  // notBefore/notAfter errors because the device has no trustworthy wall clock. Unlike the
  // insecure fallback this waives exactly one property: every non-date verification failure
  // stays fatal. Off by default — callers turn it on when the clock is not authoritative
  // (HalClock::waiveCertificateDates(): not NTP in this boot, not a hardware RTC), since a clock
  // restored from NVS can be days behind a server's renewed certificate (issue #766).
  //
  // This has to act in TWO places, which is easy to get wrong:
  //   1. loading the trust store. wolfSSL_CTX_load_verify_buffer() date-checks the ROOTS as it
  //      parses them, so on a 1970 clock every curated root's notBefore is "in the future" and
  //      the store fails to load outright — before any handshake, so no verify callback can
  //      rescue it and no verification error is even produced to classify.
  //   2. the handshake itself, for the peer chain, via a verify callback.
  // Approach adapted from the Kapfilm/witchhunt-reader fork, which had (2); (1) is what makes
  // it actually work on a cold-booted RTC-less board.
  void setAllowCertificateDateErrors(bool allow) { _allowCertificateDateErrors = allow; }
  // Asked before the TCP connect and at each poll of the handshake: true ends the connect, with no TLS 1.2 retry and
  // no unverified fallback, and lastConnectCancelled() says so. A DNS lookup or a TCP connect under way is not asked.
  // SecureHttpClient passes its cancel check on (SecureHttpClient::setCancelCheck()). nullptr asks nothing.
  void setCancelCheck(bool (*check)()) { _cancelCheck = check; }
  // True if the last connect() ended at the cancel check.
  bool lastConnectCancelled() const { return _connectCancelled; }
  // True if the last successful connect() fell back to an unverified handshake.
  bool lastConnectWasInsecure() const { return _lastWasInsecure; }
  // True if the last read() that failed hard on this connection could not allocate the buffer for
  // a TLS record (wolfSSL MEMORY_E). Cleared by the next connect().
  bool lastReadWasOutOfMemory() const;

  // Heap low-water sampled ACROSS the last handshake (free bytes / largest
  // contiguous block). Distinct from ESP.getMinFreeHeap() (all-time since boot):
  // this isolates what the TLS handshake itself cost. SIZE_MAX until a connect runs.
  size_t handshakeMinFree() const { return _handshakeMinFree; }
  size_t handshakeMinLargest() const { return _handshakeMinLargest; }

  // Connect + TLS handshake to host:port (SNI = host). Returns 1 on success.
  int connect(IPAddress ip, uint16_t port) override;
  int connect(const char* host, uint16_t port) override;

  size_t write(uint8_t b) override;
  size_t write(const uint8_t* buf, size_t size) override;
  int available() override;
  int read() override;
  int read(uint8_t* buf, size_t size) override;
  int peek() override;
  void flush() override;
  void stop() override;
  uint8_t connected() override;
  operator bool() override { return connected(); }

  // True if this build has wolfSSL TLS 1.3 support compiled in.
  static bool tls13Available();

 private:
  // verifyPeer: true = load the curated CA + WOLFSSL_VERIFY_PEER; false = VERIFY_NONE.
  int connectWithMethod(const char* host, uint16_t port, void* method, const char* label, bool verifyPeer);
  // One connect attempt at the given verification level, incl. the TLS1.2 retry.
  int connectAtVerify(const char* host, uint16_t port, bool verifyPeer);
  // The cancel check, asked during a connect; once it says stop, the connect stays cancelled.
  bool cancelAsked() {
    if (!_connectCancelled && _cancelCheck != nullptr && _cancelCheck()) _connectCancelled = true;
    return _connectCancelled;
  }

  bool (*_cancelCheck)() = nullptr;
  bool _connectCancelled = false;

  WiFiClient _transport;
  const char* _rootCA = nullptr;
  bool _insecure = false;
  bool _allowInsecureFallback = false;
  bool _allowCertificateDateErrors = false;
  bool _lastWasInsecure = false;
  int _lastConnectErr = 0;                 // wolfSSL_get_error() from the last failed handshake
  int _lastReadErr = 0;                    // wolfSSL_get_error() from the last hard read failure
  size_t _handshakeMinFree = SIZE_MAX;     // heap trough during the last handshake
  size_t _handshakeMinLargest = SIZE_MAX;  // largest-block trough during the last handshake
  void* _ssl = nullptr;                    // WOLFSSL*      (opaque; keeps wolfSSL headers out of here)
  void* _ctx = nullptr;                    // WOLFSSL_CTX*
  bool _connected = false;
};

}  // namespace crosspoint
