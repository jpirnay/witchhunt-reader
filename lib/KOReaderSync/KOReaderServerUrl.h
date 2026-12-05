#pragma once

#include <SecureHttpClient.h>

#include <string>

#include "../../src/util/UrlUtils.h"

// The KOReader sync server a stored server URL names, and whether the stored login may stay when that
// URL changes. Every sync sends the login (x-auth-user, x-auth-key) to the server.
namespace KOReaderServerUrl {

// The public server, used while no URL is stored.
inline constexpr char DEFAULT_URL[] = "https://sync.koreader.rocks:443";

// The URL API paths are appended to: the public server for an empty one; otherwise the stored URL with
// a mistyped scheme separator repaired ("https:/host" names the host "https:"), http:// when it names
// no scheme (local servers seldom have TLS), and no trailing slash, so no path gets a double one.
inline std::string base(const std::string& serverUrl) {
  std::string url = serverUrl.empty() ? std::string(DEFAULT_URL)
                                      : UrlUtils::ensureProtocol(UrlUtils::repairSchemeSeparator(serverUrl));
  while (!url.empty() && url.back() == '/') url.pop_back();
  return url;
}

// Whether the login stored for oldServerUrl may stay when the server URL becomes newServerUrl: only on
// the same server, by the rule a redirect hop is held to (http may move to https on the same host,
// https never to http). The web API never returns the password, so whoever points the URL at another
// server could not see that the next sync would hand that server the login. A save that leaves the URL
// as it was keeps it, even one no request can be made to.
inline bool keepsLogin(const std::string& oldServerUrl, const std::string& newServerUrl) {
  const std::string from = base(oldServerUrl);
  const std::string to = base(newServerUrl);
  return from == to || crosspoint::SecureHttpClient::sameCredentialOrigin(from, to);
}

}  // namespace KOReaderServerUrl
