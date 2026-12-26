#include "LcpStore.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <JsonFile.h>
#include <Logging.h>
#include <ObfuscationUtils.h>

namespace LcpStore {

namespace {

constexpr int VERSION = 1;
// Libraries a reader borrows from; past this the one remembered longest ago goes.
constexpr size_t MAX_PROVIDERS = 16;
// A user key is 64 hex characters.
constexpr size_t USER_KEY_HEX_LEN = 64;

// The file as a document: empty when it is missing, unreadable or of another version.
void load(JsonDocument& doc) {
  (void)JsonFile::read("LCP", FILE_PATH, doc);
  if (doc["v"].as<int>() != VERSION) doc.clear();
}

// load() before a save. False when the file is there and could not be read: it is read for every use, so nothing in RAM
// stands for it, and a save over it would forget the enrollment and every library's key.
bool loadToChange(JsonDocument& doc) {
  const bool mayChange = JsonFile::readToChange("LCP", FILE_PATH, doc);
  if (doc["v"].as<int>() != VERSION) doc.clear();
  return mayChange;
}

bool isUserKeyHex(const std::string& hex) {
  if (hex.size() != USER_KEY_HEX_LEN) return false;
  for (const char c : hex) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

// "" when the value does not decode to a user key: corrupt, or written with a key we do not have.
std::string decodeUserKey(const char* stored, const uint8_t* writerKey) {
  if (stored == nullptr || stored[0] == '\0') return {};
  bool ok = false;
  std::string hex = obfuscation::deobfuscateFromBase64(stored, USER_KEY_HEX_LEN, &ok, nullptr, writerKey);
  if (!ok || !isUserKeyHex(hex)) return {};
  return hex;
}

bool save(JsonDocument& doc) {
  doc["v"] = VERSION;
  Storage.mkdir("/.crosspoint");
  if (!JsonFile::save("LCP", FILE_PATH, doc)) {
    LOG_ERR("LCP", "Could not save %s", FILE_PATH);
    return false;
  }
  return true;
}

}  // namespace

std::string deviceIdFor(const std::string& publicKeyB64) {
  JsonDocument doc;
  load(doc);
  const char* deviceId = doc["deviceId"] | "";
  const char* stored = doc["publicKey"] | "";
  if (deviceId[0] == '\0' || publicKeyB64 != stored) return {};
  return deviceId;
}

bool saveEnrollment(const std::string& deviceId, const std::string& publicKeyB64) {
  JsonDocument doc;
  if (!loadToChange(doc)) return false;
  doc["deviceId"] = deviceId;
  doc["publicKey"] = publicKeyB64;
  return save(doc);
}

void forgetEnrollment() {
  JsonDocument doc;
  if (!loadToChange(doc) || doc["deviceId"].isNull()) return;
  doc.remove("deviceId");
  doc.remove("publicKey");
  save(doc);
}

std::string userKeyFor(const std::string& provider) {
  if (provider.empty()) return {};
  JsonDocument doc;
  load(doc);
  const char* stored = doc["providers"][provider] | "";
  if (stored[0] == '\0') return {};
  uint8_t writerKey[6] = {};
  const bool otherReader =
      obfuscation::passwordWriter(doc["keyId"] | "", writerKey) == obfuscation::PasswordWriter::OtherReader;
  return decodeUserKey(stored, otherReader ? writerKey : nullptr);
}

void rememberUserKey(const std::string& provider, const std::string& userKeyHex) {
  if (provider.empty() || !isUserKeyHex(userKeyHex)) return;
  JsonDocument doc;
  if (!loadToChange(doc)) return;
  JsonObject providers =
      doc["providers"].is<JsonObject>() ? doc["providers"].as<JsonObject>() : doc["providers"].to<JsonObject>();
  // A card from another reader: its keys are saved again under ours, or they would be lost with the
  // key id this save rewrites.
  uint8_t writerKey[6] = {};
  if (obfuscation::passwordWriter(doc["keyId"] | "", writerKey) == obfuscation::PasswordWriter::OtherReader) {
    for (JsonPair entry : providers) {
      const std::string hex = decodeUserKey(entry.value() | "", writerKey);
      if (hex.empty()) {
        entry.value().set("");  // unreadable: asked for again; the cap below drops it first
      } else {
        entry.value().set(obfuscation::obfuscateToBase64(hex));
      }
    }
  }
  doc["keyId"] = obfuscation::deviceKeyId();
  providers.remove(provider);
  while (providers.size() >= MAX_PROVIDERS) providers.remove(providers.begin());
  providers[provider] = obfuscation::obfuscateToBase64(userKeyHex);
  save(doc);
}

}  // namespace LcpStore
