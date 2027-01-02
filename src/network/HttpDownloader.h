#pragma once
#include <HalStorage.h>
#include <TlsPolicy.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * HTTP client utility for fetching content and downloading files. Built on the
 * wolfSSL-backed SecureNet stack: https is verified against the curated
 * CrossPoint root set (TLS 1.3); plain http uses a WiFiClient passthrough
 * (transport is chosen from the URL scheme). Every https caller picks a
 * TlsPolicy — see the enum: the default browsing posture, fail-closed, or
 * explicitly unverified. Use fetchUrlVerified() for fail-closed streaming.
 */
class HttpDownloader {
 public:
  // Progress callback. Return false to abort the transfer.
  using ProgressCallback = std::function<bool(unsigned int downloaded, unsigned int total)>;
  // Called with each response chunk as it arrives; return false to abort.
  using DataCallback = std::function<bool(const uint8_t* data, size_t len)>;

  // Asked with each redirect's target URL before it is followed; false fails the transfer at the
  // 3xx (HTTP_ERROR). For fetching on behalf of something whose reach is fenced to an allowlist.
  using RedirectFilter = std::function<bool(const std::string& url)>;
  // Extra request headers (name, value). Credentials as SecureHttpClient::addHeader() treats them:
  // sent only to the origin a request starts at, and they make the transfer a credentialed one, so
  // VerifiedThenUnverified does not fall back to an unverified connection.
  using Headers = std::vector<std::pair<std::string, std::string>>;
  // Called with each response header (name as sent, value) before the body.
  using HeaderCallback = std::function<void(const std::string& name, const std::string& value)>;
  // A body chunk of request()'s answer, with the answer's status; return false to abort.
  using ResponseCallback = std::function<bool(int status, const uint8_t* data, size_t len)>;

  enum DownloadError {
    OK = 0,
    HTTP_ERROR,
    FILE_ERROR,
    ABORTED,
    AUTH_ERROR,  // HTTP 401 or 403: the server turned the credentials down, or wants some
  };

  /**
   * TLS verification posture for an https transfer: VerifiedThenUnverified (the default), Verified,
   * Strict or Unverified. See lib/SecureNet/include/TlsPolicy.h.
   *
   * A URL that must not be reached unverified says so by naming Verified or Strict. Everything else
   * falls back, which is safe for a password because the fallback is refused for a request with
   * credentials (planTls()). What it does not do is authenticate the server: an on-path attacker
   * who presents a bad certificate gets the retry, so anything fetched this way is no better than
   * plain http. Reaching a private-CA or self-signed server with credentials stays the user's
   * explicit "Skip HTTPS validation" choice.
   */
  using TlsPolicy = crosspoint::TlsPolicy;

  /**
   * Reusable HTTP+TLS session. Holding one of these across multiple
   * downloadToFile() calls keeps a single SecureHttpClient (and its wolfSSL
   * connection) alive, so the TLS handshake — the heap/CPU spike from the ECC
   * key exchange and RSA/ECDSA chain verify — runs once instead of per-file.
   * This is the structural fix for back-to-back HTTPS calls failing on a
   * fragmented heap.
   *
   * Usage: construct one, pass to downloadToFile(session, …) for every file
   * served by the same host. Destroying it closes the connection.
   *
   * Cross-host reuse is transparent (SecureHttpClient reopens when host/port
   * change) but defeats the heap win — group calls by host.
   */
  class Session {
   public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    struct Impl;
    Impl* impl() const { return impl_.get(); }

   private:
    std::unique_ptr<Impl> impl_;
  };

  /** The longest answer fetchUrl() collects in a string. A five-day forecast took 2.2 KB (2026-12-25). */
  static constexpr size_t MAX_TEXT_BYTES = 64 * 1024;

  /**
   * Fetch text content from a URL with optional credentials. False also for an answer over MAX_TEXT_BYTES, or one the
   * heap has no block for.
   */
  static bool fetchUrl(const std::string& url, std::string& outContent, const std::string& username = "",
                       const std::string& password = "", TlsPolicy tls = TlsPolicy::VerifiedThenUnverified);

  /**
   * Stream fetch. Returns the DownloadError rather than a bool so a caller can tell a refused
   * password (AUTH_ERROR) from any other failure. Mind the sense: OK is 0, so `!fetchUrl(...)`
   * is true on success.
   */
  static DownloadError fetchUrl(const std::string& url, Stream& stream, const std::string& username = "",
                                const std::string& password = "", TlsPolicy tls = TlsPolicy::VerifiedThenUnverified);

  static bool fetchUrl(const std::string& url, const DataCallback& onData, const std::string& username = "",
                       const std::string& password = "");

