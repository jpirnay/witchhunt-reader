#include "SecureHttpClient.h"

#include <HeapFit.h>
#include <Logging.h>
#include <UrlTarget.h>
#include <WiFi.h>
#include <base64.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace crosspoint {

namespace {
bool isRedirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}
// 100 Continue, 103 Early Hints and the like come before the final response and say nothing about
// it (RFC 9110 §15.2). 101 is final: the connection has switched to another protocol.
bool isInterim(const int status) { return status >= 100 && status < 200 && status != 101; }
// RFC 9112 §6.3: these end with their header block, whatever Content-Length or Transfer-Encoding
// they carry (a 304, and a reply to HEAD, repeat the headers of the full response). Read as a body,
// one without a length waited out the timeout on a kept-alive connection for a close that never
// came, and the request failed: a KOSync server's 204 (BookLore/grimmory) did.
// From Free-Ink PR #65 by Dr. Foulad (1xx, 204, 304) and Free-Ink PR #212 by Justin Mitchell (HEAD).
bool hasNoBody(const char* method, const int status) {
  return (status >= 100 && status < 200) || status == 204 || status == 304 || strcmp(method, "HEAD") == 0;
}
std::string toLowerAscii(const std::string& s) {
  std::string r(s);
  for (char& c : r) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
  return r;
}
// The response headers readHeaders() acts on, by lower-case name. Keep it in step with readHeaders().
bool isUsedHeader(const std::string& name) {
  return name == "content-length" || name == "transfer-encoding" || name == "connection" || name == "location" ||
         name == "content-range";
}
bool equalsIgnoreCaseAscii(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (::tolower(static_cast<unsigned char>(a[i])) != ::tolower(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}
// Not allowed on a request line as it is. A URL reaches this client as a plugin or a feed wrote it,
// so a space or a UTF-8 byte would make a request the server refuses, and a line break would end the
// request line and start a header of the URL's own.
bool unsafeOnRequestLine(const unsigned char c) {
  return c <= 0x20 || c >= 0x7F || strchr("\"<>\\^`{|}", c) != nullptr;
}

bool isHexDigit(const char c) { return isxdigit(static_cast<unsigned char>(c)) != 0; }

// What is already escaped stays as it is, so nothing is escaped twice. Ported from crosspoint-reader
// (encodeUnsafeUrlChars, #2475 by Justin Mitchell; #4196 by Arthur Tazhitdinov added control bytes
// for plugins), moved here so every request goes through it.
std::string escapedForRequestLine(const std::string& path) {
  std::string out;
  out.reserve(path.size());
  for (size_t i = 0; i < path.size(); i++) {
    const auto c = static_cast<unsigned char>(path[i]);
    const bool escaped = c == '%' && i + 2 < path.size() && isHexDigit(path[i + 1]) && isHexDigit(path[i + 2]);
    if (escaped || (c != '%' && !unsafeOnRequestLine(c))) {
      out += static_cast<char>(c);
    } else {
      char encoded[4];
      snprintf(encoded, sizeof(encoded), "%%%02X", c);
      out += encoded;
    }
  }
  return out;
}

bool (*cancelCheck)() = nullptr;  // setCancelCheck()

}  // namespace

void SecureHttpClient::setCancelCheck(bool (*check)()) { cancelCheck = check; }

bool SecureHttpClient::cancelRequested() {
  if (!_cancelled && cancelCheck != nullptr && cancelCheck()) _cancelled = true;
  return _cancelled;
}

// splitUrl() reads the URL, as the plugin allowlists do, so this connects to the host they judged.
// It takes only the bytes of a host name into the host, which goes on the Host line as it stands
// (no escape exists for a host).
bool SecureHttpClient::parseUrl(const std::string& in, Url& out) {
  UrlTarget target;
  if (!splitUrl(in, target)) return false;
  out.scheme = toLowerAscii(std::string(target.scheme));
  out.host = std::string(target.host);
  out.port = target.port;
  // A query or fragment straight after the host ("https://example.org?q=1") still asks for "/".
  out.path =
      target.rest.empty() || target.rest.front() != '/' ? "/" + std::string(target.rest) : std::string(target.rest);
  return true;
}

bool SecureHttpClient::isHttps(const std::string& url) {
  Url u;
  return parseUrl(url, u) && u.https();
}

std::string SecureHttpClient::resolveRedirect(const Url& base, const std::string& location) {
  if (location.find("://") != std::string::npos) return location;  // absolute
  if (location.size() >= 2 && location[0] == '/' && location[1] == '/') {
    return base.scheme + ":" + location;  // protocol-relative
  }
  const std::string origin = base.scheme + "://" + base.host + ":" + std::to_string(base.port);
  if (!location.empty() && location[0] == '/') {  // absolute path
    return origin + location;
  }
  // Strip any query/fragment from base.path before resolving relative or query-only locations
  // (RFC 3986 5.2.2): a '/' inside base's query string is not a path separator.
  const size_t queryOrFrag = base.path.find_first_of("?#");
  const std::string_view basePath(base.path.data(), queryOrFrag == std::string::npos ? base.path.size() : queryOrFrag);
  if (!location.empty() && location[0] == '?') {
    std::string resolved;
    resolved.reserve(origin.size() + basePath.size() + location.size());
    resolved += origin;
    resolved.append(basePath.data(), basePath.size());
    resolved += location;
    return resolved;
  }
  // relative path: strip base path back to last '/'
  const size_t slash = basePath.rfind('/');
  const std::string_view dir = slash == std::string_view::npos ? std::string_view("/") : basePath.substr(0, slash + 1);
  std::string resolved;
  resolved.reserve(origin.size() + dir.size() + location.size());
  resolved += origin;
  resolved.append(dir.data(), dir.size());
  resolved += location;
  return resolved;
}

// A server that redirects a request elsewhere, compromised or merely misconfigured, must not hand
// the next host the user's password: the hop is followed, without the credentials. The origin is
// scheme, host and port. Host names compare without case, and parseUrl() has already filled in an
// omitted port with the scheme's default, so "https://Example.org:443/a" and "https://example.org/b"
// are one origin. A single step across schemes stays: http to https on the same host and the
// default ports, a server upgrading its own connection. That takes the credentials nowhere the
// first hop had not already sent them, in clear text, and a sync URL typed without a scheme starts
// out as http (KOReaderCredentialStore::getBaseUrl()). Python requests' should_strip_auth() allows
// the same step. The reverse, https to http, is never the same origin.
// Based on crosspoint-reader PR #3253 (Foulad / @sfoulad), reworked for SecureHttpClient: one rule
// for basic auth and the custom headers, in the client every download and sync goes through.
bool SecureHttpClient::sameCredentialOrigin(const Url& scope, const Url& hop) {
  if (!equalsIgnoreCaseAscii(scope.host, hop.host)) return false;
  if (scope.scheme == hop.scheme) return scope.port == hop.port;
  return !scope.https() && hop.https() && scope.port == 80 && hop.port == 443;
}

bool SecureHttpClient::sameCredentialOrigin(const std::string& scopeUrl, const std::string& url) {
  Url scope;
  Url target;
  return parseUrl(scopeUrl, scope) && parseUrl(url, target) && sameCredentialOrigin(scope, target);
}

bool SecureHttpClient::credentialsFollow(Url& scope, const Url& hop, int index) const {
  if (index == 0) {
    if (!_credentialScopePinned) {
      scope = hop;
    } else if (!parseUrl(_credentialScopeUrl, scope)) {
      scope = Url{};  // an empty host, which no hop matches: nothing is sent
    }
  }
  if (sameCredentialOrigin(scope, hop)) return true;
  // Logged at the redirect that leaves scope. A request that starts outside a pinned scope (each
  // later chunk of a download) is that decision again, and stays quiet.
  if (index > 0 && holdsCredentials()) {
    LOG_DBG("HTTP", "%s://%s:%u is not %s://%s:%u, where the credentials belong: sent without them", hop.scheme.c_str(),
            hop.host.c_str(), static_cast<unsigned>(hop.port), scope.scheme.c_str(), scope.host.c_str(),
            static_cast<unsigned>(scope.port));
  }
  return false;
}

void SecureHttpClient::close() {
  if (_client) {
    _client->stop();
    _client = nullptr;
  }
  _connHost.clear();
  _connPort = 0;
  _connectedHttps = false;
}

bool SecureHttpClient::connectionMatches(const Url& u) {
  return _client && _client->connected() && _connectedHttps == u.https() && _connHost == u.host && _connPort == u.port;
}

bool SecureHttpClient::ensureConnected(const Url& u, const bool sendsCredentials) {
  // Reuse a matching kept-open connection.
  if (connectionMatches(u)) return true;
  close();

  if (u.https()) {
    // Decided for the server this connect reaches, not the one the request started at: a redirect
    // to another server, or from http to https, is checked against the memo and recorded in it
    // under that server's own name, the one SecureClient's fallback line logs.
    const std::string peer = tlsPeer(u.host, u.port);
    const TlsPlan hop = planHop(TlsPlan{_rootCA != nullptr, _allowInsecureFallback}, sendsCredentials,
                                _unverifiableHosts != nullptr && _unverifiableHosts->contains(peer));
    if (_rootCA != nullptr && !hop.verify) {
      LOG_INF("TLS", "%s: certificate not verifiable earlier this session, continuing unverified (no credentials)",
              peer.c_str());
    }
    _secure.setCACert(hop.verify ? _rootCA : nullptr);
    // No trust store means the caller asked for an unverified connection. Say so
    // explicitly rather than letting connect() take the verified path and quietly
    // find nothing to verify against: this is what makes lastConnectWasInsecure()
    // — and every log line derived from it — tell the truth.
    _secure.setInsecure(!hop.verify);
    _secure.setAllowInsecureFallback(hop.fallbackOnVerifyError);
    _secure.setAllowCertificateDateErrors(_allowCertificateDateErrors);
    _secure.setTimeout(_timeoutMs / 1000);
    _secure.setCancelCheck(cancelCheck);
    if (!_secure.connect(u.host.c_str(), u.port)) {
      if (_secure.lastConnectCancelled()) {
        _cancelled = true;
        LOG_INF("HTTP", "https connect cancelled: %s:%u", u.host.c_str(), u.port);
        return false;
      }
      LOG_ERR("HTTP", "https connect failed: %s:%u", u.host.c_str(), u.port);
      return false;
    }
    _lastInsecure = _secure.lastConnectWasInsecure();
    if (hop.fallbackOnVerifyError && _lastInsecure && _unverifiableHosts != nullptr) _unverifiableHosts->add(peer);
    _client = &_secure;
    _connectedHttps = true;
  } else {
    _plain.setTimeout(_timeoutMs / 1000);
    if (!hostResolves(u.host.c_str()) || !_plain.connect(u.host.c_str(), u.port)) {
      LOG_ERR("HTTP", "http connect failed: %s:%u", u.host.c_str(), u.port);
      return false;
    }
    _lastInsecure = false;
    _client = &_plain;
    _connectedHttps = false;
  }
  _connHost = u.host;
  _connPort = u.port;
  return true;
}

bool SecureHttpClient::open(const std::string& url) {
  Url u;
  if (!parseUrl(url, u)) return false;
  // A connect, which the check cannot interrupt, is not begun for a caller that is already cancelled. A new request
  // begins here, as in transact(): an earlier request's cancel does not carry over.
  _cancelled = false;
  if (cancelRequested()) return false;
  // Whether the request that follows sends the credentials here is not known yet: assume it does.
  return ensureConnected(u, holdsCredentials());
}

void SecureHttpClient::noteResponse(const ResponseMeta& meta, const std::string& url) {
  _status = meta.status;
  _contentLength = meta.contentLength;
  _hasContentRange = meta.hasContentRange;
  _contentRange = meta.contentRange;
  _lastUrl = url;
}

bool SecureHttpClient::sendRequest(const char* method, const Url& u, const uint8_t* body, size_t bodyLen,
                                   bool credentials) {
  const uint16_t defPort = u.https() ? 443 : 80;
  const std::string hostHeader = (u.port == defPort) ? u.host : (u.host + ":" + std::to_string(u.port));

  std::string req = std::string(method) + " " + escapedForRequestLine(u.path) + " HTTP/1.1\r\n";
  req += "Host: " + hostHeader + "\r\n";
  req += "User-Agent: " + _userAgent + "\r\n";
  // Keep-alive so a Session can reuse the handshake across files.
  req += "Connection: keep-alive\r\n";
  if (credentials) {
    if (!_user.empty() && !_pass.empty()) {
      const std::string creds = _user + ":" + _pass;
      req += "Authorization: Basic " + std::string(base64::encode(creds.c_str()).c_str()) + "\r\n";
    }
    for (const std::string& h : _headers) req += h + "\r\n";
  }
  if (!_rangeHeader.empty()) req += "Range: " + _rangeHeader + "\r\n";
  if (body && bodyLen) req += "Content-Length: " + std::to_string(bodyLen) + "\r\n";
  req += "\r\n";

  const uint32_t sendStartMs = millis();
  if (_client->write(reinterpret_cast<const uint8_t*>(req.data()), req.size()) != req.size()) return false;
  if (body && bodyLen) {
    if (_client->write(body, bodyLen) != bodyLen) return false;
  }
  _trace.sendDoneMs = millis();
  _trace.sendMs = _trace.sendDoneMs - sendStartMs;
  _trace.sendBytes = req.size() + bodyLen;
  return true;
}

// One line per request covering everything after the handshake. Read it as: did the request go
// out (sendBytes), did anything come back at all (ttfb, 0 = never), how long did we sit waiting
// (polls x 2 ms), and what did the link look like while we waited.
void SecureHttpClient::logRequestTrace(const char* method, const Url& u, int rc) const {
  LOG_DBG("HTTP", "%s %s: conn=%s/%lums send %lums/%uB ttfb=%lums polls=%lu hdr=%uB attempts=%u rssi=%d ps=%d -> rc=%d",
          method, u.host.c_str(), _trace.reusedConnection ? "reused" : "fresh",
          static_cast<unsigned long>(_trace.connectMs), static_cast<unsigned long>(_trace.sendMs),
          static_cast<unsigned>(_trace.sendBytes), static_cast<unsigned long>(_trace.firstByteMs),
          static_cast<unsigned long>(_trace.readPolls), static_cast<unsigned>(_trace.headerBytes), _trace.attempts,
          static_cast<int>(WiFi.RSSI()), static_cast<int>(WiFi.getSleep()), rc);
}

// Connect (or reuse), send, and read headers — with one transparent retry: a
// keep-alive server may close the socket between requests at any time, and the
// race surfaces as a failed write or a missing status line on a socket that
// looked connected. That failure belongs to the reused connection, not the
// request, so it earns exactly one attempt on a fresh connection. A request
// that failed on a fresh connection is a real error and is not retried.
int SecureHttpClient::transact(const char* method, const Url& u, const uint8_t* body, size_t bodyLen, bool credentials,
                               ResponseMeta& meta) {
  _trace = RequestTrace{};
  _trace.startMs = millis();
  _cancelled = false;
  for (int attempt = 0; attempt < 2; ++attempt) {
    // Before a connect, which the check cannot interrupt: a redirect's next hop, the retry below, a cancelled caller.
    if (cancelRequested()) {
      logRequestTrace(method, u, ERR_ABORTED);
      return ERR_ABORTED;
    }
    const bool reusing = connectionMatches(u);
    _trace.reusedConnection = reusing;
    _trace.attempts = static_cast<uint8_t>(attempt + 1);
    const uint32_t connectStartMs = millis();
    if (!ensureConnected(u, credentials && holdsCredentials())) {
      const int rc = _cancelled ? ERR_ABORTED : ERR_CONNECT;  // a handshake the check cancelled
      logRequestTrace(method, u, rc);
      return rc;
    }
    _trace.connectMs = millis() - connectStartMs;
    if (!sendRequest(method, u, body, bodyLen, credentials)) {
      close();
      if (reusing && attempt == 0) continue;
      logRequestTrace(method, u, ERR_SEND);
      return ERR_SEND;
    }
    if (!readHeaders(meta)) {
      close();
      if (_cancelled) {
        logRequestTrace(method, u, ERR_ABORTED);
        return ERR_ABORTED;
      }
      if (reusing && attempt == 0) continue;
      logRequestTrace(method, u, ERR_TIMEOUT);
      return ERR_TIMEOUT;
    }
    if (!_quietRequests) logRequestTrace(method, u, meta.status);
    return 0;
  }
  logRequestTrace(method, u, ERR_SEND);
  return ERR_SEND;  // unreachable: the second attempt always returns above
}

SecureHttpClient::LineRead SecureHttpClient::readLine(std::string& line, uint32_t deadline) {
  line.clear();
  // Past MAX_LINE, or what the heap has a block for, the bytes are read and dropped up to the line
  // end, so the line costs no more memory and the response stays in step for the lines after it.
  bool overlong = false;
  while (static_cast<int32_t>(millis() - deadline) < 0) {
    while (_client->available() > 0) {
      const int ch = _client->read();
      if (ch < 0) break;
      // First decrypted byte of the response: the difference between "the peer never answered"
      // and "the answer arrived and something after this went wrong".
      if (_trace.firstByteMs == 0 && _trace.sendDoneMs != 0) {
        _trace.firstByteMs = millis() - _trace.sendDoneMs;
      }
      ++_trace.headerBytes;
      if (ch == '\n') {
        if (overlong) return LineRead::Overlong;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return LineRead::Complete;
      }
      if (overlong || line.size() >= MAX_LINE || !heapReserveFor(line, 1)) {
        overlong = true;
        continue;
      }
      line += static_cast<char>(ch);
    }
    if (!_client->connected() && _client->available() == 0) return LineRead::Failed;
    if (cancelRequested()) return LineRead::Failed;
    ++_trace.readPolls;
    delay(2);
  }
  return LineRead::Failed;
}

bool SecureHttpClient::readHeaders(ResponseMeta& meta) {
  const uint32_t deadline = millis() + _timeoutMs;
  // Past any interim responses to the final one, all within the one deadline.
  do {
    if (!readResponseHead(meta, deadline)) return false;
  } while (isInterim(meta.status));
  return true;
}

bool SecureHttpClient::readResponseHead(ResponseMeta& meta, const uint32_t deadline) {
  meta = ResponseMeta{};  // HTTP/1.1 defaults: keep-alive, no length, not chunked
  int& status = meta.status;
  long& contentLength = meta.contentLength;
  bool& chunked = meta.chunked;
  bool& keepAlive = meta.keepAlive;
  std::string& location = meta.location;

  std::string line;
  if (readLine(line, deadline) != LineRead::Complete) return false;
  // "HTTP/1.1 200 OK" -> code at offset 9
  status = line.size() >= 12 ? atoi(line.c_str() + 9) : 0;
  if (status == 0) return false;
  // HTTP/1.0 peers default to connection-per-request; only an explicit
  // Connection: keep-alive header (parsed below) overrides that.
  if (line.compare(0, 9, "HTTP/1.0 ") == 0) keepAlive = false;
  const bool deliverHeaders = _headerSink && !isInterim(status);

  for (;;) {
    const LineRead lineRead = readLine(line, deadline);
    if (lineRead == LineRead::Failed) return false;
    if (line.empty()) return true;  // end of headers
    const size_t colon = line.find(':');
    if (colon == std::string::npos) {
      // Cut for want of heap before its name was over, a line may be any header, one this client acts on included.
      if (lineRead == LineRead::Overlong && line.size() < MAX_LINE) return false;
      continue;
    }
    std::string name = toLowerAscii(line.substr(0, colon));
    if (lineRead == LineRead::Overlong) {
      // Only its start was kept. Harmless for a header this client ignores; one it acts
      // on would be acted on cut short (a Location sending the request somewhere else), so the
      // response is refused.
      if (isUsedHeader(name)) {
        LOG_ERR("HTTP", "%s header cut at %u B, response refused", name.c_str(), static_cast<unsigned>(line.size()));
        return false;
      }
      LOG_DBG("HTTP", "%s header cut at %u B, skipped", name.c_str(), static_cast<unsigned>(line.size()));
      continue;
    }
    const std::string sentName = deliverHeaders ? line.substr(0, colon) : std::string();
    // In place: a copy needs a second block of the line's size.
    line.erase(0, std::min(line.find_first_not_of(' ', colon + 1), line.size()));
    const std::string& value = line;
    if (deliverHeaders) _headerSink(sentName, value);
    if (name == "content-length") {
      contentLength = strtol(value.c_str(), nullptr, 10);
    } else if (name == "transfer-encoding") {
      if (toLowerAscii(value).find("chunked") != std::string::npos) chunked = true;
    } else if (name == "connection") {
      if (toLowerAscii(value).find("close") != std::string::npos) keepAlive = false;
    } else if (name == "location") {
      location = value;
    } else if (name == "content-range") {
      meta.hasContentRange = http_range::parseContentRange(value.c_str(), meta.contentRange);
    }
  }
}

// Truncation-safe body reader. Completion is keyed on framing, NEVER on read()==0
// (which means WANT_READ / no data yet for the wolfSSL transport).
int SecureHttpClient::readBody(const BodySink& sink, const ProgressFn& progress, long contentLength, bool chunked,
                               bool keepAlive) {
  uint8_t buf[READ_CHUNK];
  const size_t total = contentLength > 0 ? static_cast<size_t>(contentLength) : 0;
  size_t downloaded = 0;
  uint32_t idleDeadline = millis() + _timeoutMs;

  auto emit = [&](const uint8_t* d, size_t n) -> bool {
    if (sink && n && !sink(d, n)) return false;
    downloaded += n;
    if (progress && !progress(downloaded, total)) return false;
    return true;
  };

  if (chunked) {
    std::string line;
    for (;;) {
      // A cut size line could read as another size, even as the last chunk's 0.
      if (readLine(line, millis() + _timeoutMs) != LineRead::Complete) return _cancelled ? ERR_ABORTED : ERR_TRUNCATED;
      const size_t semi = line.find(';');
      const std::string sizeText = semi == std::string::npos ? line : line.substr(0, semi);
      char* parseEnd = nullptr;
      const unsigned long sz = strtoul(sizeText.c_str(), &parseEnd, 16);
      // A garbage size line must fail loudly: signed strtol's 0-on-garbage was
      // previously taken for the final chunk, reporting a truncated body as
      // success (and a negative value became a huge size_t that hung until
      // the timeout).
      if (parseEnd == sizeText.c_str()) return ERR_TRUNCATED;
      if (sz == 0) {  // last chunk; drain trailers
        while (readLine(line, millis() + _timeoutMs) != LineRead::Failed && !line.empty()) {
        }
        return 0;
      }
      size_t remaining = static_cast<size_t>(sz);
      while (remaining > 0) {
        const int n = _client->read(buf, remaining < sizeof(buf) ? remaining : sizeof(buf));
        if (n < 0) return ERR_TRUNCATED;
        if (n == 0) {  // WANT_READ: no full TLS record decrypted yet
          if (!_client->connected() && _client->available() == 0) return ERR_TRUNCATED;
          if (static_cast<int32_t>(millis() - idleDeadline) >= 0) return ERR_TIMEOUT;
          if (cancelRequested()) return ERR_ABORTED;
          // Only sleep when the transport is truly empty; if TCP bytes are
          // buffered, wolfSSL just needs another read to assemble the record.
          if (_client->available() == 0) delay(2);
          continue;
        }
        idleDeadline = millis() + _timeoutMs;
        if (!emit(buf, static_cast<size_t>(n))) return ERR_ABORTED;
        remaining -= static_cast<size_t>(n);
      }
      readLine(line, millis() + _timeoutMs);  // consume the chunk's trailing CRLF
    }
  }

  if (contentLength >= 0) {  // fixed length
    size_t remaining = static_cast<size_t>(contentLength);
    while (remaining > 0) {
      const int n = _client->read(buf, remaining < sizeof(buf) ? remaining : sizeof(buf));
      if (n < 0) return ERR_TRUNCATED;
      if (n == 0) {
        if (!_client->connected() && _client->available() == 0) return ERR_TRUNCATED;
        if (static_cast<int32_t>(millis() - idleDeadline) >= 0) return ERR_TIMEOUT;
        if (cancelRequested()) return ERR_ABORTED;
        if (_client->available() == 0) delay(2);
        continue;
      }
      idleDeadline = millis() + _timeoutMs;
      if (!emit(buf, static_cast<size_t>(n))) return ERR_ABORTED;
      remaining -= static_cast<size_t>(n);
    }
    return 0;
  }

  // No length, no chunked: read until the peer closes (Connection: close).
  for (;;) {
    const int n = _client->read(buf, sizeof(buf));
    // Over TLS a close reads as 0 (SecureClient::read), so -1 is a real failure, such as a record
    // that could not be allocated, and must not pass for the end of the body. A plain WiFiClient
    // reports the peer's close as -1, which is the end here.
    if (n < 0) return _client == &_secure ? ERR_TRUNCATED : 0;
    if (n == 0) {
      if (!_client->connected() && _client->available() == 0) return 0;  // clean end
      if (static_cast<int32_t>(millis() - idleDeadline) >= 0) return ERR_TIMEOUT;
      if (cancelRequested()) return ERR_ABORTED;
      if (_client->available() == 0) delay(2);
      continue;
    }
    idleDeadline = millis() + _timeoutMs;
    if (!emit(buf, static_cast<size_t>(n))) return ERR_ABORTED;
  }
}

int SecureHttpClient::endBodiless(const ResponseMeta& meta) {
  // The response is complete, and the connection ready for the next request as far as the server
  // keeps it. After a 101 it speaks another protocol, which this client does not.
  if (!meta.keepAlive || meta.status == 101) close();
  return meta.status;
}

int SecureHttpClient::get(const std::string& url, const BodySink& sink, const ProgressFn& progress) {
  std::string current = url;
  Url scope;  // the origin the credentials belong to, set at the first hop
  bool credentials = true;
  for (int hop = 0; hop <= _maxRedirects; ++hop) {
    Url u;
    if (!parseUrl(current, u)) return ERR_BAD_URL;
    credentials = credentials && credentialsFollow(scope, u, hop);
    ResponseMeta meta;
    const int trc = transact("GET", u, nullptr, 0, credentials, meta);
    if (trc < 0) return trc;
    noteResponse(meta, current);

    if (isRedirect(meta.status) && !meta.location.empty()) {
      // Drain the redirect's (usually empty) body to keep the socket usable for
      // the next hop; a failed drain leaves undrained bytes, so close instead.
      if (readBody(nullptr, nullptr, meta.contentLength, meta.chunked, meta.keepAlive) < 0 || !meta.keepAlive) close();
      current = resolveRedirect(u, meta.location);
      // Refuse to drop TLS silently: stop following a https -> http downgrade
      // and surface the 3xx to the caller (setAllowRedirectDowngrade opts in).
      Url next;
      if (u.https() && !_allowRedirectDowngrade && parseUrl(current, next) && !next.https()) return meta.status;
      if (_redirectFilter && !_redirectFilter(current)) return meta.status;
      if (hop == _maxRedirects) return ERR_TOO_MANY_REDIRECTS;
      continue;
    }

    if (hasNoBody("GET", meta.status)) return endBodiless(meta);
    const int rc = readBody(sink, progress, meta.contentLength, meta.chunked, meta.keepAlive);
    if (rc < 0) {
      // Undrained body bytes would poison the kept-alive socket: the next
      // request would parse the leftovers as its status line.
      close();
      // A drop or a cut line seen before any wait asked the check: with a cancel pending it is a cancel, which no
      // caller retries (a range download would reconnect, a full handshake).
      return cancelRequested() ? ERR_ABORTED : rc;
    }
    // A close-delimited body (no framing) ends WITH the connection; never keep it.
    if (!meta.keepAlive || (meta.contentLength < 0 && !meta.chunked)) close();
    return meta.status;
  }
  return ERR_TOO_MANY_REDIRECTS;
}

int SecureHttpClient::request(const char* method, const std::string& url, const std::string& body) {
  _body.clear();
  _bodyTruncated = false;
  bool refusedByHeap = false;
  const auto sink = [this, &refusedByHeap](const uint8_t* d, size_t n) {
    // Nothing is added after a cut, or a later piece that fits would close the gap unseen.
    if (_bodyTruncated) return true;
    if (_maxBufferedBody > 0 && _body.size() + n > _maxBufferedBody) {
      n = _maxBufferedBody - _body.size();
      _bodyTruncated = true;
    }
    // The server decides how long the answer is, and a string that cannot grow restarts the C3 (-fno-exceptions). Of a
    // piece that does not fit, the start is kept: a web page is known by it, and an empty body would mean something to
    // a caller (a sync server with nothing stored sends one). A few bytes always fit, in the string itself.
    while (n > 0 && !heapReserveFor(_body, n)) {
      n /= 2;
      _bodyTruncated = true;
      refusedByHeap = true;
    }
    _body.append(reinterpret_cast<const char*>(d), n);
    return true;
  };
  const int status = request(method, url, body, sink);
  if (refusedByHeap) LOG_ERR("HTTP", "No room for the whole answer; kept %u B", static_cast<unsigned>(_body.size()));
  return status;
}

int SecureHttpClient::request(const char* method, const std::string& url, const std::string_view body,
                              const BodySink& sink) {
  std::string current = url;
  std::string activeMethod = method;
  // A view, not a copy: the plugin relay's body can be tens of KB, and a second block of its size from the throwing
  // operator new aborts the C3 (-fno-exceptions) when it does not fit.
  std::string_view activeBody = body;
  Url scope;  // see get()
  bool credentials = true;
  for (int hop = 0; hop <= _maxRedirects; ++hop) {
    Url u;
    if (!parseUrl(current, u)) return ERR_BAD_URL;
    credentials = credentials && credentialsFollow(scope, u, hop);
    ResponseMeta meta;
    const bool hasBody = !activeBody.empty();
    const int trc =
        transact(activeMethod.c_str(), u, hasBody ? reinterpret_cast<const uint8_t*>(activeBody.data()) : nullptr,
                 activeBody.size(), credentials, meta);
    if (trc < 0) return trc;
    noteResponse(meta, current);
    const bool bodiless = hasNoBody(activeMethod.c_str(), meta.status);

    if (isRedirect(meta.status) && !meta.location.empty()) {
      // See get(): drain to keep the socket usable, close on a failed drain.
      if ((!bodiless && readBody(nullptr, nullptr, meta.contentLength, meta.chunked, meta.keepAlive) < 0) ||
          !meta.keepAlive) {
        close();
      }
      current = resolveRedirect(u, meta.location);
      // Refuse to drop TLS silently: stop following a https -> http downgrade
      // and surface the 3xx to the caller (setAllowRedirectDowngrade opts in).
      Url next;
      if (u.https() && !_allowRedirectDowngrade && parseUrl(current, next) && !next.https()) return meta.status;
      if (_redirectFilter && !_redirectFilter(current)) return meta.status;
      // 303 always -> GET; 301/302 commonly downgrade POST->GET too. 307/308
      // preserve method + body. When downgrading to GET, drop the request body.
      // HEAD stays HEAD (RFC 9110 §15.4): it asks for no body, wherever it lands.
      if (activeMethod != "HEAD" && (meta.status == 303 || meta.status == 301 || meta.status == 302)) {
        activeMethod = "GET";
        activeBody = {};
      }
      if (hop == _maxRedirects) return ERR_TOO_MANY_REDIRECTS;
      continue;
    }

    if (bodiless) return endBodiless(meta);
    const int rc = readBody(sink, nullptr, meta.contentLength, meta.chunked, meta.keepAlive);
    if (rc < 0) {
      // Undrained body bytes would poison the kept-alive socket: the next
      // request would parse the leftovers as its status line.
      close();
      return cancelRequested() ? ERR_ABORTED : rc;  // see get()
    }
    // A close-delimited body (no framing) ends WITH the connection; never keep it.
    if (!meta.keepAlive || (meta.contentLength < 0 && !meta.chunked)) close();
    return meta.status;
  }
  return ERR_TOO_MANY_REDIRECTS;
}

}  // namespace crosspoint
