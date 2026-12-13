// The reader's side of an LCP unlock: its key pair, the user key, and opening a content key the
// service wrapped to it, against OpenSSL in the service's place.
#include <LcpCrypto.h>
#include <LcpService.h>
#include <gtest/gtest.h>
#include <wolfssl/wolfcrypt/coding.h>

#include <cstring>

#include "OpensslCrypto.h"

namespace {

std::string b64(const uint8_t* data, const size_t len) { return lcp::base64(data, len); }

// What the service does: a fresh key pair, its secret with the reader's public key, HKDF, and
// AES-256-GCM over the content key.
lcp::WrappedKey wrapTo(const uint8_t (&readerPublic)[32], const uint8_t (&contentKey)[32]) {
  OpensslCrypto crypto;
  uint8_t ephemeralPrivate[32];
  uint8_t ephemeralPublic[32];
  crypto.randomBytes(ephemeralPrivate, sizeof(ephemeralPrivate));
  EXPECT_TRUE(OpensslCrypto::publicKeyOf(ephemeralPrivate, ephemeralPublic));
  uint8_t shared[32];
  EXPECT_TRUE(OpensslCrypto::x25519(ephemeralPrivate, readerPublic, shared));
  static constexpr char INFO[] = "lcp-key-wrap";
  uint8_t kek[32];
  EXPECT_TRUE(crypto.hkdfSha256(shared, sizeof(shared), reinterpret_cast<const uint8_t*>(INFO), sizeof(INFO) - 1, kek,
                                sizeof(kek)));
  uint8_t iv[12];
  crypto.randomBytes(iv, sizeof(iv));
  uint8_t ct[32];
  uint8_t tag[16];
  EXPECT_TRUE(OpensslCrypto::aes256GcmEncrypt(kek, iv, contentKey, sizeof(contentKey), ct, tag));
  return {b64(ephemeralPublic, 32), b64(iv, 12), b64(ct, 32), b64(tag, 16)};
}

struct Reader {
  OpensslCrypto crypto;
  uint8_t privateKey[32] = {};
  uint8_t publicKey[32] = {};
  Reader() { EXPECT_TRUE(lcp::deviceKeyPair(crypto, privateKey, publicKey)); }
};

const uint8_t kContentKey[32] = {0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe, 0x01, 0x23, 0x45,
                                 0x67, 0x89, 0xab, 0xcd, 0xef, 0xf0, 0xe1, 0xd2, 0xc3, 0xb4, 0xa5,
                                 0x96, 0x87, 0x78, 0x69, 0x5a, 0x4b, 0x3c, 0x2d, 0x1e, 0x0f};

}  // namespace

TEST(LcpCrypto, TheUserKeyIsTheSha256OfThePassphrase) {
  OpensslCrypto crypto;
  uint8_t key[32];
  lcp::userKey(crypto, "abc", 3, key);
  EXPECT_EQ(lcp::hex(key, sizeof(key)), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(LcpCrypto, TheDeviceKeyPairIsAnX25519PairAndTheSameEachTime) {
  const Reader reader;
  // Clamped (RFC 7748 5), and the public key is the one X25519 gives the private key.
  EXPECT_EQ(reader.privateKey[0] & 7, 0);
  EXPECT_EQ(reader.privateKey[31] & 0xC0, 0x40);
  uint8_t expected[32];
  ASSERT_TRUE(OpensslCrypto::publicKeyOf(reader.privateKey, expected));
  EXPECT_EQ(0, memcmp(reader.publicKey, expected, 32));

  const Reader again;
  EXPECT_EQ(0, memcmp(reader.privateKey, again.privateKey, 32));
  EXPECT_EQ(0, memcmp(reader.publicKey, again.publicKey, 32));
}

TEST(LcpCrypto, AContentKeyWrappedToTheReaderOpens) {
  Reader reader;
  const lcp::WrappedKey wrapped = wrapTo(reader.publicKey, kContentKey);
  uint8_t key[32] = {};
  ASSERT_TRUE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
  EXPECT_EQ(0, memcmp(key, kContentKey, 32));
}

TEST(LcpCrypto, AKeyWrappedToAnotherReaderDoesNot) {
  Reader reader;
  OpensslCrypto crypto;
  uint8_t otherPrivate[32];
  uint8_t otherPublic[32];
  crypto.randomBytes(otherPrivate, sizeof(otherPrivate));
  ASSERT_TRUE(OpensslCrypto::publicKeyOf(otherPrivate, otherPublic));
  uint8_t key[32];
  memset(key, 0xEE, sizeof(key));
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapTo(otherPublic, kContentKey), key));
  const uint8_t zeros[32] = {};
  EXPECT_EQ(0, memcmp(key, zeros, 32));  // nothing of a failed decryption is left
}

