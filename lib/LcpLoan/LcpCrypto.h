#pragma once

// The reader's part of an LCP unlock: hashing the passphrase, its X25519 key pair, and opening the
// content key the service wraps to it. The scheme is the Free-Ink LCP service's (Free-Ink SDK,
// libs/book/ContentProtection/LcpLicense.cpp, lcpUnwrapContentKey, Justin Mitchell, CrossPoint
// PR #3629).

#include <cstddef>
#include <cstdint>

#include "LcpService.h"

namespace freeink::content {
class Crypto;
}

namespace lcp {

// Every primitive comes from crypto: on the device the SDK's WolfsslCrypto (lib/PluginCrypto), which needs X25519,
// HKDF-SHA256, AES-256-GCM and SHA-256 of it.

// The user key of LCP's basic profile: sha256(passphrase). The service applies a profile's own
// transform on top.
void userKey(freeink::content::Crypto& crypto, const char* passphrase, size_t len, uint8_t (&out)[32]);

// This reader's X25519 key pair (RFC 7748, little-endian), derived from the device secret
// (DeviceSecret.h) as sha256("lcp-device-key:" || secret): the private key is never stored, only
// remade, so a card holds nothing it could be taken from. The same on every call; another reader
// makes another. False when the device secret or the curve is unavailable.
bool deviceKeyPair(freeink::content::Crypto& crypto, uint8_t (&privateKey)[32], uint8_t (&publicKey)[32]);

// The content key the service wrapped to publicKey of deviceKeyPair(): shared = X25519(private,
// epk), kek = HKDF-SHA256(shared, salt empty, info "lcp-key-wrap"), key = AES-256-GCM(kek, iv, ct,
// tag). False on any malformed field, a shared secret of zeros, or a tag that does not verify.
bool unwrapContentKey(freeink::content::Crypto& crypto, const uint8_t (&privateKey)[32], const WrappedKey& wrapped,
                      uint8_t (&contentKey)[32]);

}  // namespace lcp
