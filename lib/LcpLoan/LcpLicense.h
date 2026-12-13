#pragma once

// Ported from the Free-Ink SDK (libs/book/ContentProtection/LcpLicense.h, Justin Mitchell, CrossPoint
// PR #3629): the fields of a Readium LCP license document (license.lcpl) the reader needs. The
// reader derives no key from a license itself: the LCP service does (LcpService.h).

#include <cstddef>
#include <string>

namespace lcp {

// A catalog types a license's acquisition link OpdsAcquisition::LCP_LICENSE_TYPE.
struct License {
  std::string id;
  std::string provider;        // the issuing provider's URI: the passphrase is the reader's account there
  std::string profile;         // encryption.profile URI (the service answers 422 for one it cannot serve)
  std::string hint;            // encryption.user_key.text_hint: the provider's prompt for the passphrase
  bool hasContentKey = false;  // encryption.content_key.encrypted_value
  bool hasKeyCheck = false;    // encryption.user_key.key_check

  bool valid() const { return !id.empty() && hasContentKey && hasKeyCheck; }
};

// False on malformed JSON, or when a field every license has (id, content key, key check) is
// missing: what came back is no license.
bool parseLicense(const char* json, size_t len, License* out);

}  // namespace lcp
