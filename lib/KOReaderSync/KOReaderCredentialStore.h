#pragma once
#include <ArduinoJson.h>

#include <cstdint>
#include <string>

// Document matching method for KOReader sync
enum class DocumentMatchMethod : uint8_t {
  FILENAME = 0,  // Match by filename (simpler, works across different file sources)
  BINARY = 1,    // Match by partial MD5 of file content (more accurate, but files must be identical)
};

// How the compare flow resolves a difference between local and remote progress.
enum class KOReaderSyncBehavior : uint8_t {
  ASK_EVERY_TIME = 0,  // Always show the Apply/Upload chooser.
  SMART = 1,           // Resolve it without asking: whichever side is further wins.
};

class KOReaderCredentialStore;
namespace JsonSettingsIO {
bool saveKOReader(const KOReaderCredentialStore& store, const char* path);
void loadKOReader(KOReaderCredentialStore& store, const JsonDocument& doc, bool* needsResave);
}  // namespace JsonSettingsIO

/**
 * Singleton class for storing KOReader sync credentials on the SD card.
 * Passwords are XOR-obfuscated with the device's unique hardware MAC address
 * and base64-encoded before writing to JSON (not cryptographically secure,
 * but prevents casual reading and ties credentials to the specific device).
 */
class KOReaderCredentialStore {
 private:
  static KOReaderCredentialStore instance;
  std::string username;
  std::string password;
  // The password came from a koreader.json that names no key and could not be told to be this
  // reader's: its bytes may be another reader's, so no save records this reader's key id beside
  // it (JsonSettingsIO::saveKOReader()). A new password is this reader's.
  bool passwordKeyUnknown = false;
  std::string serverUrl;                                            // Custom sync server URL (empty = default)
  DocumentMatchMethod matchMethod = DocumentMatchMethod::FILENAME;  // Default to filename for compatibility
  bool sendMetadata = false;
  // New installs get the one-tap flow. An existing koreader.json that predates this key is
  // migrated to ASK_EVERY_TIME on load, so nobody's sync silently changes behaviour.
  KOReaderSyncBehavior syncBehavior = KOReaderSyncBehavior::SMART;

  // Auto background sync fields
  bool syncOnWake = false;
  bool syncOnSleep = false;
  uint16_t pushIntervalPages = 0;
  bool showSyncIndicator = true;

  // Private constructor for singleton
  KOReaderCredentialStore() = default;

  friend bool JsonSettingsIO::saveKOReader(const KOReaderCredentialStore&, const char*);
  friend void JsonSettingsIO::loadKOReader(KOReaderCredentialStore&, const JsonDocument&, bool*);

 public:
  // Delete copy constructor and assignment
  KOReaderCredentialStore(const KOReaderCredentialStore&) = delete;
  KOReaderCredentialStore& operator=(const KOReaderCredentialStore&) = delete;

  // Get singleton instance
  static KOReaderCredentialStore& getInstance() { return instance; }

  static constexpr uint16_t PUSH_INTERVAL_MAX_PAGES = 64;

  // Save/load from SD card
  bool saveToFile() const;
  bool loadFromFile();

  // Credential management
  void setCredentials(const std::string& user, const std::string& pass);
  const std::string& getUsername() const { return username; }
  const std::string& getPassword() const { return password; }

  // Get MD5 hash of password for API authentication
  std::string getMd5Password() const;

  // Check if credentials are set
  bool hasCredentials() const;

  // Clear credentials
  void clearCredentials();

  // Server URL management
  void setServerUrl(const std::string& url);
  // setServerUrl() for an edit made where the password is not shown (the web API, the serial SET): the
  // stored password stays only when the URL stays on the same server (KOReaderServerUrl::keepsLogin()).
  void changeServerUrl(const std::string& url);
  const std::string& getServerUrl() const { return serverUrl; }

  // Get base URL for API calls (with http:// normalization if no protocol, falls back to default)
  std::string getBaseUrl() const;

  // Document matching method
  void setMatchMethod(DocumentMatchMethod method);
  DocumentMatchMethod getMatchMethod() const { return matchMethod; }

  // Send document metadata (filename, title, authors) with progress uploads
  void setSendMetadata(bool value);
  bool getSendMetadata() const { return sendMetadata; }

  // How the compare flow resolves a local/remote difference
  void setSyncBehavior(KOReaderSyncBehavior behavior);
  KOReaderSyncBehavior getSyncBehavior() const { return syncBehavior; }

  void setSyncOnWake(bool enabled) { syncOnWake = enabled; }
  bool getSyncOnWake() const { return syncOnWake; }
  void setSyncOnSleep(bool enabled) { syncOnSleep = enabled; }
  bool getSyncOnSleep() const { return syncOnSleep; }
  void setPushIntervalPages(const uint16_t pages) {
    pushIntervalPages = pages > PUSH_INTERVAL_MAX_PAGES ? PUSH_INTERVAL_MAX_PAGES : pages;
  }
  uint16_t getPushIntervalPages() const { return pushIntervalPages; }
  void setShowSyncIndicator(bool enabled) { showSyncIndicator = enabled; }
  bool getShowSyncIndicator() const { return showSyncIndicator; }
};

// Helper macro to access credential store
#define KOREADER_STORE KOReaderCredentialStore::getInstance()