TEST(LcpCrypto, ATamperedTagDoesNotOpen) {
  Reader reader;
  lcp::WrappedKey wrapped = wrapTo(reader.publicKey, kContentKey);
  wrapped.tag[0] = wrapped.tag[0] == 'A' ? 'B' : 'A';
  uint8_t key[32];
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
}

TEST(LcpCrypto, FieldsOfTheWrongSizeAreRefused) {
  Reader reader;
  const lcp::WrappedKey good = wrapTo(reader.publicKey, kContentKey);
  const uint8_t sixteen[16] = {};
  uint8_t key[32];

  lcp::WrappedKey wrapped = good;
  wrapped.iv = b64(sixteen, 16);  // a GCM IV here is 12 bytes
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
  wrapped = good;
  wrapped.ct = b64(sixteen, 16);
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
  wrapped = good;
  wrapped.epk = "not base64!";
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
}

TEST(LcpCrypto, AnEphemeralKeyWithItsTopBitSetStillOpens) {
  // RFC 7748 5 ignores the bit; wolfCrypt refuses a key with it, so the reader clears it first.
  Reader reader;
  lcp::WrappedKey wrapped = wrapTo(reader.publicKey, kContentKey);
  uint8_t epk[32];
  word32 len = sizeof(epk) + 2;
  uint8_t buf[34];
  ASSERT_EQ(0, Base64_Decode(reinterpret_cast<const byte*>(wrapped.epk.data()), wrapped.epk.size(), buf, &len));
  memcpy(epk, buf, 32);
  epk[31] |= 0x80;
  wrapped.epk = b64(epk, 32);
  uint8_t key[32] = {};
  ASSERT_TRUE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
  EXPECT_EQ(0, memcmp(key, kContentKey, 32));
}

TEST(LcpCrypto, NoSecretAgreedOpensNothing) {
  // A low-order ephemeral key agrees an all-zero secret, which wolfCrypt, as built, returns. Whoever
  // sends one knows that secret, so a key they wrapped with it would pass the GCM tag: the reader
  // must refuse it before.
  Reader reader;
  const uint8_t zeros[32] = {};
  static constexpr char INFO[] = "lcp-key-wrap";
  uint8_t kek[32];
  ASSERT_TRUE(reader.crypto.hkdfSha256(zeros, sizeof(zeros), reinterpret_cast<const uint8_t*>(INFO), sizeof(INFO) - 1,
                                       kek, sizeof(kek)));
  const uint8_t iv[12] = {1};
  uint8_t ct[32];
  uint8_t tag[16];
  ASSERT_TRUE(OpensslCrypto::aes256GcmEncrypt(kek, iv, kContentKey, sizeof(kContentKey), ct, tag));
  const lcp::WrappedKey wrapped{b64(zeros, 32), b64(iv, 12), b64(ct, 32), b64(tag, 16)};

  reader.crypto.zeroSharedSecret = true;
  uint8_t key[32];
  EXPECT_FALSE(lcp::unwrapContentKey(reader.crypto, reader.privateKey, wrapped, key));
}
