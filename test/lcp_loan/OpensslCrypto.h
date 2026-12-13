#pragma once
// Host stand-in for the SDK's WolfsslCrypto, the part LCP uses (X25519, HKDF-SHA256, AES-256-GCM,
// SHA-256), over OpenSSL. It keeps wolfCrypt's rules where they differ from OpenSSL's: a peer key
// with its top bit set is refused, and an all-zero shared secret is returned as wolfCrypt returns it
// without WOLFSSL_ECDHX_SHARED_NOT_ZERO (zeroSharedSecret stands in for a low-order peer key, which
// OpenSSL refuses by itself). Plus the service's side of a wrap, to make test keys.

#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../../freeink-sdk/libs/book/ContentProtection/include/Crypto.h"

class OpensslCrypto : public freeink::content::Crypto {
 public:
  bool zeroSharedSecret = false;

  bool x25519SharedSecret(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t out[32]) override {
    if (peerPub[31] & 0x80) return false;  // wc_curve25519_shared_secret_ex: ECC_BAD_ARG_E
    if (zeroSharedSecret) {
      memset(out, 0, 32);
      return true;
    }
    return x25519(priv, peerPub, out);
  }

  bool hkdfSha256(const uint8_t* ikm, const size_t ikmLen, const uint8_t* info, const size_t infoLen, uint8_t* out,
                  const size_t outLen) override {
    const std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr),
                                                                          EVP_PKEY_CTX_free);
    size_t len = outLen;
    return ctx && EVP_PKEY_derive_init(ctx.get()) > 0 && EVP_PKEY_CTX_set_hkdf_md(ctx.get(), EVP_sha256()) > 0 &&
           EVP_PKEY_CTX_set1_hkdf_key(ctx.get(), ikm, static_cast<int>(ikmLen)) > 0 &&
           EVP_PKEY_CTX_add1_hkdf_info(ctx.get(), info, static_cast<int>(infoLen)) > 0 &&
           EVP_PKEY_derive(ctx.get(), out, &len) > 0 && len == outLen;
  }

  bool aes256GcmDecrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t* in, const size_t len,
                        const uint8_t tag[16], uint8_t* out) override {
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(),
                                                                              EVP_CIPHER_CTX_free);
    int n = 0;
    int last = 0;
    return ctx && EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key, iv) > 0 &&
           EVP_DecryptUpdate(ctx.get(), out, &n, in, static_cast<int>(len)) > 0 &&
           EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t*>(tag)) > 0 &&
           EVP_DecryptFinal_ex(ctx.get(), out + n, &last) > 0;
  }

  void sha256(const uint8_t* data, const size_t len, uint8_t out[32]) override { SHA256(data, len, out); }

  // What LCP does not use.
  int32_t rsaPrivateRaw(const uint8_t*, size_t, const uint8_t*, size_t, uint8_t*, size_t) override { return -1; }
  bool aes128CbcDecrypt(const uint8_t*, const uint8_t*, const uint8_t*, size_t, uint8_t*) override { return false; }
  void sha1(const uint8_t*, size_t, uint8_t out[20]) override { memset(out, 0, 20); }
  bool rsaGenerate(freeink::content::RsaKeyPairDer*) override { return false; }
  bool rsaPublicEncrypt(const uint8_t*, size_t, const uint8_t*, size_t, uint8_t*, size_t, size_t*) override {
    return false;
  }
  bool rsaPrivateSignRaw(const uint8_t*, size_t, const uint8_t*, uint8_t*) override { return false; }
  bool aes128CbcEncrypt(const uint8_t*, const uint8_t*, const uint8_t*, size_t, uint8_t*) override { return false; }
  bool pkcs12Extract(const uint8_t*, size_t, const std::string&, std::vector<uint8_t>*,
                     std::vector<uint8_t>*) override {
    return false;
  }
  void randomBytes(uint8_t* out, const size_t len) override { RAND_bytes(out, static_cast<int>(len)); }

  // X25519 with OpenSSL's own key handling: the reference the device's base-point product is held to.
  static bool x25519(const uint8_t priv[32], const uint8_t pub[32], uint8_t out[32]) {
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> mine(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, priv, 32), EVP_PKEY_free);
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> theirs(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, pub, 32), EVP_PKEY_free);
    if (!mine || !theirs) return false;
    const std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(EVP_PKEY_CTX_new(mine.get(), nullptr),
                                                                          EVP_PKEY_CTX_free);
    size_t len = 32;
    return ctx && EVP_PKEY_derive_init(ctx.get()) > 0 && EVP_PKEY_derive_set_peer(ctx.get(), theirs.get()) > 0 &&
           EVP_PKEY_derive(ctx.get(), out, &len) > 0 && len == 32;
  }

  static bool publicKeyOf(const uint8_t priv[32], uint8_t pub[32]) {
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, priv, 32), EVP_PKEY_free);
    size_t len = 32;
    return key && EVP_PKEY_get_raw_public_key(key.get(), pub, &len) > 0 && len == 32;
  }

  static bool aes256GcmEncrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t* in, const size_t len,
                               uint8_t* out, uint8_t tag[16]) {
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(),
                                                                              EVP_CIPHER_CTX_free);
    int n = 0;
    int last = 0;
    return ctx && EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key, iv) > 0 &&
           EVP_EncryptUpdate(ctx.get(), out, &n, in, static_cast<int>(len)) > 0 &&
           EVP_EncryptFinal_ex(ctx.get(), out + n, &last) > 0 &&
           EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag) > 0;
  }
};