  /**
   * Streaming fetch variant with explicit abort semantics.
   *
   * When treatAbortAsSuccess is false (default behavior), a callback abort
   * (onData returns false) is treated as failure.
   *
   * When treatAbortAsSuccess is true, a callback abort maps to success.
   * This is used by metadata parsers that intentionally stop once required
   * fields are found, to avoid depending on full-body tail reads.
   */
  static bool fetchUrl(const std::string& url, const DataCallback& onData, bool treatAbortAsSuccess,
                       const std::string& username = "", const std::string& password = "",
                       const RedirectFilter& redirectAllowed = {});

  /**
   * Streaming fetch that ALWAYS fails closed on TLS verification failure — it
   * never falls back to an unverified connection. Use for security-critical
   * transfers (OTA firmware download) where an on-path attacker must not be able
   * to force a downgrade by presenting a bad certificate.
   */
  static bool fetchUrlVerified(const std::string& url, const DataCallback& onData, bool treatAbortAsSuccess = false,
                               const std::string& username = "", const std::string& password = "");

  /**
   * fetchUrlVerified() for a long download whose consumer can start over: restart() drops everything
   * onData has received so far and returns false if it cannot (a server that ignores Range partway
   * through sends the whole body again from byte 0). That makes the transfer eligible for Range
   * chunks on a tight heap, as downloadToFile() is, instead of 16 KB TLS records it may not have the
   * memory for. Strict: the skip-validation setting does not apply. ABORTED when onData stopped it.
   */
  static DownloadError fetchVerifiedRestartable(const std::string& url, const DataCallback& onData,
                                                const std::function<bool()>& restart);

  /**
   * Download a file to the SD card with optional credentials.
   *
   * Over https on a tight heap (largest free block under 40 KB: the C3 boards with Wi-Fi up), the
   * file is fetched in Range chunks of 1-6 KB on one kept-alive connection, so no TLS record can be
   * larger than a chunk plus its response headers; a server that ignores Range sends the whole file
   * instead, as before. The progress callback sees whole-file progress either way. A connection that
   * drops is made again and the file goes on from there, streamed or in chunks. See
   * lib/SecureNet/include/HttpRange.h.
   *
   * httpStatus, when given, receives the status of the server's last answer (the one a redirect
   * ends at), or 0 when none came: a failed download can say what the server said.
   * finalUrl, when given, receives the effective URL after any redirects (empty when none was
   * recorded).
   */
  static DownloadError downloadToFile(const std::string& url, const std::string& destPath,
                                      ProgressCallback progress = nullptr, const std::string& username = "",
                                      const std::string& password = "",
                                      TlsPolicy tls = TlsPolicy::VerifiedThenUnverified,
                                      const RedirectFilter& redirectAllowed = {}, const Headers& headers = {},
                                      int* httpStatus = nullptr, std::string* finalUrl = nullptr);

  /**
   * One request with any method, for the plugin relay: `headers` and `body` go out with it, the
   * response's headers reach onHeader and then its body onData, in chunks. No redirect is followed:
   * a 3xx comes back to the caller with its Location, as a browser's fetch(redirect: "manual") would.
   * No Range chunking either, so a large body on the C3's tight heap may not fit a TLS record; files
   * belong to downloadToFile(). Headers, a body or a method other than GET and HEAD make it a
   * credentialed request (crosspoint::requestCarriesCredentials()): VerifiedThenUnverified does not
   * fall back for it. Returns the HTTP status, or a negative SecureHttpClient error.
   */
  static int request(const char* method, const std::string& url, const Headers& headers, std::string_view body,
                     const HeaderCallback& onHeader, const ResponseCallback& onData, TlsPolicy tls);

  /**
   * POST body (of type contentType) to url and write the answer's body to destPath, as downloadToFile()
   * writes a GET's: into "<destPath>.part" first, moved into place only once it is all there. For a
   * service that answers a request with a file (an LCP fulfilment). Over request(), so no redirect
   * and no Range chunks: a large answer on the C3's tight heap may not fit a TLS record. The
   * progress callback's total is the answer's Content-Length, 0 when it names none. A status other
   * than 200 is HTTP_ERROR (AUTH_ERROR for 401 and 403), the answer's body not kept; httpStatus,
   * when given, receives it.
   */
  static DownloadError postToFile(const std::string& url, const char* contentType, std::string_view body,
                                  const std::string& destPath, ProgressCallback progress, TlsPolicy tls,
                                  int* httpStatus = nullptr);

  /**
   * Session-based variant. The first call on a fresh session opens the
   * connection (TLS handshake, cert verification, etc.); subsequent calls to
   * URLs on the same host reuse the open client and skip the handshake.
   */
  static DownloadError downloadToFile(Session& session, const std::string& url, const std::string& destPath,
                                      ProgressCallback progress = nullptr, const std::string& username = "",
                                      const std::string& password = "",
                                      TlsPolicy tls = TlsPolicy::VerifiedThenUnverified);

  /**
   * Forget the servers whose certificate failed to verify (VerifiedThenUnverified), as a reboot does. Called when a
   * Wi-Fi session ends (wifi_session::end()), so the next session verifies each server again.
   */
  static void forgetUnverifiableHosts();
};
