#pragma once

#include <ArduinoJson.h>
#include <HalStorage.h>

#include <cstdint>
#include <vector>

class CrossPointSettings;
class CrossPointState;
class WifiCredentialStore;
class KOReaderCredentialStore;
struct LegacyRecentBook;
class OpdsServerStore;
enum class RecentBooksLoad : uint8_t;  // RecentBooksStore.h

namespace JsonSettingsIO {

// CrossPointSettings
bool saveSettings(const CrossPointSettings& s, const char* path);
void loadSettings(CrossPointSettings& s, const JsonDocument& doc, bool* needsResave = nullptr);

// CrossPointState
// Writes the state to `copyPath` first, when given, and then to `path`, from one document: a save cut short leaves
// one of the two whole (CrossPointState::loadFromFile()).
bool saveState(const CrossPointState& s, const char* path, const char* copyPath = nullptr);
void loadState(CrossPointState& s, const JsonDocument& doc);

// WifiCredentialStore
bool saveWifi(const WifiCredentialStore& store, const char* path);
void loadWifi(WifiCredentialStore& store, const JsonDocument& doc, bool* needsResave = nullptr);

// KOReaderCredentialStore
bool saveKOReader(const KOReaderCredentialStore& store, const char* path);
void loadKOReader(KOReaderCredentialStore& store, const JsonDocument& doc, bool* needsResave = nullptr);

// recent.json, read once as the list moves to recent-books.bin (RecentBooksStore)
RecentBooksLoad loadRecentBooks(std::vector<LegacyRecentBook>& out, const char* json);

// OpdsServerStore
bool saveOpds(const OpdsServerStore& store, const char* path);
void loadOpds(OpdsServerStore& store, const JsonDocument& doc, bool* needsResave = nullptr);

}  // namespace JsonSettingsIO
