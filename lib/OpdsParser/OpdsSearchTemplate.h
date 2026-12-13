#pragma once
#include <string>

// Ported from the Free-Ink SDK (libs/network/Opds/src/OpdsSearchTemplate.cpp, Justin Mitchell, CrossPoint
// PR #3629).
namespace OpdsSearchTemplate {

/**
 * A catalog's search URL template filled in with an already percent-encoded query. Both kinds found
 * in feeds:
 *  - OpenSearch (OPDS 1.x): "?q={searchTerms}&page={startPage?}". {searchTerms} takes the query; any
 *    other parameter, optional in OpenSearch, expands to nothing.
 *  - RFC 6570 form-style (OPDS 2.0): "search{?query}" or "{?query,title,author}" expands to
 *    "?query=<query>", the other variables left out.
 */
std::string expand(const std::string& templateUrl, const std::string& encodedQuery);

// value percent-encoded for a URL query parameter: the RFC 3986 unreserved characters as they are,
// every other byte as %XX.
std::string percentEncode(const std::string& value);

}  // namespace OpdsSearchTemplate
