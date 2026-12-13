#pragma once

#include <cstdint>
#include <string>

// The reader's side of the Free-Ink LCP service (lib/LcpLoan/LcpService.h): enrolling this reader and unlocking a
// loan into the book's key sidecar (lib/BookProtection/BookKey.h), from which the protected-book path opens it.
//
// Enrolment needs the release key an official build carries (FREEINK_LCP_RELEASE_KEY, set by the release
// workflow from a repository secret). A build without one, such as any self-built firmware, cannot enrol, and
// so borrows nothing.
//
// Ported from CrossPoint's src/network/LcpDevice.cpp and its OPDS browser's unlock (CrossPoint PR #3629, Justin
// Mitchell). Unlike there, the device key is not stored: lcp::deviceKeyPair() remakes it from the device secret.
namespace LcpClient {

enum class Unlock : uint8_t {
  OK,
  WRONG_PASSPHRASE,     // ask the reader again
  UNSUPPORTED_PROFILE,  // a license the service cannot open
  NOT_OFFICIAL_BUILD,   // no release key: this build cannot enrol
  FAILED,               // the network, the service or the card; logged
};

// Whether this build carries a release key.
bool officialBuild();

// The user key of passphrase (LCP's basic profile: its SHA-256), as lowercase hex.
std::string userKeyHex(const std::string& passphrase);

// Unlocks license (the document as the catalog sent it) with userKeyHex, and writes the content key beside
// bookPath. Enrols this reader first when the service does not know it, and again once when it answers that it no
// longer does. Blocks on the network: call it from loop(), never under a RenderLock.
Unlock unlock(const std::string& license, const std::string& userKeyHex, const std::string& bookPath);

}  // namespace LcpClient
