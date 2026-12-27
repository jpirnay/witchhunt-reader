#pragma once

// The Free-Ink LCP service's messages (https://lcp.freeink.org): what the reader sends and what it
// reads back, without the network. The service does the LCP key derivation a certified client would
// do on the device. Its three calls:
//  - /enroll: a reader's X25519 public key, with the release key its build carries, gets back a
//    device id. A build without a release key cannot enroll, so no LCP for it.
//  - /fulfill: a license document POSTed gets back the encrypted publication with the license in it.
//  - /unlock: device id, user key (sha256 of the passphrase) and license get back the book's content
//    key, wrapped to the device's public key so only that reader can open it (LcpCrypto.h).
//
// Ported from the Free-Ink SDK and CrossPoint's client of the service (CrossPoint PR #3629,
// src/network/LcpDevice.cpp and the OPDS browser's unlock, Justin Mitchell).

#include <cstdint>
#include <string>

namespace lcp {

inline constexpr char ENROLL_URL[] = "https://lcp.freeink.org/enroll";
inline constexpr char FULFILL_URL[] = "https://lcp.freeink.org/fulfill";
inline constexpr char UNLOCK_URL[] = "https://lcp.freeink.org/unlock";

// The answers /unlock gives besides 200.
inline constexpr int STATUS_UNKNOWN_DEVICE = 401;  // revoked, or the service forgot it: enroll again
inline constexpr int STATUS_WRONG_PASSPHRASE = 403;
inline constexpr int STATUS_UNSUPPORTED_PROFILE = 422;  // a license profile the service cannot serve

// The content key as /unlock sends it: base64 of an ephemeral X25519 public key, a GCM IV, the
// ciphertext and its tag.
struct WrappedKey {
  std::string epk;
  std::string iv;
  std::string ct;
  std::string tag;
};

// {"release_key": ..., "pubkey": "<base64>"}.
std::string enrollRequest(const char* releaseKey, const uint8_t (&publicKey)[32]);

// The device id in /enroll's answer ({"device_id": ...}). False when there is none, or it is not a
// plain token (letters, digits, '.', '_', '-'; at most 64): it goes into later requests as it is.
bool parseEnrollResponse(const std::string& response, std::string* deviceId);

// {"device_id": ..., "user_key": "<hex>", "license": <the license document as it came>}. Empty where the heap has no
// room for it beside the license.
std::string unlockRequest(const std::string& deviceId, const std::string& userKeyHex, const std::string& license);

// /unlock's answer: {"content_key": {"epk", "iv", "ct", "tag"}, "expires": <epoch seconds>}.
// expiresAt is 0 when the loan does not end.
bool parseUnlockResponse(const std::string& response, WrappedKey* key, int64_t* expiresAt);

// RFC 4648 base64, padded.
std::string base64(const uint8_t* data, size_t len);

// Lowercase hex.
std::string hex(const uint8_t* data, size_t len);

}  // namespace lcp
