#include "LcpCrypto.h"

#include <DeviceSecret.h>
#include <wolfssl/wolfcrypt/coding.h>  // GPL-2.0-or-later (LICENSES/README.md)

#include <cstring>

// The interface WolfsslCrypto (lib/PluginCrypto) implements; included by path as PluginCrypto does, so no folder of
// the SDK's ContentProtection library joins the include path.
#include "../../freeink-sdk/libs/book/ContentProtection/include/Crypto.h"

namespace lcp {

namespace {

// Exactly N bytes from base64, or false.
template <size_t N>
bool decodeExactly(const std::string& b64, uint8_t (&out)[N]) {
  // Base64_Decode wants room for every 4 characters' 3 bytes, padding included.
  uint8_t buf[(N + 2) / 3 * 3 + 3];
  word32 len = sizeof(buf);
  if (Base64_Decode(reinterpret_cast<const byte*>(b64.data()), static_cast<word32>(b64.size()), buf, &len) != 0 ||
      len != N) {
    return false;
  }
  memcpy(out, buf, N);
  return true;
}

void clamp(uint8_t (&k)[32]) {
  k[0] &= 248;
  k[31] &= 127;
  k[31] |= 64;
}

}  // namespace

void userKey(freeink::content::Crypto& crypto, const char* passphrase, const size_t len, uint8_t (&out)[32]) {
  crypto.sha256(reinterpret_cast<const uint8_t*>(passphrase), len, out);
}

bool deviceKeyPair(freeink::content::Crypto& crypto, uint8_t (&privateKey)[32], uint8_t (&publicKey)[32]) {
  uint8_t secret[32];
  if (!deviceSecret(secret)) return false;
  static constexpr char LABEL[] = "lcp-device-key:";
  uint8_t input[sizeof(LABEL) - 1 + sizeof(secret)];
  memcpy(input, LABEL, sizeof(LABEL) - 1);
  memcpy(input + sizeof(LABEL) - 1, secret, sizeof(secret));
  crypto.sha256(input, sizeof(input), privateKey);
  memset(secret, 0, sizeof(secret));
  memset(input, 0, sizeof(input));
  // Any 32 bytes are an X25519 private key once clamped (RFC 7748 5).
  clamp(privateKey);
  // The public key is the private key times the base point, u = 9 (RFC 7748 6.1).
  static constexpr uint8_t BASE_POINT[32] = {9};
  if (!crypto.x25519SharedSecret(privateKey, BASE_POINT, publicKey)) {
    memset(privateKey, 0, sizeof(privateKey));
    return false;
  }
  return true;
}

bool unwrapContentKey(freeink::content::Crypto& crypto, const uint8_t (&privateKey)[32], const WrappedKey& wrapped,
                      uint8_t (&contentKey)[32]) {
  uint8_t epk[32];
  uint8_t iv[12];
  uint8_t ct[32];
  uint8_t tag[16];
  if (!decodeExactly(wrapped.epk, epk) || !decodeExactly(wrapped.iv, iv) || !decodeExactly(wrapped.ct, ct) ||
      !decodeExactly(wrapped.tag, tag)) {
    return false;
  }
  // RFC 7748 5: the top bit of a u-coordinate is ignored. wolfCrypt refuses a key with it set.
  epk[31] &= 127;

  uint8_t shared[32];
  if (!crypto.x25519SharedSecret(privateKey, epk, shared)) return false;
  // A low-order point agrees no secret (RFC 7748 6.1). wolfCrypt checks only when built with
  // WOLFSSL_ECDHX_SHARED_NOT_ZERO, which ours is not.
  uint8_t any = 0;
  for (const uint8_t b : shared) any |= b;
  if (any == 0) return false;

  static constexpr char INFO[] = "lcp-key-wrap";
  uint8_t kek[32];
  const bool derived = crypto.hkdfSha256(shared, sizeof(shared), reinterpret_cast<const uint8_t*>(INFO),
                                         sizeof(INFO) - 1, kek, sizeof(kek));
  memset(shared, 0, sizeof(shared));
  if (!derived) return false;

  const bool ok = crypto.aes256GcmDecrypt(kek, iv, ct, sizeof(ct), tag, contentKey);
  memset(kek, 0, sizeof(kek));
  if (!ok) memset(contentKey, 0, sizeof(contentKey));
  return ok;
}

}  // namespace lcp
