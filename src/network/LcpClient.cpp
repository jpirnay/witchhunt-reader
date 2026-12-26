#include "LcpClient.h"

#include <BookKey.h>
#include <LcpCrypto.h>
#include <LcpService.h>
#include <Logging.h>
#include <WolfsslCrypto.h>

#include <cstring>

#include "LcpStore.h"
#include "network/HttpDownloader.h"

// Official release builds get the key from the release workflow; any other build carries none.
#ifndef FREEINK_LCP_RELEASE_KEY
#define FREEINK_LCP_RELEASE_KEY ""
#endif

namespace LcpClient {

namespace {

constexpr char RELEASE_KEY[] = FREEINK_LCP_RELEASE_KEY;
// The service's answers are a device id or a wrapped key, a few hundred bytes; a longer one is no answer of its.
constexpr size_t MAX_RESPONSE = 2048;

// POSTs body as JSON and keeps the answer in response. The HTTP status, or a negative client error.
int postJson(const char* url, const std::string& body, std::string& response) {
  response.clear();
  static const HttpDownloader::Headers HEADERS = {{"Content-Type", "application/json"}};
  return HttpDownloader::request(
      "POST", url, HEADERS, body, nullptr,
      [&response](int /*status*/, const uint8_t* data, const size_t len) {
        if (response.size() + len > MAX_RESPONSE) return false;
        response.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      crosspoint::TlsPolicy::Strict);
}

Unlock enrol(const uint8_t (&publicKey)[32], const std::string& publicKeyB64, std::string& deviceId) {
  if (!officialBuild()) {
    LOG_ERR("LCP", "This build carries no release key: it cannot enrol");
    return Unlock::NOT_OFFICIAL_BUILD;
  }
  std::string response;
  const int status = postJson(lcp::ENROLL_URL, lcp::enrollRequest(RELEASE_KEY, publicKey), response);
  if (status != 200 || !lcp::parseEnrollResponse(response, &deviceId)) {
    LOG_ERR("LCP", "Enrolment failed (status %d)", status);
    return Unlock::FAILED;
  }
  // Not saved: the next loan enrols again, which the service allows.
  if (!LcpStore::saveEnrollment(deviceId, publicKeyB64)) LOG_ERR("LCP", "Enrolment not saved");
  return Unlock::OK;
}

}  // namespace

bool officialBuild() { return RELEASE_KEY[0] != '\0'; }

std::string userKeyHex(const std::string& passphrase) {
  freeink::content::WolfsslCrypto crypto;
  uint8_t key[32];
  lcp::userKey(crypto, passphrase.data(), passphrase.size(), key);
  std::string hex = lcp::hex(key, sizeof(key));
  memset(key, 0, sizeof(key));
  return hex;
}

Unlock unlock(const std::string& license, const std::string& userKeyHex, const std::string& bookPath) {
  freeink::content::WolfsslCrypto crypto;
  uint8_t privateKey[32];
  uint8_t publicKey[32];
  if (!lcp::deviceKeyPair(crypto, privateKey, publicKey)) {
    LOG_ERR("LCP", "No device key");
    return Unlock::FAILED;
  }
  const std::string publicKeyB64 = lcp::base64(publicKey, sizeof(publicKey));
  std::string deviceId = LcpStore::deviceIdFor(publicKeyB64);

  Unlock result = Unlock::FAILED;
  // Twice at most: a 401 says the service no longer knows this reader (revoked, or its registry reset), and one
  // new enrolment answers that.
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (deviceId.empty()) {
      result = enrol(publicKey, publicKeyB64, deviceId);
      if (result != Unlock::OK) break;
    }
    std::string response;
    const std::string request = lcp::unlockRequest(deviceId, userKeyHex, license);
    if (request.empty()) {
      LOG_ERR("LCP", "No memory to send a license of %u bytes", static_cast<unsigned>(license.size()));
      result = Unlock::FAILED;
      break;
    }
    const int status = postJson(lcp::UNLOCK_URL, request, response);
    if (status == lcp::STATUS_UNKNOWN_DEVICE && attempt == 0) {
      LOG_INF("LCP", "The service does not know this reader: enrolling again");
      LcpStore::forgetEnrollment();
      deviceId.clear();
      continue;
    }
    if (status == lcp::STATUS_WRONG_PASSPHRASE) {
      result = Unlock::WRONG_PASSPHRASE;
      break;
    }
    if (status == lcp::STATUS_UNSUPPORTED_PROFILE) {
      LOG_ERR("LCP", "The service cannot open this license's profile");
      result = Unlock::UNSUPPORTED_PROFILE;
      break;
    }
    lcp::WrappedKey wrapped;
    int64_t expiresAt = 0;
    uint8_t contentKey[32];
    if (status != 200 || !lcp::parseUnlockResponse(response, &wrapped, &expiresAt) ||
        !lcp::unwrapContentKey(crypto, privateKey, wrapped, contentKey)) {
      LOG_ERR("LCP", "Unlock failed (status %d)", status);
      result = Unlock::FAILED;
      break;
    }
    const bool written = bookkey::write(bookPath, contentKey, sizeof(contentKey), expiresAt);
    memset(contentKey, 0, sizeof(contentKey));
    if (!written) LOG_ERR("LCP", "Could not write the key of %s", bookPath.c_str());
    result = written ? Unlock::OK : Unlock::FAILED;
    break;
  }
  memset(privateKey, 0, sizeof(privateKey));
  return result;
}

}  // namespace LcpClient
