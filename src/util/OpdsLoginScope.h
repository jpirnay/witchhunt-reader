#pragma once

#include <SecureHttpClient.h>

#include <string>

#include "UrlUtils.h"

// Where an OPDS catalog's stored login may go. One rule for the browser, which asks before every
// request because a feed's links may name any host, and for the web API, which asks before an edit
// keeps the stored password for an entry whose URL changed: the GET API never returns a password, so
// whoever edits the URL cannot see what the entry would send to the new host.
namespace OpdsLoginScope {

// Whether the login stored for catalogUrl may go to url: only on the catalog's own origin, by the rule
// a redirect hop is held to (an http catalog that upgrades to https keeps it). A stored URL may lack
// its scheme; every request is built from it with UrlUtils::buildUrl(), which reads it as http, and so
// does this.
inline bool reaches(const std::string& catalogUrl, const std::string& url) {
  return crosspoint::SecureHttpClient::sameCredentialOrigin(UrlUtils::ensureProtocol(catalogUrl), url);
}

}  // namespace OpdsLoginScope
