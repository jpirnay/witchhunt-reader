#pragma once

#include <string>

// What the reader keeps of LCP between loans, in /.crosspoint/lcp.json:
//   {"v": 1, "deviceId": "...", "publicKey": "<base64>",
//    "keyId": "aa-bb-cc-dd-ee-ff", "providers": {"<provider URI>": "<obfuscated user key>"}}
//  - its enrolment with the LCP service: the device id the service gave the public key beside it.
//    The private key is not stored (lcp::deviceKeyPair() remakes it), so an enrolment found with
//    another public key is another reader's, or from before a flash erase: enrol again.
//  - the user key (sha256 of the passphrase) that last unlocked a loan from each provider, so the
//    next loan from that library needs no typing. Obfuscated like every stored password
//    (ObfuscationUtils.h), with the key of the reader keyId names: a card moved from another reader
//    still decodes, and the next save re-keys it. A credential store: the web server never serves it
//    (ProtectedPaths.h).
//
// Read on demand: only the OPDS browser's LCP downloads use it.
namespace LcpStore {

inline constexpr char FILE_PATH[] = "/.crosspoint/lcp.json";

// The device id enrolled for publicKeyB64, or "" when the stored enrolment is for another key, or
// there is none.
std::string deviceIdFor(const std::string& publicKeyB64);
bool saveEnrollment(const std::string& deviceId, const std::string& publicKeyB64);
// The service no longer knows the device id (it answered 401): the next unlock enrols again.
void forgetEnrollment();

// The user key, as hex, that last unlocked a loan from provider; "" when none this reader wrote.
std::string userKeyFor(const std::string& provider);
// Best effort: when it fails, the passphrase is asked again next time.
void rememberUserKey(const std::string& provider, const std::string& userKeyHex);

}  // namespace LcpStore
