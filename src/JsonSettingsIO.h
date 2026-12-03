#pragma once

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
bool loadSettings(CrossPointSettings& s, const char* json, bool* needsResave = nullptr);

// CrossPointState
// Writes the state to `copyPath` first, when given, and then to `path`, from one document: a save cut short leaves
// one of the two whole (CrossPointState::loadFromFile()).
bool saveState(const CrossPointState& s, const char* path, const char* copyPath = nullptr);
bool loadState(CrossPointState& s, const char* json);

// WifiCredentialStore
bool saveWifi(const WifiCredentialStore& store, const char* path);
bool loadWifi(WifiCredentialStore& store, const char* json, bool* needsResave = nullptr);

// KOReaderCredentialStore
bool saveKOReader(const KOReaderCredentialStore& store, const char* path);
bool loadKOReader(KOReaderCredentialStore& store, const char* json, bool* needsResave = nullptr);

// recent.json, read once as the list moves to recent-books.bin (RecentBooksStore)
RecentBooksLoad loadRecentBooks(std::vector<LegacyRecentBook>& out, const char* json);

// OpdsServerStore
bool saveOpds(const OpdsServerStore& store, const char* path);
bool loadOpds(OpdsServerStore& store, const char* json, bool* needsResave = nullptr);

}  // namespace JsonSettingsIO
