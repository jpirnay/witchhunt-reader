#include "CrossPointWebServer.h"

#include <ArduinoJson.h>
#include <BoardConfig.h>
#include <BookCache.h>
#include <BookKey.h>
#include <CjkUiPacks.h>
#include <Epub.h>
#include <FileReplace.h>
#include <FileRespell.h>
#include <FsHelpers.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <HalSystem.h>  // feedWatchdog()
#include <HeapFit.h>
#include <JsonFile.h>
#include <JsonText.h>
#include <Logging.h>
#include <Memory.h>
#include <Txt.h>
#include <WiFi.h>
#include <WolfsslCrypto.h>
#include <Xtc.h>
#include <XteinkDetect.h>
#include <base64.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <uri/UriBraces.h>
#include <wolfssl/wolfcrypt/aes.h>
#include <wolfssl/wolfcrypt/coding.h>
#include <wolfssl/wolfcrypt/hash.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "BookCacheReset.h"
#include "BookRelocation.h"
#include "BootDiagnostics.h"
#include "ChunkedResponse.h"
#include "CrossPointSettings.h"
#include "DeviceSecret.h"
#include "FontInstaller.h"
#include "GlobalBookmarkIndex.h"
#include "HttpFileStreamer.h"
#include "MultipartRoute.h"
#include "OpdsServerStore.h"
#include "PluginReach.h"
#include "PluginRelay.h"
#include "ReadingStats.h"
#include "SdCardFontGlobals.h"
#include "SdCardFontRegistry.h"
#include "SerialTestApi.h"
#include "SettingsByKey.h"
#include "SettingsList.h"
#include "SystemStatus.h"
#include "UiLanguagePacks.h"
#include "UploadStallTolerance.h"
#include "WebAssets.h"
#include "WebDAVHandler.h"
#include "WebPathGuard.h"
#include "WifiCredentialStore.h"
#include "WifiNetworkEdit.h"
#include "activities/home/HomeMenu.h"
#include "components/UITheme.h"
#include "components/themes/PanelMetrics.h"
#include "components/themes/lyra/HomeLayoutFile.h"
#include "components/themes/lyra/LyraTilesTheme.h"
#include "html/WebSetupPageHtml.generated.h"
#include "network/HttpDownloader.h"
#include "util/ByteSize.h"
#include "util/FontDownloadRules.h"
#include "util/FontManifestReader.h"
#include "util/OpdsLoginScope.h"
#include "util/PanelProbeText.h"
#include "util/PluginLocations.h"
#include "util/UrlUtils.h"

extern GfxRenderer renderer;  // main.cpp: the Home Screen API reads the panel's size and orientation

// Log free heap + max contiguous block at a named point.
#define LOG_WEB_MEM(tag)                                                                                              \
  LOG_DBG("WEB", "[MEM] %s — free=%lu maxAlloc=%lu minSinceBoot=%lu", (tag), (unsigned long)esp_get_free_heap_size(), \
          (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT),                      \
          (unsigned long)esp_get_minimum_free_heap_size())

// Minimum free heap to attempt serving a response. Below this threshold the
// WebServer library's internal malloc(11) for chunked chunk-size headers fails
// silently, producing malformed HTTP that the browser rejects.
// Minimum maxAlloc to serve a JSON response (sendJson malloc + _prepareHeader String).
static constexpr uint32_t MIN_HEAP_FOR_JSON = 8192;
// Minimum maxAlloc to serve a gzip'd page: the setup page via send_P, or a
// bundle page streamed from the card through a 4KB buffer (WebAssets::serve).
// send_P itself needs no payload heap, but _prepareHeader's String + the two
// sendHeader RequestArgument nodes + the chunk-size malloc(11) add ~1KB of
// small allocs that fragment badly on an already-tight heap. The log shows
// root_enter at maxAlloc=9716 causing catastrophic fragmentation (exit=2036),
// so we require 12KB headroom before attempting a large static file.
static constexpr uint32_t MIN_HEAP_FOR_HTML = 12288;

// The answer to a request the heap cannot serve now: 503, and when to ask again.
static void sendLowMemory(WebServer* server) {
  server->sendHeader("Retry-After", "5");
  server->send(503, "application/json", "{\"error\":\"low memory\"}");
}

static bool rejectIfLowMemory(WebServer* server, uint32_t minAlloc = MIN_HEAP_FOR_JSON) {
  const uint32_t avail = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  if (avail >= minAlloc) {
    return false;
  }
  LOG_DBG("WEB", "Low memory — rejecting request (maxAlloc=%lu, need=%lu)", (unsigned long)avail,
          (unsigned long)minAlloc);
  sendLowMemory(server);
  return true;
}

namespace {
using ProtectedPaths::Target;

// Whether a request may reach into dot-folders: only once the user has chosen to see
// hidden files, the same switch that decides whether the listing shows them.
bool hiddenAllowed() { return SETTINGS.showHiddenFiles != 0; }

constexpr uint16_t UDP_PORTS[] = {54982, 48123, 39001, 44044, 59678};
constexpr uint16_t LOCAL_UDP_PORT = 8134;

// Static pointer for WebSocket callback (WebSocketsServer requires C-style callback)
CrossPointWebServer* wsInstance = nullptr;

// WebSocket upload state
FsFile wsUploadFile;
String wsUploadFileName;
String wsUploadPath;
size_t wsUploadSize = 0;
size_t wsUploadReceived = 0;
unsigned long wsUploadStartTime = 0;
bool wsUploadInProgress = false;
uint8_t wsUploadClientNum = 255;  // 255 = no active upload client
size_t wsLastProgressSent = 0;
String wsLastCompleteName;
size_t wsLastCompleteSize = 0;
unsigned long wsLastCompleteAt = 0;

// Last successful HTTP /delete request (reported alongside the WS upload status)
String lastDeleteName;
size_t lastDeleteCount = 0;
unsigned long lastDeleteAt = 0;

// The state above outlives a server. A PSRAM board can run the next web session in the same boot
// (wifi_session::end()), whose Calibre screen would report the last session's finished upload or deletion, and whose
// uploads would start from a stale client number or progress. begin() and stop() start each server from nothing.
void resetWsUploadState() {
  if (wsUploadFile) wsUploadFile.close();
  wsUploadFileName = String();
  wsUploadPath = String();
  wsUploadSize = 0;
  wsUploadReceived = 0;
  wsUploadStartTime = 0;
  wsUploadInProgress = false;
  wsUploadClientNum = 255;
  wsLastProgressSent = 0;
  wsLastCompleteName = String();
  wsLastCompleteSize = 0;
  wsLastCompleteAt = 0;
  lastDeleteName = String();
  lastDeleteCount = 0;
  lastDeleteAt = 0;
}

// An upload (HTTP or WebSocket) is written to <file>.part and takes the place of <file> only once
// it has all arrived, so one that breaks off -- Wi-Fi gone, the browser closed, Back on the device
// -- leaves the file it would replace as it was. The file used to be removed before the first
// byte came. From crosspoint-reader PR #2053 (Danila Yudin, @sabraman), which stages both uploads
// in temporary files; the names and FileReplace are ours.
constexpr char UPLOAD_PART_SUFFIX[] = ".part";

// How long one /delete request works on a folder before it answers 202 for the rest. The server runs on the loop task:
// until it answers, Back on the device does nothing. One book's cache alone can take longer (502 files took 6.6 s on
// the Murphy M3).
constexpr uint32_t FOLDER_DELETE_SLICE_MS = 2000;

// Closes a complete upload and puts it in the place of `filePath`. False when either fails: the
// caller then discards the part, and any file that was there stays.
bool finishUploadPart(FsFile& file, const String& filePath) {
  // close() writes the last cached sector and the directory entry: a failure there leaves the
  // upload cut short.
  if (!file.close()) return false;
  const String partPath = filePath + UPLOAD_PART_SUFFIX;
  return FileReplace::replace(partPath.c_str(), filePath.c_str());
}

// Recursively clear book caches for all ebooks inside a directory
void clearBookCachesInDirectory(const String& dirPath) {
  HalSystem::feedWatchdog();
  yield();
  FsFile dir = Storage.open(dirPath.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return;
  }
  // A name that did not fit would come back empty, and a folder's child would be the folder itself.
  const auto name = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!name) {
    LOG_ERR("WEB", "OOM: name buffer for %s", dirPath.c_str());
    dir.close();
    return;
  }
  FsFile entry = dir.openNextFile();
  while (entry) {
    HalSystem::feedWatchdog();
    yield();
    entry.getName(name.get(), FsHelpers::MAX_FILE_NAME_BYTES);
    String childPath = dirPath;
    if (!childPath.endsWith("/")) childPath += "/";
    childPath += name.get();
    if (entry.isDirectory()) {
      entry.close();
      clearBookCachesInDirectory(childPath);
    } else {
      entry.close();
      clearBookCacheIfNeeded(childPath, BookCache::Keep::Nothing);
    }
    entry = dir.openNextFile();
  }
  dir.close();
}

String normalizeWebPath(const String& inputPath) {
  if (inputPath.isEmpty() || inputPath == "/") {
    return "/";
  }
  std::string normalized = FsHelpers::normalisePath(inputPath.c_str());
  String result = normalized.c_str();
  if (result.isEmpty()) {
    return "/";
  }
  if (!result.startsWith("/")) {
    result = "/" + result;
  }
  if (result.length() > 1 && result.endsWith("/")) {
    result = result.substring(0, result.length() - 1);
  }
  return result;
}

// For a client-supplied NAME (a rename target), judged as SdFat will store it. A name
// that trims to nothing ("..", "...") is refused too: there is nothing to store.
// Paths go through isProtectedWebPath() instead, which checks every segment.
bool isProtectedItemName(const String& name) {
  const std::string_view stored = ProtectedPaths::effectiveName(std::string_view(name.c_str(), name.length()));
  return stored.empty() || ProtectedPaths::isProtectedName(stored);
}

// True when `s` is usable as a single path component: no separator, and not a
// self/parent reference, so it cannot escape the folder it is joined to.
// Rejecting "/" outright also means plugin folders are flat - no subdirectories.
//
// Only the EXACT components "." and ".." are refused. Refusing every name that
// merely CONTAINED ".." -- what this did before -- also threw out legitimate
// files like "volume..2.epub" or "notes...txt", none of which can traverse
// anywhere: a component with no separator in it resolves inside its parent
// whatever it is called. Narrowed per crosspoint-reader PR #3353.
bool isSafePathComponent(const String& s) {
  return !s.isEmpty() && s.indexOf('/') < 0 && s.indexOf('\\') < 0 && s != "." && s != "..";
}

const char* pluginContentType(const String& file) {
  if (file.endsWith(".js")) return "application/javascript";
  if (file.endsWith(".css")) return "text/css";
  if (file.endsWith(".html")) return "text/html";
  if (file.endsWith(".json")) return "application/json";
  if (file.endsWith(".svg")) return "image/svg+xml";
  return "application/octet-stream";
}

// A manifest carries a title and a mount point. The cap keeps a stray large
// file in a plugin folder from being read into the heap; 4KB is far more than
// the handful of fields the format defines.
constexpr size_t PLUGIN_MANIFEST_MAX_BYTES = 4096;

// A device.json, read only to see which files it names (deviceJsonNames()); the largest in the Plugin Hub is 6.2 KB.
constexpr size_t PLUGIN_DEVICE_JSON_MAX_BYTES = 8192;

// /api/plugin-fs is the small-file door; anything bigger belongs in /upload,
// which streams instead of buffering the whole body in the request.
constexpr size_t PLUGIN_FS_MAX_BYTES = 64u * 1024u;

// Whether the device.json in pluginDir names `path` (normalised) as one of its files: token.file,
// token.refresh_file, config.file (PluginLocations::namesPath()). Upstream lets a plugin keep its token and config at
// any path but the credential stores (lingoblend: /.crosspoint/lingoblend.json); here a plugin otherwise reaches only
// its own folder, so the web server lets these exact files through as well, after isProtectedPluginFile(). A
// device.json is a few KB (6 KB the largest in the Plugin Hub), and this runs only for a request the other rules
// refused. It is parsed here, beside the manifests, whole: a stream reader or a filter, or the same parse in another
// file, makes ArduinoJson build a parser of its own, kilobytes of flash.
bool deviceJsonNames(const std::string& pluginDir, const std::string& path) {
  // The read takes one block of the file's size from the throwing operator new (-fno-exceptions: a failure aborts).
  // Without the room, the file counts as not named and the request stays refused. ArduinoJson's own pool allocations
  // fail softly.
  if (!heapHasBlockFor(PLUGIN_DEVICE_JSON_MAX_BYTES)) return false;
  std::string text;
  if (!Storage.readFileToString("WEB", pluginDir + "/device.json", PLUGIN_DEVICE_JSON_MAX_BYTES, text)) return false;
  JsonDocument doc;
  if (JsonText::parse(doc, text) != DeserializationError::Ok) return false;
  const char* named[] = {doc["token"]["file"] | "", doc["token"]["refresh_file"] | "", doc["config"]["file"] | ""};
  return std::any_of(std::begin(named), std::end(named),
                     [&](const char* n) { return PluginLocations::namesPath(n, pluginDir, path); });
}

// Whether any installed plugin's device.json names `path`. Reads every device.json, so it is only asked about a
// request the other rules already refused.
bool anyDeviceJsonNames(const std::string& path) {
  for (const PluginLocations::Entry& e : PluginLocations::scanPlugins()) {
    if (e.hasDeviceJson && deviceJsonNames(e.dir, path)) return true;
  }
  return false;
}

// The redirect check for the relay and fetch-to-SD: a redirect is followed only to a host the
// plugin may reach as well, so the allowlist decides where the device actually connects
// and not merely where the first request went. A refused host goes to *refused, so the answer can
// name it and the page ask for it, as for the first request: a GitHub release file redirects to
// its CDN. A redirect to a URL without a host to judge (user info, say) fails the transfer and
// names nothing: no approval could make it go. `reach` must outlive the transfer.
HttpDownloader::RedirectFilter redirectsWithinAllowlist(const String& plugin, const PluginHosts::Reach& reach,
                                                        std::string* refused) {
  return [plugin, &reach, refused](const std::string& next) {
    if (reach.allows(next)) return true;
    const std::string host = PluginHosts::urlHost(next);
    LOG_DBG("WEB", "Redirect refused for %s: %s not allowed", plugin.c_str(), host.c_str());
    if (refused && !host.empty()) *refused = host;
    return false;
  };
}

// A refused host, named so the page can ask the user to approve it (POST /api/plugins/hosts).
void sendRefusedHost(WebServer* server, const std::string& host) {
  std::string body = "{\"error\":\"host not allowed for this plugin\",\"host\":";
  PluginRelay::appendJsonString(body, host);
  body += '}';
  server->send(403, "application/json", body.c_str());
}

// A refused URL: 403 naming its host, or 400 when it has no host the device would connect to (user info, a port out
// of range), which no approval can change.
void sendHostRefused(WebServer* server, const std::string& url) {
  const std::string host = PluginHosts::urlHost(url);
  if (host.empty()) {
    server->send(400, "application/json", "{\"error\":\"invalid url\"}");
    return;
  }
  sendRefusedHost(server, host);
}

// The host check of the relay and fetch-to-SD: whether `url` goes to a host `plugin` may reach (PluginReach::load():
// its manifest's allowedHosts and the user's approvals, or the built-in hosts of the ":details" scope). Absent or
// empty means nothing: the relay is opt-in per plugin, and a plugin's reach is readable in its own folder before it is
// installed. False after answering: 503 without the room to read the lists, else sendHostRefused(). `reach` is left
// filled for the transfer's redirect check.
bool requireReachable(WebServer* server, const char* what, const String& plugin, const std::string& url,
                      PluginHosts::Reach& reach) {
  if (PluginReach::load(reach, plugin.c_str()) == PluginReach::Load::NoRoom) {
    sendLowMemory(server);
    return false;
  }
  if (reach.allows(url)) return true;
  LOG_DBG("WEB", "%s refused for %s: %s not allowed", what, plugin.c_str(), PluginHosts::urlHost(url).c_str());
  sendHostRefused(server, url);
  return false;
}

// A plugin's request headers, as upstream passes them (an object) or as a list of [name, value] pairs (for a header
// named twice). False when one is not allowed (PluginRelay::requestHeaderAllowed()).
bool parseRelayHeaders(const JsonVariantConst src, HttpDownloader::Headers& out) {
  const auto add = [&out](const char* name, const char* value) {
    if (!name || !value || !PluginRelay::requestHeaderAllowed(name, value)) return false;
    out.emplace_back(name, value);
    return true;
  };
  if (src.is<JsonObjectConst>()) {
    for (JsonPairConst kv : src.as<JsonObjectConst>()) {
      if (!add(kv.key().c_str(), kv.value().as<const char*>())) return false;
    }
  } else if (src.is<JsonArrayConst>()) {
    for (JsonVariantConst pair : src.as<JsonArrayConst>()) {
      if (!add(pair[0].as<const char*>(), pair[1].as<const char*>())) return false;
    }
  }
  return true;
}

std::string upperAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::toupper(c); });
  return s;
}

// A JSON POST must say so. A cross-site page may send a "simple" request (text/plain or form data) without the
// browser asking first; application/json makes the browser ask, and this server answers no such question, so
// another site cannot drive these endpoints through the user's browser. Upstream's relay parses any body.
bool requireJsonBody(WebServer* server) {
  if (server->header("Content-Type").startsWith("application/json") && server->hasArg("plain")) return true;
  server->send(415, "application/json", "{\"error\":\"expected an application/json body\"}");
  return false;
}

// Where a plugin may write, or "" when the path is refused.
//
// Containment comes from normalizeWebPath: FsHelpers::normalisePath resolves
// every ".." against the components before it and no-ops once nothing is left,
// so the result cannot climb above the card root. No separate ".." check is
// needed - and a textual one would be wrong, because by this point ".." can
// only survive inside a filename ("my..book.epub"), which is legitimate.
//
// The protection rule is the one /upload applies to its target: every segment,
// not just the file name, which on its own let a plugin write into /.crosspoint.
String pluginWriteTarget(const String& rawPath) {
  String path = normalizeWebPath(rawPath);
  if (path.isEmpty() || path == "/" || path.endsWith("/")) return "";
  if (isProtectedWebPath(path, Target::Item, hiddenAllowed())) return "";
  return path;
}

// For a plugin's own writes: what /upload accepts, anything inside the plugin's own folder (which for one the Plugins
// page installed sits in /.crosspoint: upstream plugins keep their token and settings there), and the exact files its
// device.json names as its own (lingoblend's /.crosspoint/lingoblend.json, say), which upstream allows anywhere but
// the credential stores.
String pluginWriteTarget(const String& plugin, const String& rawPath) {
  const String allowed = pluginWriteTarget(rawPath);
  if (!allowed.isEmpty() || !isSafePathComponent(plugin)) return allowed;
  const String path = normalizeWebPath(rawPath);
  const std::string own = PluginLocations::findPluginDir(plugin.c_str());
  if (own.empty() || path.endsWith("/")) return "";
  const std::string p = path.c_str();
  const std::string prefix = own + "/";
  if (p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0) return path;
  return deviceJsonNames(own, p) && !isProtectedPluginFile(path) ? path : String();
}

// Ceiling on a relayed response. Nothing is buffered (see handleRelay), so this
// only bounds how long one request may occupy the single-connection server.
constexpr size_t MAX_RELAY_BYTES = 4u * 1024u * 1024u;

// Ceiling on the JSON request of the relay's POST form and of /api/fetch's JSON form, body included: what a plugin
// sends a service (a sign-in, an Adobe request, a small WebDAV PUT) is a few KB, and files go up through /upload. The
// same as writeFile's cap (/api/plugin-fs).
constexpr size_t MAX_RELAY_REQUEST_BYTES = 64u * 1024u;

// Parses a plugin's JSON request (requireJsonBody() already passed). Its text is held three times while the parse
// runs: the server's own copy, the String arg() hands out, and the document's strings. The last two fail softly (an
// Arduino String, ArduinoJson's allocator), so a request the heap cannot take is answered 503, not taken for bad JSON;
// past MAX_RELAY_REQUEST_BYTES it is refused before any copy. False after answering.
bool parsePluginRequest(WebServer* server, JsonDocument& req) {
  if (server->clientContentLength() > static_cast<int>(MAX_RELAY_REQUEST_BYTES)) {
    server->send(413, "application/json", "{\"error\":\"request too large\"}");
    return false;
  }
  const String text = server->arg("plain");
  // requireJsonBody() saw a body, and the server keeps one only when it has bytes: an empty copy is a failed one.
  if (text.isEmpty()) {
    LOG_ERR("WEB", "No room to copy a %d-byte plugin request", server->clientContentLength());
    sendLowMemory(server);
    return false;
  }
  const DeserializationError error = JsonText::parse(req, text);
  if (error == DeserializationError::NoMemory) {
    LOG_ERR("WEB", "No room to parse a %u-byte plugin request", static_cast<unsigned>(text.length()));
    sendLowMemory(server);
    return false;
  }
  if (error != DeserializationError::Ok) {
    server->send(400, "application/json", "{\"error\":\"invalid JSON\"}");
    return false;
  }
  return true;
}

}  // namespace

namespace {

// NetworkClient::write gives up after ten seconds without progress and returns a short count, but
// WebServer ignores it and goes on to the next chunk, so a client that stops reading a chunked reply
// held the server, and the whole device with it, for ten seconds a chunk. Closing the client makes
// the later writes fail at once. Ported from crosspoint-reader (#4285 by Arthur Tazhitdinov).
class CrossPointHttpServer final : public WebServer {
 public:
  explicit CrossPointHttpServer(const uint16_t port) : WebServer(port) {}

 protected:
  size_t _currentClientWrite(const char* b, const size_t l) override {
    return closeIfStalled(l, WebServer::_currentClientWrite(b, l));
  }
  size_t _currentClientWrite_P(PGM_P b, const size_t l) override {
    return closeIfStalled(l, WebServer::_currentClientWrite_P(b, l));
  }

 private:
  size_t closeIfStalled(const size_t wanted, const size_t sent) {
    if (sent < wanted && _currentClient.connected()) {
      LOG_ERR("WEB", "Client stalled after %u of %u bytes, closing it", static_cast<unsigned>(sent),
              static_cast<unsigned>(wanted));
      _currentClient.stop();
    }
    return sent;
  }
};

}  // namespace

CrossPointWebServer::CrossPointWebServer() {}

CrossPointWebServer::~CrossPointWebServer() { stop(); }

void CrossPointWebServer::begin() {
  if (running) {
    LOG_DBG("WEB", "Web server already running");
    return;
  }

  // Check if we have a valid network connection (either STA connected or AP mode)
  const wifi_mode_t wifiMode = WiFi.getMode();
  const bool isStaConnected = (wifiMode & WIFI_MODE_STA) && (WiFi.status() == WL_CONNECTED);
  const bool isInApMode = (wifiMode & WIFI_MODE_AP) && (WiFi.softAPgetStationNum() >= 0);  // AP is running

  if (!isStaConnected && !isInApMode) {
    LOG_DBG("WEB", "Cannot start webserver - no valid network (mode=%d, status=%d)", wifiMode, WiFi.status());
    return;
  }

  // Store AP mode flag for later use (e.g., in handleStatus)
  apMode = isInApMode;
  WebAssets::forget();
  resetWsUploadState();

  LOG_DBG("WEB", "[MEM] Free heap before begin: %d bytes", ESP.getFreeHeap());
  LOG_DBG("WEB", "Network mode: %s", apMode ? "AP" : "STA");

  LOG_DBG("WEB", "Creating web server on port %d...", port);
  // Nothrow: the build is -fno-exceptions, so a bare `new` would abort() on a
  // fragmented heap instead of letting the check below report the failure.
  server = makeUniqueNoThrow<CrossPointHttpServer>(port);
  if (!server) {
    LOG_ERR("WEB", "Failed to create WebServer!");
    return;
  }

  // Disable WiFi sleep to improve responsiveness and prevent 'unreachable' errors.
  // This is critical for reliable web server operation on ESP32.
  WiFi.setSleep(false);

  // Note: WebServer class doesn't have setNoDelay() in the standard ESP32 library.
  // We rely on disabling WiFi sleep for responsiveness.

  LOG_DBG("WEB", "[MEM] Free heap after WebServer allocation: %d bytes", ESP.getFreeHeap());

  // Sends the OS's captive-portal checks to the home page, so joining the hotspot opens it (see
  // https://en.wikipedia.org/wiki/Captive_portal#Detection). Middleware because WebDAV claims every
  // GET, so an unmatched check never reaches onNotFound. Checks are GET or HEAD; another method's body
  // is already handled by now. Ported from crosspoint-reader (#4211 by Arthur Tazhitdinov).
  if (apMode) {
    server->addMiddleware([](WebServer& s, Middleware::Callback next) {
      const bool check = s.method() == HTTP_GET || s.method() == HTTP_HEAD;
      if (!check || !UrlUtils::isForeignHost(s.header("Host").c_str())) return next();
      s.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
      s.send(302, "text/plain", "");
      return true;
    });
  }

  // Setup routes
  LOG_DBG("WEB", "Setting up routes...");
  // Ownership passes to the WebServer, which deletes the handler when stopped.
  const auto addMultipartRoute = [this](const char* path, MultipartRoute::Action finished,
                                        MultipartRoute::Action part) {
    if (auto route = makeUniqueNoThrow<MultipartRoute>(path, std::move(finished), std::move(part))) {
      server->addHandler(route.release());
    } else {
      LOG_ERR("WEB", "OOM: route %s not available", path);
    }
  };
  server->on("/", HTTP_GET, [this] { handleWelcomePage(); });
  // The pages come from the SD card (WebAssets.h); this one, in flash, installs them.
  server->on("/setup", HTTP_GET, [this] { handleWebSetupPage(); });
  server->on("/api/web/status", HTTP_GET, [this] { handleWebStatus(); });
  server->on("/api/web/install", HTTP_POST, [this] { handleWebInstall(); });
  server->on("/systeminfo", HTTP_GET, [this] { handleSystemInfoPage(); });
  server->on("/diagnostics", HTTP_GET, [this] { handleDiagnosticsPage(); });
  server->on("/files", HTTP_GET, [this] { handleRoot(); });
  // The bundle's scripts by name (/js/jszip.min.js, /js/metadata-editor.js, ...), so a new one
  // needs no route of its own.
  server->on(UriBraces("/js/{}"), HTTP_GET, [this] { handleBundledScript(); });

  server->on("/api/status", HTTP_GET, [this] { handleStatus(); });
  server->on("/api/status/fast", HTTP_GET, [this] { handleStatusFast(); });
  server->on("/api/diagnostics/boot", HTTP_GET, [this] { handleBootDiagnostics(); });
  server->on("/api/files", HTTP_GET, [this] { handleFileListData(); });
  server->on("/download", HTTP_GET, [this] { handleDownload(); });

  // Upload endpoint with special handling for multipart form data
  addMultipartRoute("/upload", [this] { handleUploadPost(upload); }, [this] { handleUpload(upload); });

  // Create folder endpoint
  server->on("/mkdir", HTTP_POST, [this] { handleCreateFolder(); });

  // Rename file endpoint
  server->on("/rename", HTTP_POST, [this] { handleRename(); });

  // Move file endpoint
  server->on("/move", HTTP_POST, [this] { handleMove(); });

  // Delete file/folder endpoint
  server->on("/delete", HTTP_POST, [this] { handleDelete(); });

  // Settings endpoints
  server->on("/settings", HTTP_GET, [this] { handleSettingsPage(); });
  server->on("/api/settings", HTTP_GET, [this] { handleGetSettings(); });
  server->on("/api/settings", HTTP_POST, [this] { handlePostSettings(); });

  // Font management endpoints
  server->on("/stats", HTTP_GET, [this] { handleStatsPage(); });
  server->on("/home-screen", HTTP_GET, [this] { handleHomeScreenPage(); });
  server->on("/api/home-layout", HTTP_GET, [this] { handleGetHomeLayout(); });
  server->on("/api/home-layout", HTTP_POST, [this] { handlePostHomeLayout(); });
  server->on("/api/stats", HTTP_GET, [this] { handleStatsApi(); });
  server->on("/api/stats/export", HTTP_GET, [this] { handleStatsExport(); });
  server->on("/api/stats/remove", HTTP_POST, [this] { handleStatsRemove(); });

  server->on("/fonts", HTTP_GET, [this] { handleFontsPage(); });
  server->on("/api/fonts", HTTP_GET, [this] { handleFontList(); });
  server->on("/api/fonts/manifest", HTTP_GET, [this] { handleFontManifest(); });
  server->on("/api/fonts/download", HTTP_POST, [this] { handleFontDownload(); });
  addMultipartRoute("/api/fonts/upload", [this] { handleFontUpload(); }, [this] { handleFontUploadData(); });
  server->on("/api/fonts/delete", HTTP_POST, [this] { handleFontDelete(); });

  // Singular, so it cannot be mistaken for the /dictionaries folder on the card.
  server->on("/dictionary", HTTP_GET, [this] { handleDictionaryPage(); });

  // OPDS server endpoints
  server->on("/api/opds", HTTP_GET, [this] { handleGetOpdsServers(); });
  server->on("/api/opds", HTTP_POST, [this] { handlePostOpdsServer(); });
  server->on("/api/opds/delete", HTTP_POST, [this] { handleDeleteOpdsServer(); });

  // Wi-Fi credential endpoints
  // Web-UI plugins (SD card)
  server->on("/api/plugins", HTTP_GET, [this] { handlePluginList(); });
  server->on("/plugin", HTTP_GET, [this] { handlePluginFile(); });
  server->on("/api/relay", HTTP_GET, [this] { handleRelay(); });
  server->on("/api/relay", HTTP_POST, [this] { handleRelayPost(); });
  server->on("/api/plugins/hosts", HTTP_GET, [this] { handlePluginHostsList(); });
  server->on("/api/plugins/hosts", HTTP_POST, [this] { handlePluginHostsSet(); });
  server->on("/api/fetch", HTTP_POST, [this] { handleFetchToSd(); });
  server->on("/api/book-key", HTTP_POST, [this] { handleBookKey(); });
  server->on("/api/crypto", HTTP_POST, [this] { handleCrypto(); });
  addMultipartRoute("/api/plugin-fs", [this] { handlePluginFs(); }, [this] { handlePluginFsData(); });
  server->on("/plugins", HTTP_GET, [this] { handlePluginsPage(); });
  server->on("/api/book/opf", HTTP_GET, [this] { handleBookOpf(); });
  addMultipartRoute("/api/book/replace", [this] { handleBookReplace(); }, [this] { handleBookReplaceData(); });
  server->on("/api/plugins/begin", HTTP_POST, [this] { handlePluginInstallBegin(); });
  addMultipartRoute(
      "/api/plugins/file", [this] { handlePluginInstallFile(); }, [this] { handlePluginInstallFileData(); });
  server->on("/api/plugins/commit", HTTP_POST, [this] { handlePluginInstallCommit(); });
  server->on("/api/plugins/remove", HTTP_POST, [this] { handlePluginRemove(); });
  server->on("/api/plugins/enable", HTTP_POST, [this] { handlePluginEnable(); });

  server->on("/api/wifi", HTTP_GET, [this] { handleGetWifiNetworks(); });
  server->on("/api/wifi", HTTP_POST, [this] { handlePostWifiNetwork(); });
  server->on("/api/wifi/delete", HTTP_POST, [this] { handleDeleteWifiNetwork(); });

  server->onNotFound([this] { handleNotFound(); });
  LOG_DBG("WEB", "[MEM] Free heap after route setup: %d bytes", ESP.getFreeHeap());

  // Collect the WebDAV headers (Transfer-Encoding tells a chunked PUT), If-None-Match for the bundle's ETags
  // (WebAssets::serve()), Referer
  // for the upload log, Host for the captive-portal check and Content-Type for the JSON plugin
  // endpoints (requireJsonBody()), then register the handler.
  // collectHeaders() replaces the list, so it is called once.
  const char* collectedHeaders[] = {"Depth",      "Destination",  "Overwrite",        "If",
                                    "Lock-Token", "Timeout",      "If-None-Match",    "Referer",
                                    "Host",       "Content-Type", "Transfer-Encoding"};
  server->collectHeaders(collectedHeaders, sizeof(collectedHeaders) / sizeof(collectedHeaders[0]));
  // Ownership passes to the WebServer, which deletes the handler when stopped.
  // On OOM the HTTP server still comes up; only WebDAV is unavailable.
  if (auto davHandler = makeUniqueNoThrow<WebDAVHandler>()) {
    server->addHandler(davHandler.release());
    LOG_DBG("WEB", "WebDAV handler initialized");
  } else {
    LOG_ERR("WEB", "OOM: WebDAV handler — WebDAV disabled");
  }

  server->begin();

  // Start WebSocket server for fast binary uploads. On OOM the rest of the
  // server stays up; uploads fall back to the plain HTTP path. Every other
  // wsServer use is already null-guarded.
  LOG_DBG("WEB", "Starting WebSocket server on port %d...", wsPort);
  wsServer = makeUniqueNoThrow<WebSocketsServer>(wsPort);
  if (wsServer) {
    wsInstance = const_cast<CrossPointWebServer*>(this);
    wsServer->begin();
    wsServer->onEvent(wsEventCallback);
    LOG_DBG("WEB", "WebSocket server started");
  } else {
    LOG_ERR("WEB", "OOM: WebSocket server — binary uploads disabled");
  }

  udpActive = udp.begin(LOCAL_UDP_PORT);
  LOG_DBG("WEB", "Discovery UDP %s on port %d", udpActive ? "enabled" : "failed", LOCAL_UDP_PORT);

  running = true;

  LOG_DBG("WEB", "Web server started on port %d", port);
  // Show the correct IP based on network mode
  const String ipAddr = apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  LOG_DBG("WEB", "Access at http://%s/", ipAddr.c_str());
  LOG_DBG("WEB", "WebSocket at ws://%s:%d/", ipAddr.c_str(), wsPort);
  LOG_DBG("WEB", "[MEM] Free heap after server.begin(): %d bytes", ESP.getFreeHeap());
}

// Ported from crosspoint-reader PR #3732 ("fix: let Back leave File Transfer during a slow HTTP
// upload", Tuan Q. Nguyen / @martinqnguyen). The hook, the per-chunk drop and the END guard below
// are theirs; what the activity checks inside the hook differs (see startWebServer()).
bool CrossPointWebServer::dropUploadIfCancelled() const {
  if (!uploadCancelCheck || !uploadCancelCheck()) return false;
  // Closing the socket makes WebServer's next body read fail. It then raises UPLOAD_FILE_ABORTED,
  // whose handler deletes the partial file, and handleClient() returns with the client released.
  LOG_DBG("WEB", "[UPLOAD] Cancelled on the device, dropping the client");
  server->client().stop();
  return true;
}

void CrossPointWebServer::abortWsUpload(const char* tag) {
  wsUploadFile.close();
  String filePath = wsUploadPath;
  if (!filePath.endsWith("/")) filePath += "/";
  filePath += wsUploadFileName;
  filePath += UPLOAD_PART_SUFFIX;  // the upload; the file it would replace stays
  if (Storage.remove(filePath.c_str())) {
    LOG_DBG(tag, "Deleted incomplete upload: %s", filePath.c_str());
  } else {
    LOG_DBG(tag, "Failed to delete incomplete upload: %s", filePath.c_str());
  }
  wsUploadInProgress = false;
  wsUploadClientNum = 255;
  wsLastProgressSent = 0;
}

void CrossPointWebServer::stop() {
  if (!running || !server) {
    LOG_DBG("WEB", "stop() called but already stopped (running=%d, server=%p)", running, server.get());
    return;
  }

  LOG_DBG("WEB", "STOP INITIATED - setting running=false first");
  running = false;  // Set this FIRST to prevent handleClient from using server

  LOG_DBG("WEB", "[MEM] Free heap before stop: %d bytes", ESP.getFreeHeap());

  // Close any in-progress WebSocket upload and remove partial file
  if (wsUploadInProgress && wsUploadFile) {
    abortWsUpload("WEB");
  }

  // Stop WebSocket server
  if (wsServer) {
    LOG_DBG("WEB", "Stopping WebSocket server...");
    wsServer->close();
    wsServer.reset();
    wsInstance = nullptr;
    LOG_DBG("WEB", "WebSocket server stopped");
  }

  if (udpActive) {
    udp.stop();
    udpActive = false;
  }

  // Brief delay to allow any in-flight handleClient() calls to complete
  delay(20);

  server->stop();
  LOG_DBG("WEB", "[MEM] Free heap after server->stop(): %d bytes", ESP.getFreeHeap());

  // Brief delay before deletion
  delay(10);

  server.reset();
  LOG_DBG("WEB", "Web server stopped and deleted");
  LOG_DBG("WEB", "[MEM] Free heap after delete server: %d bytes", ESP.getFreeHeap());

  // The HTTP upload state is a member and goes with this server; the WebSocket one is file-scope.
  resetWsUploadState();
  LOG_DBG("WEB", "[MEM] Free heap final: %d bytes", ESP.getFreeHeap());
}

void CrossPointWebServer::handleClient() {
  static unsigned long lastDebugPrint = 0;
  static unsigned long lastSlowPoll = 0;

  // Check running flag FIRST before accessing server
  if (!running) {
    return;
  }

  // Double-check server pointer is valid
  if (!server) {
    LOG_DBG("WEB", "WARNING: handleClient called with null server!");
    return;
  }

  // Print debug every 10 seconds to confirm handleClient is being called
  if (millis() - lastDebugPrint > 10000) {
    LOG_DBG("WEB", "handleClient active, server running on port %d", port);
    lastDebugPrint = millis();
  }

  server->handleClient();

  // WebSocket loop and UDP discovery are polled once per ~10ms, not on every
  // handleClient() call. The activity loop calls handleClient() up to 500 times
  // per outer iteration; calling wsServer->loop() every time causes excessive
  // heap churn from String allocations in the WebSocket library.
  const unsigned long now = millis();
  if (now - lastSlowPoll < 10) {
    return;
  }
  lastSlowPoll = now;

  if (wsServer) {
    wsServer->loop();
  }

  // Respond to discovery broadcasts
  if (udpActive) {
    int packetSize = udp.parsePacket();
    if (packetSize > 0) {
      char buffer[16];
      int len = udp.read(buffer, sizeof(buffer) - 1);
      if (len > 0) {
        buffer[len] = '\0';
        if (strcmp(buffer, "hello") == 0) {
          String hostname = WiFi.getHostname();
          if (hostname.isEmpty()) {
            hostname = "crosspoint";
          }
          String message = "crosspoint (on " + hostname + ");" + String(wsPort);
          udp.beginPacket(udp.remoteIP(), udp.remotePort());
          udp.write(reinterpret_cast<const uint8_t*>(message.c_str()), message.length());
          udp.endPacket();
        }
      }
    }
  }
}

CrossPointWebServer::WsUploadStatus CrossPointWebServer::getWsUploadStatus() const {
  WsUploadStatus status;
  status.inProgress = wsUploadInProgress;
  status.received = wsUploadReceived;
  status.total = wsUploadSize;
  status.filename = wsUploadFileName.c_str();
  status.lastCompleteName = wsLastCompleteName.c_str();
  status.lastCompleteSize = wsLastCompleteSize;
  status.lastCompleteAt = wsLastCompleteAt;
  status.lastDeleteName = lastDeleteName.c_str();
  status.lastDeleteCount = lastDeleteCount;
  status.lastDeleteAt = lastDeleteAt;
  return status;
}

// The setup page is never cached: it answers at "/" only until the web interface
// is installed, and a cached copy would keep showing there afterwards.
static void sendSetupPage(WebServer* server) {
  server->sendHeader("Content-Encoding", "gzip");
  server->sendHeader("Cache-Control", "no-store");
  server->send_P(200, "text/html", WebSetupPageHtml, sizeof(WebSetupPageHtml));
}

// Serialize a JsonDocument to the wire with no String allocation.
// Uses measureJson to get exact payload size, then malloc+serializeJson+sendContent+free.
// WDT is reset before and after sendContent so the write can't outlast the watchdog.
// On malloc failure, sends a 500.
static void sendJson(WebServer* server, int code, const JsonDocument& doc) {
  const size_t payloadSize = JsonText::measure(doc);
  char* buf = static_cast<char*>(malloc(payloadSize + 1));
  if (!buf) {
    LOG_DBG("WEB", "sendJson: malloc(%zu) failed", payloadSize + 1);
    server->send(500, "application/json", "{\"error\":\"OOM\"}");
    return;
  }
  JsonText::write(doc, buf, payloadSize + 1);
  server->setContentLength(payloadSize);
  server->send(code, "application/json", "");
  HalSystem::feedWatchdog();
  server->sendContent(buf, payloadSize);
  free(buf);
  HalSystem::feedWatchdog();
}

// A page from the SD card bundle, or a redirect to the setup page while the
// bundle is not installed.
void CrossPointWebServer::serveBundlePage(const web_bundle::Index page) const {
  // Streaming claims a 4KB chunk buffer, same as /download.
  if (rejectIfLowMemory(server.get(), MIN_HEAP_FOR_HTML)) return;
  const int32_t t0 = millis();
  if (!WebAssets::serve(*server, page)) {
    server->sendHeader("Location", "/setup");
    server->send(302, "text/plain", "");
    return;
  }
  LOG_DBG("WEB", "Served %s in %d ms", web_bundle::ENTRIES[page].file, static_cast<int>(millis() - t0));
}

void CrossPointWebServer::handleRoot() const {
  LOG_WEB_MEM("root_enter");
  serveBundlePage(web_bundle::FilesPageHtml);
  LOG_WEB_MEM("root_exit");
}

// "/" is the welcome page once the bundle is installed and the setup page until
// then. The setup page is never stored and the bundle's pages are revalidated
// (WebAssets::serve()), so a browser does not keep showing the one it saw last.
void CrossPointWebServer::handleWelcomePage() const {
  if (rejectIfLowMemory(server.get(), MIN_HEAP_FOR_HTML)) return;
  if (WebAssets::serve(*server, web_bundle::WelcomePageHtml)) return;
  sendSetupPage(server.get());
}

void CrossPointWebServer::handleWebSetupPage() const {
  if (rejectIfLowMemory(server.get(), MIN_HEAP_FOR_HTML)) return;
  sendSetupPage(server.get());
}

void CrossPointWebServer::handleWebStatus() const {
  if (rejectIfLowMemory(server.get())) return;
  JsonDocument doc;
  doc["state"] = WebAssets::stateName(WebAssets::state());
  doc["release"] = WebAssets::releaseTag();
  doc["repo"] = WebAssets::repository();
  doc["asset"] = WebAssets::assetName();
  doc["online"] = !apMode;
  doc["onCard"] = WebAssets::bundleOnCard();
  if (!apMode) doc["rssi"] = WiFi.RSSI();
  // An upload that broke off: the setup page's browser saw only the connection go.
  if (const UploadState::Failure& f = upload.failure; f.set) {
    JsonObject last = doc["lastUpload"].to<JsonObject>();
    last["name"] = f.name;
    last["received"] = f.received;
    last["expected"] = f.expected;
    last["ms"] = f.ms;
    last["idleMs"] = f.idleMs;
    last["reason"] = f.reason;
    if (!apMode) last["rssi"] = f.rssi;
  }
  sendJson(server.get(), 200, doc);
}

// POST /api/web/install?source=release|card
void CrossPointWebServer::handleWebInstall() const {
  if (rejectIfLowMemory(server.get())) return;
  const String source = server->arg("source");
  WebAssets::InstallError err;
  if (source == "card") {
    err = WebAssets::installFromCard();
  } else if (source == "release") {
    if (apMode) {
      server->send(409, "application/json", "{\"ok\":false,\"error\":\"no internet connection in hotspot mode\"}");
      return;
    }
    err = WebAssets::installFromRelease();
  } else {
    server->send(400, "application/json", "{\"ok\":false,\"error\":\"unknown source\"}");
    return;
  }

  JsonDocument doc;
  doc["ok"] = (err == WebAssets::InstallError::None);
  if (err != WebAssets::InstallError::None) doc["error"] = WebAssets::errorText(err);
  sendJson(server.get(), err == WebAssets::InstallError::None ? 200 : 500, doc);
}

void CrossPointWebServer::handleSystemInfoPage() const { serveBundlePage(web_bundle::HomePageHtml); }

void CrossPointWebServer::handleDiagnosticsPage() const { serveBundlePage(web_bundle::DiagnosticsPageHtml); }

void CrossPointWebServer::handleStatsPage() const { serveBundlePage(web_bundle::StatsPageHtml); }

void CrossPointWebServer::handleStatsApi() const {
  if (rejectIfLowMemory(server.get())) return;
  LOG_WEB_MEM("stats_api_enter");
  // The figures the on-device screens show, with streaks and todayDayIndex pre-computed so the
  // browser doesn't have to recreate the day-index math; the day arrays go across untouched so it
  // can render the sparkline.
  //
  // Generated from the history file one book at a time, never loaded whole: the meta and one slot,
  // whatever the history holds.
  bool empty = false;
  {
    ReadingStatsStore::Summary summary;
    if (READING_STATS.querySummary(summary) != ReadingStatsStore::ReadResult::Ok) {
      server->send(500, "application/json", "{\"error\":\"Reading stats could not be read\"}");
      return;
    }
    empty = summary.bookCount == 0 && summary.totalSeconds == 0;
  }  // its day buckets go before the payload's own are read
  if (empty) {
    server->send(200, "application/json", "{\"totalSeconds\":0,\"books\":[]}");  // no history yet
    return;
  }
  ChunkedResponse response(server.get());
  ChunkedPrint out(response);
  // The 200 goes out only once the history is open and its buffers are allocated, so a failure
  // still reaches the browser as one.
  const auto result = READING_STATS.writeDashboard(out, currentLocalDayIndex(), [this] {
    server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    server->send(200, "application/json", "");
  });
  if (result != ReadingStatsStore::ReadResult::Ok) {
    server->send(500, "application/json", "{\"error\":\"Reading stats could not be read\"}");
    return;
  }
  response.finish();
  LOG_WEB_MEM("stats_api_exit");
}

void CrossPointWebServer::handleHomeScreenPage() const { serveBundlePage(web_bundle::HomeScreenPageHtml); }

// What the Home Screen page needs to edit and preview Lyra Tiles' layout: the file as it is on the
// card, the place Home lays out in on this panel as it is held now, and the destinations a shortcut
// can open now. The page lays the rows out itself (js/home-layout.js, the same rules as
// HomeTilesLayout::place); the device answers this while it shows the transfer screen, not Home.
void CrossPointWebServer::handleGetHomeLayout() const {
  JsonDocument doc;
  std::string file;
  if (Storage.readFileToString("WEB", HomeLayoutFile::kPath, HomeLayoutFile::kMaxBytes, file)) doc["file"] = file;

  // Lyra Tiles' own metrics, whatever theme is in use: the layout is that theme's.
  ThemeMetrics metrics = LyraTilesMetrics::values;
  UiFontLadder::applyTo(metrics, UITheme::fontGrowth());
  const Rect content = UITheme::getContentRect(renderer, metrics, /*hasBottomHints=*/true, /*hasSideHints=*/false);
  JsonObject screen = doc["screen"].to<JsonObject>();
  screen["w"] = renderer.getScreenWidth();
  screen["h"] = renderer.getScreenHeight();
  JsonArray box = doc["content"].to<JsonArray>();
  box.add(content.x);
  box.add(content.y);
  box.add(content.width);
  box.add(content.height);
  doc["top"] = content.y + metrics.homeTopPadding;
  doc["compact"] = PanelMetrics::COMPACT;

  // A shortcut to a destination with nothing behind it is left out on Home, its neighbour taking the row.
  const uint32_t available = availableDestinations(HomeMenuAvailability{.hasBookmarks = GLOBAL_BOOKMARKS.hasAny()});
  JsonArray destinations = doc["available"].to<JsonArray>();
  for (uint8_t d = 0; d < HomeTilesLayout::destination::Count; ++d) {
    if ((available & (1u << d)) != 0) destinations.add(HomeLayoutFile::destinationName(d));
  }
  sendJson(server.get(), 200, doc);
}

// Saves the page's layout as /.crosspoint/home.json, whole or not at all, once the device's own parser
// takes it. The page then switches Layout to Custom through POST /api/settings.
void CrossPointWebServer::handlePostHomeLayout() const {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }
  const String& body = server->arg("plain");
  if (body.length() > HomeLayoutFile::kMaxBytes) {
    server->send(400, "text/plain", "Layout too large");
    return;
  }
  if (!HomeLayoutFile::parse(std::string(body.c_str(), body.length())).ok) {
    server->send(400, "text/plain", "Not a layout this reader can show");
    return;
  }
  const std::string temp = std::string(HomeLayoutFile::kPath) + ".tmp";
  if (!Storage.writeFile(temp.c_str(), body) || !FileReplace::replaceOwn(temp.c_str(), HomeLayoutFile::kPath)) {
    LOG_ERR("WEB", "Home layout not saved");
    server->send(500, "text/plain", "The layout file could not be written");
    return;
  }
  LOG_INF("WEB", "Home layout saved (%u bytes)", static_cast<unsigned>(body.length()));
  server->send(200, "text/plain", "Saved");
}

// Body: {"docId": "..."}. Same removal as the device's per-book stats screen: the book's entry goes
// and its time comes back out of the totals: the store frees its directory entry and rewrites the
// global figures, copy-on-write.
void CrossPointWebServer::handleStatsRemove() const {
  if (rejectIfLowMemory(server.get())) return;
  JsonDocument req;
  if (JsonText::parse(req, server->arg("plain")) || !req["docId"].is<const char*>()) {
    server->send(400, "application/json", "{\"error\":\"Invalid request\"}");
    return;
  }
  const std::string docId = req["docId"].as<const char*>();

  switch (READING_STATS.removeBook(docId)) {
    case ReadingStatsStore::WriteResult::Done:
      LOG_DBG("WEB", "Removed from reading stats: %s", docId.c_str());
      server->send(200, "application/json", "{\"ok\":true}");
      return;
    case ReadingStatsStore::WriteResult::NotFound:
      server->send(404, "application/json", "{\"error\":\"Book not found\"}");
      return;
    case ReadingStatsStore::WriteResult::NoMemory:
    case ReadingStatsStore::WriteResult::Failed:
      server->send(500, "application/json", "{\"error\":\"Could not update the reading stats\"}");
      return;
  }
}

void CrossPointWebServer::handleStatsExport() const {
  if (rejectIfLowMemory(server.get())) return;
  // The reading-stats.json format older firmware reads, generated from the history file: the
  // backup, and the way back after a downgrade.
  bool empty = false;
  {
    ReadingStatsStore::Summary summary;
    if (READING_STATS.querySummary(summary) != ReadingStatsStore::ReadResult::Ok) {
      server->send(500, "application/json", "{}");
      return;
    }
    empty = summary.bookCount == 0 && summary.totalSeconds == 0;
  }
  if (empty) {
    server->send(404, "application/json", "{}");
    return;
  }
  ChunkedResponse response(server.get());
  ChunkedPrint out(response);
  // As for the dashboard: the headers only once nothing can fail, or the browser would save a
  // truncated backup as if it were whole.
  const auto result = READING_STATS.writeExport(out, [this] {
    server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    server->sendHeader("Content-Disposition", "attachment; filename=\"reading-stats.json\"");
    server->send(200, "application/json", "");
  });
  if (result != ReadingStatsStore::ReadResult::Ok) {
    server->send(500, "application/json", "{}");
    return;
  }
  response.finish();
}

void CrossPointWebServer::handleBundledScript() const {
  if (rejectIfLowMemory(server.get(), MIN_HEAP_FOR_HTML)) return;
  // A script, so no redirect to a page: each page copes without one (the File Manager says, for
  // instance, that Details is not available).
  if (!WebAssets::serveScript(*server, server->pathArg(0).c_str())) server->send(404, "text/plain", "Not installed");
}

void CrossPointWebServer::handleNotFound() const {
  String message = "404 Not Found\n\n";
  message += "URI: " + server->uri() + "\n";
  server->send(404, "text/plain", message);
}

void CrossPointWebServer::handleStatus() const {
  // SD stats require a freeClusterCount() scan of the whole FAT, which can
  // block the (single-threaded) server for tens of seconds on a large card.
  // Only collect them when explicitly asked (?phase=full): third-party
  // clients like the Calibre plugin poll plain /api/status with short
  // timeouts right before listing files, and a stalled server makes those
  // listings time out (books on device never show up in Calibre).
  const bool fullSd = server->hasArg("phase") && server->arg("phase").equalsIgnoreCase("full");
  if (rejectIfLowMemory(server.get())) return;
  LOG_WEB_MEM("status_enter");
  LOG_DBG("SYSINFO", "handleStatus request received (fullSd=%d)", fullSd);
  int32_t t0 = millis();
  SystemStatus status = SystemStatus::collectFast();
  int32_t t1 = millis();
  LOG_WEB_MEM("status_after_collectFast");
  LOG_DBG("SYSINFO", "Collected fast status in %d ms (fullSd=%d)", t1 - t0, fullSd);
  if (fullSd) {
    LOG_DBG("SYSINFO", "handleStatus will collect SD stats");
    SystemStatus::fillSdStatus(status);
    LOG_WEB_MEM("status_after_fillSd");
  }

  JsonDocument doc;
  doc["version"] = status.version;
  doc["deviceType"] = status.deviceType;
  // Upstream-compatible alias used by the Calibre plugin's model detection.
  doc["device"] = status.deviceType;
  doc["displayWidth"] = status.displayWidth;
  doc["displayHeight"] = status.displayHeight;
  doc["chipVersion"] = status.chipVersion;
  doc["cpuMHz"] = status.cpuFreqMHz;
  doc["ip"] = status.ip;
  doc["mode"] = status.wifiMode;
  doc["rssi"] = status.rssi;
  doc["macAddress"] = status.macAddress;
  doc["freeHeap"] = status.freeHeapBytes;
  doc["minFreeHeap"] = status.minFreeHeapBytes;
  doc["maxAllocHeap"] = status.maxAllocHeapBytes;
  doc["flashTotal"] = status.flashBytes;
  doc["appPartitionSize"] = status.flashAppPartitionSize;
  doc["batteryPercent"] = status.batteryPercent;
  doc["charging"] = status.charging;
  doc["uptime"] = status.uptimeSeconds;
  doc["sdReady"] = fullSd;
  doc["sdTotal"] = status.sdTotalBytes;
  doc["sdUsed"] = status.sdUsedBytes;
  doc["sdFree"] = status.sdFreeBytes;
  // ?plugin=<name>: a device ID for that plugin, SHA-256(device secret || name), stable across card
  // swaps, different per plugin, not reversible to any hardware ID. Adobe's plugin activates with
  // it. As crosspoint-reader PR #3824 (Justin Mitchell) answers it.
  String plugin = server->arg("plugin");
  plugin.toLowerCase();  // FAT folder names ignore case
  uint8_t secret[32];
  if (!plugin.isEmpty() && plugin.length() <= 64 && deviceSecret(secret)) {
    uint8_t input[sizeof(secret) + 64];
    memcpy(input, secret, sizeof(secret));
    memcpy(input + sizeof(secret), plugin.c_str(), plugin.length());
    uint8_t hash[32];
    if (wc_Sha256Hash(input, sizeof(secret) + plugin.length(), hash) == 0) {
      char hex[2 * sizeof(hash) + 1];
      for (size_t i = 0; i < sizeof(hash); i++) snprintf(hex + 2 * i, 3, "%02x", hash[i]);
      doc["deviceId"] = hex;
    }
    memset(secret, 0, sizeof(secret));
    memset(input, 0, sizeof(input));
  }

  LOG_WEB_MEM("status_exit");
  sendJson(server.get(), 200, doc);
}

void CrossPointWebServer::handleStatusFast() const {
  if (rejectIfLowMemory(server.get())) return;
  LOG_DBG("SYSINFO", "handleStatusFast request received");
  int32_t t0 = millis();
  SystemStatus status = SystemStatus::collectFast();
  int32_t t1 = millis();
  LOG_DBG("SYSINFO", "Collected fast-only status in %d ms", t1 - t0);

  JsonDocument doc;
  doc["version"] = status.version;
  doc["deviceType"] = status.deviceType;
  // Upstream-compatible alias used by the Calibre plugin's model detection.
  doc["device"] = status.deviceType;
  doc["displayWidth"] = status.displayWidth;
  doc["displayHeight"] = status.displayHeight;
  doc["chipVersion"] = status.chipVersion;
  doc["cpuMHz"] = status.cpuFreqMHz;
  doc["ip"] = status.ip;
  doc["mode"] = status.wifiMode;
  doc["rssi"] = status.rssi;
  doc["macAddress"] = status.macAddress;
  doc["freeHeap"] = status.freeHeapBytes;
  doc["minFreeHeap"] = status.minFreeHeapBytes;
  doc["maxAllocHeap"] = status.maxAllocHeapBytes;
  doc["flashTotal"] = status.flashBytes;
  doc["appPartitionSize"] = status.flashAppPartitionSize;
  doc["batteryPercent"] = status.batteryPercent;
  doc["charging"] = status.charging;
  doc["uptime"] = status.uptimeSeconds;
  doc["sdReady"] = false;
  // Still include SD stats in response, but client should ignore them when sdReady=false
  doc["sdTotal"] = status.sdTotalBytes;
  doc["sdUsed"] = status.sdUsedBytes;
  doc["sdFree"] = status.sdFreeBytes;

  sendJson(server.get(), 200, doc);
}

namespace {

// The pieces of GET /api/diagnostics/boot. Same accessors and same untranslated tokens as
// Settings > System > Boot Diagnostics, so a report saved from the browser reads like a photo
// of that page and two reports stay comparable.
void fillBootHardware(JsonDocument& doc) {
  doc["board"] = BoardConfig::ACTIVE.name;
  doc["displayController"] = displayControllerName(BoardConfig::ACTIVE.displayController);
  const auto& probe = freeink::getXteinkDisplayProbeDiag();
  doc["promotedByProbe"] = probe.promoted;
  if (probe.valid) {
    char buf[48];
    formatPanelProbe(buf, sizeof(buf), probe.ver, probe.verBytesRead, probe.flg, probe.verdict, probe.mtpValid);
    doc["panelProbe"] = buf;
  } else {
    doc["panelProbe"] = nullptr;  // no probe ran: itself a finding
  }
}

void fillThisBoot(JsonDocument& doc, const BootDiag::Record* records, const uint8_t count) {
  doc["resetReason"] = BootDiag::resetReasonName(static_cast<uint8_t>(esp_reset_reason()));
  doc["wakeCause"] = BootDiag::wakeCauseName(static_cast<uint8_t>(esp_sleep_get_wakeup_cause()));
  // BootDiag::previousSessionEndedWithoutSleep() on the records already loaded: two boots in a
  // row mean the session between them never reached the sleep path. With fewer than two records
  // (no card, a fresh ring) nothing is known, and null says so instead of "slept".
  if (count >= 2) {
    doc["previousSessionSlept"] = !(records[0].kind == BootDiag::KindBoot && records[1].kind == BootDiag::KindBoot);
  } else {
    doc["previousSessionSlept"] = nullptr;
  }

  const auto& check = BootDiag::wakeCheck();
  const JsonObject gate = doc["wakeGate"].to<JsonObject>();
  gate["verdict"] = HalGPIO::wakeVerdictName(check.verdict);
  gate["heldMs"] = check.heldMs;
  gate["decidedAtMs"] = check.decidedAtMs;
  gate["requiredMs"] = check.requiredMs;

  doc["firstPaintMs"] = BootDiag::phaseMs(BootDiag::BootPhase::FirstPaint);
  // Absolute stamps of the phases this boot reached; the page turns them into the per-phase
  // costs the device shows. Unreached phases are left out there too.
  const JsonArray phases = doc["phases"].to<JsonArray>();
  BootDiag::BootPhase order[static_cast<uint8_t>(BootDiag::BootPhase::Count)];
  const uint8_t reached = BootDiag::phasesReached(order);
  for (uint8_t i = 0; i < reached; i++) {
    const JsonObject entry = phases.add<JsonObject>();
    entry["name"] = BootDiag::phaseName(order[i]);
    entry["ms"] = BootDiag::phaseMs(order[i]);
  }

  // The ring's count and the NVS lifetime count side by side, as on the device: a zero in the
  // first with a non-zero second means aborts were counted but lost on the way to the card.
  const BootDiag::AbortCounts counts = BootDiag::abortCounts();
  const JsonObject aborted = doc["abortedBoots"].to<JsonObject>();
  aborted["thisRun"] = BootDiag::abortsInCurrentRun(records, count);
  aborted["lifetime"] = counts.lifetime;
  aborted["undrained"] = counts.undrained;

  const auto& stats = powerManager.lightSleepStats();
  const JsonObject light = doc["lightSleep"].to<JsonObject>();
  light["sleptMs"] = stats.sleptMs;
  light["awakeMs"] = stats.awakeMs;
  light["attempts"] = stats.attempts;
  light["gpioWakes"] = stats.wakeGpio;
}

// One history line. The record's fields mean different things per kind (BootDiagRing.h), so
// each kind gets its own names rather than the raw slots.
void fillBootRecord(JsonDocument& doc, const BootDiag::Record& record) {
  doc["seq"] = record.seq;
  switch (record.kind) {
    case BootDiag::KindSleep:
      doc["kind"] = "sleep";
      doc["outcome"] = BootDiag::outcomeName(BootDiag::outcomeOf(record));
      doc["stage"] = BootDiag::stageName(static_cast<BootDiag::SleepStage>(record.code));
      doc["trigger"] = BootDiag::triggerName(static_cast<BootDiag::SleepTrigger>(record.reason));
      doc["latchKept"] = (record.flags & BootDiag::kFlagKeepClock) != 0;
      doc["fromReader"] = (record.flags & BootDiag::kFlagFromReader) != 0;
      doc["releaseWaitMs"] = record.msA;
      doc["releaseTimedOut"] = (record.flags & BootDiag::kFlagReleaseTimeout) != 0;
      doc["uptimeS"] = record.msB;
      return;
    case BootDiag::KindBoot:
      doc["kind"] = "boot";
      doc["resetReason"] = BootDiag::resetReasonName(record.reason);
      doc["wakeCause"] = BootDiag::wakeCauseName(record.flags);
      doc["gate"] = HalGPIO::wakeVerdictName(static_cast<HalGPIO::WakeVerdict>(record.code));
      doc["gateDecidedMs"] = record.msA;
      doc["gateHeldMs"] = record.msB;
      doc["sdMountMs"] = record.msC;
      return;
    case BootDiag::KindAborted:
      doc["kind"] = "aborted";
      doc["trigger"] = BootDiag::triggerName(static_cast<BootDiag::SleepTrigger>(record.reason));
      doc["gate"] = HalGPIO::wakeVerdictName(static_cast<HalGPIO::WakeVerdict>(record.code));
      doc["count"] = record.msA;
      doc["capped"] = record.msA >= BootDiag::kAbortCountCap;
      return;
    default:
      doc["kind"] = "unknown";
      return;
  }
}

}  // namespace

// GET /api/diagnostics/boot: this boot's start and the persisted sleep/boot history, for the
// Diagnostics page and the report it saves.
void CrossPointWebServer::handleBootDiagnostics() const {
  if (rejectIfLowMemory(server.get())) return;
  // The ring's 256 bytes go on the heap, not the stack: handleClient() runs on the loop task
  // beneath the whole activity call chain (see ChunkedResponse).
  const auto records = makeUniqueNoThrow<BootDiag::Record[]>(BootDiag::kCapacity);
  if (!records) {
    server->send(500, "application/json", "{\"error\":\"OOM\"}");
    return;
  }
  const uint8_t count = BootDiag::loadRecords(records.get(), BootDiag::kCapacity);

  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedResponse response(server.get());
  ChunkedPrint out(response);
  // One small document per section and per history line, cleared in between as the file
  // listing does, rather than one holding all sixteen records at once.
  JsonDocument doc;
  out.print("{\"hardware\":");
  fillBootHardware(doc);
  JsonText::write(doc, out);

  doc.clear();
  out.print(",\"thisBoot\":");
  fillThisBoot(doc, records.get(), count);
  JsonText::write(doc, out);

  out.print(",\"history\":[");
  for (uint8_t i = 0; i < count; i++) {
    doc.clear();
    fillBootRecord(doc, records[i]);
    if (i > 0) out.print(',');
    JsonText::write(doc, out);
  }
  out.print("]}");
  response.finish();
}

void CrossPointWebServer::scanFiles(const char* path, const FileVisitor visitor, void* context) const {
  FsFile root = Storage.open(path);
  if (!root) {
    LOG_DBG("WEB", "Failed to open directory: %s", path);
    return;
  }

  if (!root.isDirectory()) {
    LOG_DBG("WEB", "Not a directory: %s", path);
    root.close();
    return;
  }

  LOG_DBG("WEB", "Scanning files in: %s", path);

  auto name = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!name) {
    LOG_ERR("WEB", "OOM: name buffer for %s", path);
    root.close();
    return;
  }

  FsFile file = root.openNextFile();
  while (file) {
    file.getName(name.get(), FsHelpers::MAX_FILE_NAME_BYTES);
    auto fileName = String(name.get());

    // Dot items only when the user has asked for hidden files; the system folders never.
    // The same rules isProtectedWebPath() enforces, so nothing listed here is refused
    // when clicked, bar the credential stores and, while hidden files are off, what a
    // dot folder named by its path lists (handleFileListData).
    const std::string_view entryName(fileName.c_str(), fileName.length());
    const bool shouldHide =
        (!hiddenAllowed() && ProtectedPaths::isDotName(entryName)) || ProtectedPaths::isSystemName(entryName);

    if (!shouldHide) {
      FileInfo info;
      info.name = fileName;
      info.isDirectory = file.isDirectory();

      if (info.isDirectory) {
        info.size = 0;
        info.isEpub = false;
      } else {
        info.size = file.size();
        info.isEpub = isEpubFile(info.name);
      }

      visitor(info, context);
    }

    file.close();
    yield();                    // Yield to allow WiFi and other tasks to process during long scans
    HalSystem::feedWatchdog();  // Reset watchdog to prevent timeout on large directories
    file = root.openNextFile();
  }
  root.close();
}

bool CrossPointWebServer::isEpubFile(const String& filename) const { return FsHelpers::hasEpubExtension(filename); }

void CrossPointWebServer::handleFileListData() const {
  if (rejectIfLowMemory(server.get())) return;
  // Get current path from query string (default to root)
  String currentPath = "/";
  if (server->hasArg("path")) {
    // normalizeWebPath, not a bare startsWith("/"): the naive form leaves ".." in
    // the string, and "/books/../.private" would pass a check on its components
    // while the filesystem resolves it into the dot-folder the check exists to
    // protect. Ported from crosspoint-reader PR #3353 (Sylve / @s0lness).
    currentPath = normalizeWebPath(server->arg("path"));
  }
  LOG_DBG("WEB", "File list request for path: %s", currentPath.c_str());
  // A dot folder named by its path lists whatever the hidden-files setting says, as upstream's does: plugins written
  // for it look for their files that way (the Plugin Hub's protected-content lists its own folder and /.crosspoint
  // before anything else). Names only; the listing still leaves out dot entries and system folders, and reading what
  // it shows follows the usual rules. A system folder or an 8.3 alias spelling stays refused.
  if (isProtectedWebPath(currentPath, Target::Directory, /*allowHidden=*/true)) {
    server->send(403, "text/plain", "Cannot access protected items");
    return;
  }

  LOG_WEB_MEM("files_enter");
  HalSystem::feedWatchdog();
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  HalSystem::feedWatchdog();
  ChunkedJsonArray out(server.get());
  JsonDocument doc;

  struct FileListContext {
    ChunkedJsonArray* out;
    JsonDocument* doc;
  } context{&out, &doc};

  scanFiles(
      currentPath.c_str(),
      [](const FileInfo& info, void* rawContext) {
        auto& ctx = *static_cast<FileListContext*>(rawContext);
        HalSystem::feedWatchdog();
        ctx.doc->clear();
        (*ctx.doc)["name"] = info.name;
        (*ctx.doc)["size"] = info.size;
        (*ctx.doc)["isDirectory"] = info.isDirectory;
        (*ctx.doc)["isEpub"] = info.isEpub;
        // Straight into the reply: through a buffer, a name of ~150 CJK characters did not fit and
        // was left out of the list. Found by Arthur Tazhitdinov (crosspoint-reader #4285).
        JsonText::write(*ctx.doc, ctx.out->nextEntry());
      },
      &context);

  HalSystem::feedWatchdog();
  out.finish();
  LOG_WEB_MEM("files_exit");
  LOG_DBG("WEB", "Served file listing page for path: %s", currentPath.c_str());
}

void CrossPointWebServer::handleDownload() const {
  if (!server->hasArg("path")) {
    server->send(400, "text/plain", "Missing path");
    return;
  }

  // Resolved before the protection check below -- see handleFileListData.
  // crosspoint-reader PR #3353.
  String itemPath = normalizeWebPath(server->arg("path"));
  if (itemPath.isEmpty() || itemPath == "/") {
    server->send(400, "text/plain", "Invalid path");
    return;
  }
  // A plugin's own files are readable at their exact path even inside /.crosspoint: plugins written for upstream read
  // their token and settings this way. So are the files a plugin's device.json names as its own, wherever they are
  // (upstream allows any path but the credential stores). The folders stay out of every listing.
  if (isProtectedWebPath(itemPath, Target::Item, hiddenAllowed()) &&
      !PluginLocations::isInsidePluginFolder(itemPath.c_str()) &&
      (isProtectedPluginFile(itemPath) || !anyDeviceJsonNames(itemPath.c_str()))) {
    server->send(403, "text/plain", "Cannot access protected items");
    return;
  }

  if (!Storage.exists(itemPath.c_str())) {
    server->send(404, "text/plain", "Item not found");
    return;
  }

  // The card's bytes: a protected book's cache files leave enciphered, as they are on the card (HalStorage::openRaw).
  FsFile file = Storage.openRaw(itemPath.c_str());
  if (!file) {
    server->send(500, "text/plain", "Failed to open file");
    return;
  }
  if (file.isDirectory()) {
    file.close();
    server->send(400, "text/plain", "Path is a directory");
    return;
  }

  String contentType = "application/octet-stream";
  if (isEpubFile(itemPath)) {
    contentType = "application/epub+zip";
  }

  char nameBuf[128] = {0};
  String filename = "download";
  if (file.getName(nameBuf, sizeof(nameBuf))) {
    filename = nameBuf;
  }

  server->setContentLength(file.size());
  server->sendHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  server->send(200, contentType.c_str(), "");

  NetworkClient client = server->client();
  bool downloadOk = HttpFileStreamer::streamFileToClient(file, client);
  client.clear();

  if (!downloadOk) {
    LOG_DBG("WEB", "Download interrupted while streaming: %s", itemPath.c_str());
  }
}

// Diagnostic counters for upload performance analysis
static unsigned long uploadStartTime = 0;
static unsigned long totalWriteTime = 0;
static size_t writeCount = 0;

namespace {

// A number with one decimal for the upload logs, by value so that a LOG_DBG compiled out works nothing out.
struct TenthsText {
  char text[24];
};

[[maybe_unused]] TenthsText tenthsText(const uint64_t tenths) {
  TenthsText t;
  snprintf(t.text, sizeof(t.text), "%llu.%u", static_cast<unsigned long long>(tenths / 10),
           static_cast<unsigned>(tenths % 10));
  return t;
}

// KB/s, rounded to a tenth: bytes / 1024 per ms / 1000.
[[maybe_unused]] TenthsText kbPerSecond(const uint64_t bytes, const unsigned long ms) {
  const uint64_t divisor = 1024ULL * ms;
  return tenthsText(ms > 0 ? (bytes * 10000 + divisor / 2) / divisor : 0);
}

// `part` as a percentage of `whole`, rounded to a tenth.
[[maybe_unused]] TenthsText percentOf(const uint64_t part, const unsigned long whole) {
  return tenthsText(whole > 0 ? (part * 1000 + whole / 2) / whole : 0);
}

}  // namespace

static bool flushUploadBuffer(CrossPointWebServer::UploadState& state) {
  const size_t buffered = state.buffer.size();
  if (buffered > 0 && state.file) {
    HalSystem::feedWatchdog();  // Reset watchdog before potentially slow SD write
    const unsigned long writeStart = millis();
    const size_t written = state.file.write(state.buffer.data(), buffered);
    totalWriteTime += millis() - writeStart;
    writeCount++;
    HalSystem::feedWatchdog();  // Reset watchdog after SD write
    state.buffer.clear();

    if (written != buffered) {
      LOG_DBG("WEB", "[UPLOAD] Buffer flush failed: expected %d, wrote %d", buffered, written);
      return false;
    }
  }
  return true;
}

// Closes the upload's file and deletes it: the part that arrived, never the file it would replace.
// A write that failed part-way leaves a file cut short.
// Ported from CrossInk commit e092f81da ("fix: protect files and reduce unnecessary reader work",
// Julia Nguyen): there a failed write removes the partial file; the helper is ours.
static void discardUploadFile(CrossPointWebServer::UploadState& state) {
  state.file.close();
  String filePath = state.path;
  if (!filePath.endsWith("/")) filePath += "/";
  filePath += state.fileName;
  filePath += UPLOAD_PART_SUFFIX;
  Storage.remove(filePath.c_str());
}

void CrossPointWebServer::handleUpload(UploadState& state) const {
  static size_t lastLoggedSize = 0;
  static unsigned long lastLoggedAt = 0;

  // Reset watchdog at start of every upload callback - HTTP parsing can be slow
  HalSystem::feedWatchdog();

  // Safety check: ensure server is still valid
  if (!running || !server) {
    LOG_DBG("WEB", "[UPLOAD] ERROR: handleUpload called but server not running!");
    return;
  }

  const HTTPUpload& up = server->upload();

  if (up.status == UPLOAD_FILE_START) {
    // Reset watchdog - this is the critical 1% crash point
    HalSystem::feedWatchdog();
    tolerateUploadStalls(*server);

    state.fileName = up.filename;
    state.size = 0;
    state.success = false;
    state.error = "";
    state.lowMemory = false;
    state.expected = server->clientContentLength();
    state.cancelled = false;
    state.failure = {};
    uploadStartTime = millis();
    state.lastDataAt = uploadStartTime;
    lastLoggedSize = 0;
    lastLoggedAt = uploadStartTime;
    totalWriteTime = 0;
    writeCount = 0;

    // The client controls this name outright, and it is concatenated onto the
    // target directory below. Without this it can carry its own separators and
    // land the write anywhere on the card. crosspoint-reader PR #3353.
    if (!isSafePathComponent(state.fileName)) {
      state.error = "Invalid file name";
      LOG_DBG("WEB", "[UPLOAD] Rejected unsafe filename: %s", state.fileName.c_str());
      return;
    }

    // Get upload path from query parameter (defaults to root if not specified)
    // Note: We use query parameter instead of form data because multipart form
    // fields aren't available until after file upload completes
    if (server->hasArg("path")) {
      state.path = normalizeWebPath(server->arg("path"));
    } else {
      state.path = "/";
    }

    // The page it came from, without the scheme and host: "/setup", "/files?path=/".
    String from = server->header("Referer");
    const int scheme = from.indexOf("//");
    const int pathStart = scheme >= 0 ? from.indexOf('/', scheme + 2) : -1;
    if (pathStart >= 0) from = from.substring(pathStart);
    if (from.isEmpty()) from = "?";
    LOG_DBG("WEB", "[UPLOAD] START: %s (request %u bytes) to path: %s, from %s", state.fileName.c_str(),
            static_cast<unsigned>(state.expected), state.path.c_str(), from.c_str());
    if (apMode) {
      LOG_DBG("WEB", "[UPLOAD] Free heap: %d bytes, hotspot mode", ESP.getFreeHeap());
    } else {
      LOG_DBG("WEB", "[UPLOAD] Free heap: %d bytes, Wi-Fi %d dBm", ESP.getFreeHeap(), WiFi.RSSI());
    }

    // Create file path
    String filePath = state.path;
    if (!filePath.endsWith("/")) filePath += "/";
    filePath += state.fileName;

    // Before anything is written. The folder is judged as a folder and the target as an item, so
    // a dot-named file is refused even where hidden folders are allowed.
    if (isProtectedWebPath(state.path, Target::Directory, hiddenAllowed()) ||
        isProtectedWebPath(filePath, Target::Item, hiddenAllowed())) {
      state.error = "Cannot write to a protected location";
      LOG_DBG("WEB", "[UPLOAD] Rejected protected target: %s", filePath.c_str());
      return;
    }

    // The write buffer before the file: without it the upload is refused with nothing on the card.
    if (!state.buffer.take()) {
      state.error = "Not enough memory - try again";
      state.lowMemory = true;
      LOG_ERR("WEB", "OOM: no upload buffer for %s", filePath.c_str());
      return;
    }

    // Check if file already exists - SD operations can be slow. It stays until the upload has
    // all arrived (finishUploadPart()).
    HalSystem::feedWatchdog();
    if (Storage.exists(filePath.c_str())) {
      LOG_DBG("WEB", "[UPLOAD] Will replace existing file: %s", filePath.c_str());
    }

    // Open file for writing - this can be slow due to FAT cluster allocation
    HalSystem::feedWatchdog();
    const String partPath = filePath + UPLOAD_PART_SUFFIX;
    if (!Storage.openFileForWrite("WEB", partPath, state.file)) {
      state.error = "Failed to create file on SD card";
      LOG_DBG("WEB", "[UPLOAD] FAILED to create file: %s", partPath.c_str());
      return;
    }
    HalSystem::feedWatchdog();

    LOG_DBG("WEB", "[UPLOAD] File created successfully: %s", partPath.c_str());
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (dropUploadIfCancelled()) {
      state.cancelled = true;
      return;
    }
    state.lastDataAt = millis();
    if (state.file && state.error.isEmpty()) {
      // Buffer incoming data and flush when buffer is full
      // This reduces SD card write operations and improves throughput
      const uint8_t* data = up.buf;
      size_t remaining = up.currentSize;

      while (remaining > 0) {
        const size_t copied = state.buffer.fill(data, remaining);
        data += copied;
        remaining -= copied;

        // Flush buffer when full
        if (state.buffer.full()) {
          if (!flushUploadBuffer(state)) {
            state.error = "Failed to write to SD card - disk may be full";
            discardUploadFile(state);
            return;
          }
        }
      }

      state.size += up.currentSize;

      // Progress every 100 KB, and every 5 s on a link too slow for that
      if (state.size - lastLoggedSize >= 102400 || state.lastDataAt - lastLoggedAt >= 5000) {
        [[maybe_unused]] const unsigned long elapsed = state.lastDataAt - uploadStartTime;  // for the log
        LOG_DBG("WEB", "[UPLOAD] %d bytes (%s KB), %s KB/s, %d writes", state.size,
                tenthsText(byte_size::rounded(state.size, byte_size::KB, 10)).text,
                kbPerSecond(state.size, elapsed).text, writeCount);
        lastLoggedSize = state.size;
        lastLoggedAt = state.lastDataAt;
      }
    }
  } else if (up.status == UPLOAD_FILE_END) {
    // A cancel on the last chunk still reaches END: WebServer raises it on the closing boundary,
    // then raises ABORTED straight after because the client is gone. ABORTED deletes only a file
    // that is still open, so finishing it here would keep the file of an aborted upload.
    if (!server->client().connected()) return;
    if (state.file) {
      String filePath = state.path;
      if (!filePath.endsWith("/")) filePath += "/";
      filePath += state.fileName;

      // Flush any remaining buffered data
      if (!flushUploadBuffer(state)) {
        state.error = "Failed to write final data to SD card";
      }
      if (state.error.isEmpty() && !finishUploadPart(state.file, filePath)) {
        state.error = "Failed to write final data to SD card";
      }
      if (!state.error.isEmpty()) discardUploadFile(state);

      if (state.error.isEmpty()) {
        state.success = true;
        [[maybe_unused]] const unsigned long elapsed = millis() - uploadStartTime;  // for the logs
        LOG_DBG("WEB", "[UPLOAD] Complete: %s (%d bytes in %lu ms, avg %s KB/s)", state.fileName.c_str(), state.size,
                elapsed, kbPerSecond(state.size, elapsed).text);
        LOG_DBG("WEB", "[UPLOAD] Diagnostics: %d writes, total write time: %lu ms (%s%%)", writeCount, totalWriteTime,
                percentOf(totalWriteTime, elapsed).text);

        // Clear epub cache to prevent stale metadata issues when overwriting files
        clearBookCacheIfNeeded(filePath, BookCache::Keep::ReadingState);
      }
    }
    state.buffer.release();
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    state.buffer.release();  // Discard buffered data
    if (state.file) discardUploadFile(state);
    state.error = "Upload aborted";

    // WebServer gives up on a body that stops arriving -- no byte for UPLOAD_STALL_TIMEOUT_MS
    // while the connection stays open -- or when the connection closes: the browser's doing, a
    // lost link, or Back on the device (dropUploadIfCancelled()).
    UploadState::Failure& f = state.failure;
    const unsigned long now = millis();
    f.set = true;
    f.name = state.fileName;
    f.received = state.size;
    f.expected = state.expected;
    f.ms = now - uploadStartTime;
    f.idleMs = now - state.lastDataAt;
    f.reason = state.cancelled ? "cancelled" : server->client().connected() ? "stalled" : "closed";
    f.rssi = apMode ? 0 : WiFi.RSSI();
    LOG_DBG("WEB", "[UPLOAD] Aborted (%s): %s, %u of %u bytes in %lu ms (%s KB/s), no data for the last %lu ms",
            f.reason, f.name.c_str(), static_cast<unsigned>(f.received), static_cast<unsigned>(f.expected), f.ms,
            kbPerSecond(f.received, f.ms).text, f.idleMs);
    if (!apMode) LOG_DBG("WEB", "[UPLOAD] Wi-Fi %d dBm", f.rssi);
  }
}

void CrossPointWebServer::handleUploadPost(UploadState& state) const {
  // Try to apply client-supplied timestamp for hotspot mode (if clock not synced from network)
  if (server->hasArg("t")) {
    const String tStr = server->arg("t");
    char* endptr = nullptr;
    errno = 0;
    long long timestamp = strtoll(tStr.c_str(), &endptr, 10);

    // Validate: full token consumed, no overflow
    if (endptr == tStr.c_str() + tStr.length() && errno == 0) {
      HalClock::applyClientTime((time_t)timestamp);
    }
  }

  if (state.success) {
    server->send(200, "text/plain", "File uploaded successfully: " + state.fileName);
  } else {
    const String error = state.error.isEmpty() ? "Unknown error during upload" : state.error;
    // Refused for want of memory: 503 and when to ask again, as sendLowMemory() answers, but in this route's text.
    if (state.lowMemory) server->sendHeader("Retry-After", "5");
    server->send(state.lowMemory ? 503 : 400, "text/plain", error);
  }
}

void CrossPointWebServer::handleCreateFolder() const {
  // Get folder name from form data
  if (!server->hasArg("name")) {
    server->send(400, "text/plain", "Missing folder name");
    return;
  }

  const String folderName = server->arg("name");

  // Validate folder name
  if (folderName.isEmpty()) {
    server->send(400, "text/plain", "Folder name cannot be empty");
    return;
  }
  // One component, never "." or "..": SdFat walks a ".." through the directory's own
  // parent entry, so an unchecked "../.crosspoint/x" would land outside the parent.
  if (!isSafePathComponent(folderName)) {
    server->send(400, "text/plain", "Invalid folder name");
    return;
  }

  // The parent it is joined to has to be resolved too, or ".." in the parent puts
  // the new folder outside it. crosspoint-reader PR #3353.
  String parentPath = "/";
  if (server->hasArg("path")) {
    parentPath = normalizeWebPath(server->arg("path"));
  }

  // Build full folder path
  String folderPath = parentPath;
  if (!folderPath.endsWith("/")) folderPath += "/";
  folderPath += folderName;

  if (isProtectedWebPath(parentPath, Target::Directory, hiddenAllowed()) ||
      isProtectedWebPath(folderPath, Target::Item, hiddenAllowed())) {
    server->send(403, "text/plain", "Cannot create a protected folder");
    return;
  }

  LOG_DBG("WEB", "Creating folder: %s", folderPath.c_str());

  // Check if already exists
  if (Storage.exists(folderPath.c_str())) {
    server->send(400, "text/plain", "Folder already exists");
    return;
  }

  // Create the folder
  if (Storage.mkdir(folderPath.c_str())) {
    LOG_DBG("WEB", "Folder created successfully: %s", folderPath.c_str());
    server->send(200, "text/plain", "Folder created: " + folderName);
  } else {
    LOG_DBG("WEB", "Failed to create folder: %s", folderPath.c_str());
    server->send(500, "text/plain", "Failed to create folder");
  }
}

void CrossPointWebServer::handleRename() const {
  if (!server->hasArg("path") || !server->hasArg("name")) {
    server->send(400, "text/plain", "Missing path or new name");
    return;
  }

  String itemPath = normalizeWebPath(server->arg("path"));
  String newName = server->arg("name");
  newName.trim();

  if (itemPath.isEmpty() || itemPath == "/") {
    server->send(400, "text/plain", "Invalid path");
    return;
  }
  if (newName.isEmpty()) {
    server->send(400, "text/plain", "New name cannot be empty");
    return;
  }
  if (newName.indexOf('/') >= 0 || newName.indexOf('\\') >= 0) {
    server->send(400, "text/plain", "Invalid file name");
    return;
  }
  if (isProtectedItemName(newName)) {
    server->send(403, "text/plain", "Cannot rename to protected name");
    return;
  }

  if (isProtectedWebPath(itemPath, Target::Item, hiddenAllowed())) {
    server->send(403, "text/plain", "Cannot rename protected item");
    return;
  }
  const String itemName = itemPath.substring(itemPath.lastIndexOf('/') + 1);
  if (newName == itemName) {
    server->send(200, "text/plain", "Name unchanged");
    return;
  }

  if (!Storage.exists(itemPath.c_str())) {
    server->send(404, "text/plain", "Item not found");
    return;
  }

  // The card's bytes: a protected book's cache files leave enciphered, as they are on the card (HalStorage::openRaw).
  FsFile file = Storage.openRaw(itemPath.c_str());
  if (!file) {
    server->send(500, "text/plain", "Failed to open file");
    return;
  }
  const bool isDir = file.isDirectory();

  String parentPath = itemPath.substring(0, itemPath.lastIndexOf('/'));
  if (parentPath.isEmpty()) {
    parentPath = "/";
  }
  String newPath = parentPath;
  if (!newPath.endsWith("/")) {
    newPath += "/";
  }
  newPath += newName;

  // The new name is ordinary (checked above), but where hidden folders are allowed
  // it can still land on a credential store's path.
  if (isProtectedWebPath(newPath, Target::Item, hiddenAllowed())) {
    file.close();
    server->send(403, "text/plain", "Cannot rename to protected name");
    return;
  }
  // The same name in another letter case is taken by the item itself.
  const bool respelling = FileRespell::isRespelling(itemPath.c_str(), newPath.c_str());
  if (!respelling && Storage.exists(newPath.c_str())) {
    file.close();
    server->send(409, "text/plain", "Target already exists");
    return;
  }

  bool success = !respelling && file.rename(newPath.c_str());
  file.close();
  if (respelling) success = FileRespell::respell(itemPath.c_str(), newPath.c_str());

  if (success) {
    LOG_DBG("WEB", "Renamed: %s -> %s", itemPath.c_str(), newPath.c_str());
    // The books keep their reading position, bookmarks and history. They used to lose them: the
    // caches were cleared before the rename, as if the books were new.
    if (isDir) {
      BookRelocation::folderMoved(itemPath.c_str(), newPath.c_str());
    } else {
      BookRelocation::bookMoved(itemPath.c_str(), newPath.c_str());
    }
    server->send(200, "text/plain", "Renamed successfully");
  } else {
    LOG_ERR("WEB", "Failed to rename: %s -> %s", itemPath.c_str(), newPath.c_str());
    server->send(500, "text/plain", "Failed to rename");
  }
}

void CrossPointWebServer::handleMove() const {
  if (!server->hasArg("path") || !server->hasArg("dest")) {
    server->send(400, "text/plain", "Missing path or destination");
    return;
  }

  String itemPath = normalizeWebPath(server->arg("path"));
  String destPath = normalizeWebPath(server->arg("dest"));

  if (itemPath.isEmpty() || itemPath == "/") {
    server->send(400, "text/plain", "Invalid path");
    return;
  }
  if (destPath.isEmpty()) {
    server->send(400, "text/plain", "Invalid destination");
    return;
  }

  const String itemName = itemPath.substring(itemPath.lastIndexOf('/') + 1);
  String newPath = destPath;
  if (!newPath.endsWith("/")) {
    newPath += "/";
  }
  newPath += itemName;
  // Source, destination folder and where the item lands: a move is a write into
  // the destination as much as a removal from the source.
  if (isProtectedWebPath(itemPath, Target::Item, hiddenAllowed()) ||
      isProtectedWebPath(destPath, Target::Directory, hiddenAllowed()) ||
      isProtectedWebPath(newPath, Target::Item, hiddenAllowed())) {
    server->send(403, "text/plain", "Cannot move protected item");
    return;
  }

  if (!Storage.exists(itemPath.c_str())) {
    server->send(404, "text/plain", "Item not found");
    return;
  }

  // The card's bytes: a protected book's cache files leave enciphered, as they are on the card (HalStorage::openRaw).
  FsFile file = Storage.openRaw(itemPath.c_str());
  if (!file) {
    server->send(500, "text/plain", "Failed to open file");
    return;
  }
  const bool isDir = file.isDirectory();

  if (!Storage.exists(destPath.c_str())) {
    file.close();
    server->send(404, "text/plain", "Destination not found");
    return;
  }
  FsFile destDir = Storage.open(destPath.c_str());
  if (!destDir || !destDir.isDirectory()) {
    if (destDir) {
      destDir.close();
    }
    file.close();
    server->send(400, "text/plain", "Destination is not a folder");
    return;
  }
  destDir.close();

  if (isDir && isPathInFolder(newPath, itemPath)) {
    file.close();
    server->send(400, "text/plain", "Cannot move folder into itself");
    return;
  }

  if (newPath == itemPath) {
    file.close();
    server->send(200, "text/plain", "Already in destination");
    return;
  }
  if (Storage.exists(newPath.c_str())) {
    file.close();
    server->send(409, "text/plain", "Target already exists");
    return;
  }

  const bool success = file.rename(newPath.c_str());
  file.close();

  if (success) {
    LOG_DBG("WEB", "Moved: %s -> %s", itemPath.c_str(), newPath.c_str());
    if (isDir) {
      BookRelocation::folderMoved(itemPath.c_str(), newPath.c_str());
    } else {
      BookRelocation::bookMoved(itemPath.c_str(), newPath.c_str());
    }
    server->send(200, "text/plain", "Moved successfully");
  } else {
    LOG_ERR("WEB", "Failed to move: %s -> %s", itemPath.c_str(), newPath.c_str());
    server->send(500, "text/plain", "Failed to move");
  }
}

void CrossPointWebServer::handleDelete() const {
  // To ensure backwards compatibility, plain `path` is mapped
  // to a single element JSON array.
  bool hasPathArg = server->hasArg("path");
  bool hasPathsArg = server->hasArg("paths");
  // Check 'paths' or `path` argument is provided
  if (!(hasPathArg || hasPathsArg)) {
    server->send(400, "text/plain", "Missing `path` or `paths` argument");
    return;
  }
  if (hasPathArg && hasPathsArg) {
    server->send(400, "text/plain", "Provide either 'path' or 'paths', not both");
    return;
  }
  // A folder that is not empty goes only when the request says so; without it the refusal stays what it was. One folder
  // a request, because one that takes long is answered 202 and asked for again.
  const bool recursive = server->arg("recursive") == "1";
  if (recursive && !hasPathArg) {
    server->send(400, "text/plain", "'recursive' takes one 'path'");
    return;
  }

  // Parse paths
  String pathsArg;
  JsonDocument doc;
  DeserializationError error = DeserializationError(DeserializationError::Code::Ok);
  if (hasPathsArg) {
    pathsArg = server->arg("paths");
    error = JsonText::parse(doc, pathsArg);
  } else {
    pathsArg = server->arg("path");
    doc.add(pathsArg);
  }
  if (error) {
    server->send(400, "text/plain", "Invalid paths format");
    return;
  }

  auto paths = doc.as<JsonArray>();
  if (paths.isNull() || paths.size() == 0) {
    server->send(400, "text/plain", "No paths provided");
    return;
  }

  // Iterate over paths and delete each item
  bool allSuccess = true;
  String failedItems;
  size_t deletedCount = 0;
  String lastDeletedItem;

  for (const auto& p : paths) {
    // Resolved before the protection check below -- see handleFileListData.
    // crosspoint-reader PR #3353.
    // `| ""`, not as<String>(): an entry that is not a string is refused as an empty path, where
    // as<String>() turned it into its JSON (5 -> "/5") and kept ArduinoJson's String writer in the image.
    auto itemPath = normalizeWebPath(p | "");

    // Validate path
    if (itemPath.isEmpty() || itemPath == "/") {
      failedItems += itemPath + " (cannot delete root); ";
      allSuccess = false;
      continue;
    }

    if (isProtectedWebPath(itemPath, Target::Item, hiddenAllowed())) {
      failedItems += itemPath + " (protected item); ";
      allSuccess = false;
      continue;
    }

    // Check if item exists
    if (!Storage.exists(itemPath.c_str())) {
      failedItems += itemPath + " (not found); ";
      allSuccess = false;
      continue;
    }

    // Decide whether it's a directory or file by opening it
    bool success = false;
    FsFile f = Storage.open(itemPath.c_str());
    if (f && f.isDirectory()) {
      FsFile entry = f.openNextFile();
      const bool empty = !entry;
      if (entry) entry.close();
      f.close();
      if (empty) {
        success = Storage.rmdir(itemPath.c_str());
      } else if (!recursive) {
        failedItems += itemPath + " (folder not empty); ";
        allSuccess = false;
        continue;
      } else {
        const auto removal =
            removeFolderWithBookCaches(std::string(itemPath.c_str(), itemPath.length()), FOLDER_DELETE_SLICE_MS);
        if (removal == FolderWalk::Removal::More) {
          server->send(202, "text/plain", "More to delete: send the same request again");
          return;
        }
        success = removal == FolderWalk::Removal::Done;
      }
    } else {
      // It's a file (or couldn't open as dir) — remove file
      if (f) f.close();
      success = Storage.remove(itemPath.c_str());
      if (success)
        clearBookCacheIfNeeded(itemPath, BookCache::Keep::Nothing);  // where the book was left goes only with the book
    }

    if (!success) {
      failedItems += itemPath + " (deletion failed); ";
      allSuccess = false;
    } else {
      deletedCount++;
      lastDeletedItem = itemPath.substring(itemPath.lastIndexOf('/') + 1);
    }
  }

  if (deletedCount > 0) {
    lastDeleteName = lastDeletedItem;
    lastDeleteCount = deletedCount;
    lastDeleteAt = millis();
  }

  if (allSuccess) {
    server->send(200, "text/plain", "All items deleted successfully");
  } else {
    server->send(500, "text/plain", "Failed to delete some items: " + failedItems);
  }
}

void CrossPointWebServer::handleSettingsPage() const { serveBundlePage(web_bundle::SettingsPageHtml); }

void CrossPointWebServer::handleGetSettings() const {
  if (rejectIfLowMemory(server.get())) return;
  LOG_WEB_MEM("settings_enter");

  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedJsonArray out(server.get());

  JsonDocument doc;

  // Straight into the response, without a buffer of its own: an entry can be any size. The
  // timezone row's 86 city names make about 2 KB, more than the 1 KB buffer this used to be
  // formatted into, so the row was dropped and the web page had no Timezone setting.
  auto sendEntry = [&]() { JsonText::write(doc, out.nextEntry()); };

  // Rows are visited one at a time (forEachSetting()), never held as a list: the whole list is
  // one 11.5 KB block, and this runs while Wi-Fi holds most of the heap.
  forEachSetting([&](const SettingInfo& sBase) {
    if (!sBase.key) return;  // Skip ACTION-only entries

    // Enrich font-family entries with current SD card families.
    SettingInfo sLocal;
    const SettingInfo* sPtr = &sBase;
    if (std::strcmp(sBase.key, "fontFamily") == 0) {
      sLocal = sBase;
      const uint8_t n = fontFamilyOptionCount();
      sLocal.enumLabels.clear();
      sLocal.enumLabels.reserve(n);
      for (uint8_t i = 0; i < n; i++) sLocal.enumLabels.push_back(fontFamilyOptionLabel(i));
      sPtr = &sLocal;
    }
    const SettingInfo& s = *sPtr;

    doc.clear();
    doc["key"] = s.key;
    doc["name"] = I18N.get(s.nameId);
    doc["category"] = I18N.get(s.category);
    doc["subcategory"] = s.subcategory != StrId::STR_NONE_OPT ? I18N.get(s.subcategory) : "";
    doc["submenu"] = s.submenu != StrId::STR_NONE_OPT ? I18N.get(s.submenu) : "";

    switch (s.type) {
      case SettingType::TOGGLE: {
        doc["type"] = "toggle";
        if (int value; SettingsByKey::readNumber(s, value)) doc["value"] = value;
        break;
      }
      case SettingType::ENUM: {
        doc["type"] = "enum";
        if (int value; SettingsByKey::readNumber(s, value)) doc["value"] = value;
        JsonArray options = doc["options"].to<JsonArray>();
        // Through the shared accessors, not the vectors. A row may draw its options from
        // enumValues, from enumLabels, or from a flash-resident literal callback that extends
        // enumValues (the timezone row's 86 city names), and reading a vector directly renders
        // an empty dropdown for any form it does not happen to know about.
        //
        // Flash pointer first: ArduinoJson stores a const char* by reference and copies a
        // std::string, so this keeps the document holding pointers rather than 1.7 KB of copied
        // city names. Rows whose labels only exist as std::strings fall back to the copy.
        const uint8_t optionCount = s.getEnumOptionCount();
        for (uint8_t i = 0; i < optionCount; i++) {
          if (const char* flash = s.getEnumOptionFlashLabel(i)) {
            options.add(flash);
          } else {
            options.add(s.getEnumOptionLabel(i));
          }
        }
        break;
      }
      case SettingType::VALUE: {
        doc["type"] = "value";
        if (int value; SettingsByKey::readNumber(s, value)) doc["value"] = value;
        doc["min"] = s.valueRange.min;
        doc["max"] = s.valueRange.max;
        doc["step"] = s.valueRange.step;
        break;
      }
      case SettingType::STRING: {
        doc["type"] = "string";
        // Obfuscated settings (credentials) are write-only over the wire: the value is
        // never disclosed to any client on the network, but the field stays editable so
        // a new one can be typed in the browser instead of on the device keyboard.
        // Sending it also risks invalid UTF-8 — a password may contain arbitrary bytes,
        // which serialize fine here but make response.json() throw in the browser.
        // "isSet" lets the UI distinguish "a password is stored" from "none stored"
        // without revealing it; the client pairs it with an explicit clear control so
        // an empty field can mean "leave unchanged" rather than "erase".
        if (s.obfuscated) {
          bool isSet = false;
          if (s.stringGetter) {
            isSet = !s.callStringGetter().empty();
          } else if (s.stringMaxLen > 0) {
            isSet = *(reinterpret_cast<const char*>(&SETTINGS) + s.stringOffset) != '\0';
          }
          doc["value"] = "";
          doc["obfuscated"] = true;
          doc["isSet"] = isSet;
        } else if (s.stringGetter) {
          doc["value"] = s.callStringGetter();
        } else if (s.stringMaxLen > 0) {
          doc["value"] = reinterpret_cast<const char*>(&SETTINGS) + s.stringOffset;
        }
        break;
      }
      default:
        return;
    }

    sendEntry();
  });

  // Expose sleepTimeoutMinutes and refreshFrequencyPages as VALUE entries.
  auto appendValueSetting = [&](const char* key, const char* name, const char* category, const char* subcategory,
                                int value, int min, int max, int step) {
    doc.clear();
    doc["key"] = key;
    doc["name"] = name;
    doc["category"] = category;
    doc["subcategory"] = subcategory;
    doc["submenu"] = "";
    doc["type"] = "value";
    doc["value"] = value;
    doc["min"] = min;
    doc["max"] = max;
    doc["step"] = step;
    sendEntry();
  };
  appendValueSetting("sleepTimeoutMinutes", I18N.get(StrId::STR_TIME_TO_SLEEP), I18N.get(StrId::STR_CAT_DISPLAY), "",
                     SETTINGS.sleepTimeoutMinutes, 0, 60, 1);
  appendValueSetting("refreshFrequencyPages", I18N.get(StrId::STR_REFRESH_FREQ), I18N.get(StrId::STR_CAT_DISPLAY),
                     I18N.get(StrId::STR_MENU_DISP_REFRESH), SETTINGS.refreshFrequencyPages, 0, 60, 1);

  out.finish();
  LOG_WEB_MEM("settings_exit");
  LOG_DBG("WEB", "Served settings API");
}

void CrossPointWebServer::handlePostSettings() {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }

  const String body = server->arg("plain");
  JsonDocument doc;
  const DeserializationError err = JsonText::parse(doc, body);
  if (err) {
    server->send(400, "text/plain", String("Invalid JSON: ") + err.c_str());
    return;
  }

  // One row at a time, as in handleGetSettings(), through SettingsByKey's keyed walk (the one the
  // serial SET uses). Families last: a font-size value is an index into the sizes of the family the
  // page was showing, which is the one selected now, so it has to be applied before this request
  // changes that family. Two walks rather than a reordered list: rows are never held.
  struct PostedRows {
    JsonDocument& doc;
    int applied;
    bool families;  // this walk applies the font-family rows; the other one everything else
  };
  const SettingsByKey::RowVisitor applyRow = [](const SettingInfo& s, void* ctx) {
    auto& posted = *static_cast<PostedRows*>(ctx);
    const bool family = std::strcmp(s.key, "fontFamily") == 0;
    if (family != posted.families || !posted.doc[s.key].is<JsonVariant>()) return;
    // Slider rows are ACTIONs here; the two the page edits are posted under their own keys below.
    if (s.type == SettingType::ACTION) return;
    const SettingsByKey::WriteResult result = s.type == SettingType::STRING
                                                  ? SettingsByKey::writeString(s, posted.doc[s.key].as<std::string>())
                                                  : SettingsByKey::writeNumber(s, posted.doc[s.key].as<int>());
    if (result == SettingsByKey::WriteResult::Applied) posted.applied++;
  };
  PostedRows posted{doc, 0, false};
  SettingsByKey::visitKeyed({}, applyRow, &posted);
  posted.families = true;
  SettingsByKey::visitKeyed({}, applyRow, &posted);
  int applied = posted.applied;

  // Handle sleepTimeoutMinutes and refreshFrequencyPages posted as VALUE types.
  if (doc["sleepTimeoutMinutes"].is<int>()) {
    const int v = doc["sleepTimeoutMinutes"].as<int>();
    if (v >= 0 && v <= 60) {
      SETTINGS.sleepTimeoutMinutes = static_cast<uint8_t>(v);
      applied++;
    }
  }
  if (doc["refreshFrequencyPages"].is<int>()) {
    const int v = doc["refreshFrequencyPages"].as<int>();
    if (v >= 0 && v <= 60) {
      SETTINGS.refreshFrequencyPages = static_cast<uint8_t>(v);
      applied++;
    }
  }

  // The page reports any answer but 200 as not saved and keeps the edits, so the user can retry.
  if (!SettingsByKey::commit()) {
    LOG_ERR("WEB", "Applied %d setting(s), but the settings file was not written", applied);
    server->send(500, "text/plain",
                 "the settings file could not be written to the SD card; the change lasts until the reader restarts");
    return;
  }

  LOG_DBG("WEB", "Applied %d setting(s)", applied);
  server->send(200, "text/plain", String("Applied ") + String(applied) + " setting(s)");
}

// ---- Font Management API ----

namespace {
// Cap chosen so that FONTS_DIR + "/" + family + "__staging/" + filename stays
// well under the 128-byte path buffers used below. snprintf truncation checks
// are the actual guard; this just rejects obviously-bogus entries early.
static constexpr size_t MAX_FONT_FILE_NAME_LEN = 60;

bool isValidFontFileName(const char* name) {
  const size_t len = strlen(name);
  if (len == 0 || len > MAX_FONT_FILE_NAME_LEN) return false;
  // Allow '/' for subdirectories of font families, but prevent absolute paths
  if (name[0] == '/') return false;
  if (strchr(name, '\\') != nullptr) return false;
  if (strstr(name, "..") != nullptr) return false;
  return true;
}

constexpr const char* MANIFEST_TMP = "/fonts_manifest_web.tmp";

// The manifest, downloaded to MANIFEST_TMP over `session`. False, the file gone, with `outError` saying why.
bool downloadFontManifest(HttpDownloader::Session& session, std::string& outError) {
  auto result = HttpDownloader::downloadToFile(session, FONT_MANIFEST_URL, MANIFEST_TMP, nullptr, "", "",
                                               HttpDownloader::TlsPolicy::Verified);
  if (result != HttpDownloader::OK) {
    outError = "Failed to fetch font manifest";
    Storage.remove(MANIFEST_TMP);
    return false;
  }
  return true;
}

// The reader both callers read MANIFEST_TMP with: streamed off the card a block at a time, never the whole document,
// since this runs while Wi-Fi is up and a whole-document parse of the 24 KB manifest ran the X3 out of heap.
FontManifestReader manifestReader() {
  return FontManifestReader("WEB", FontInstaller::isValidFamilyName, isValidFontFileName, /*takesPacks=*/true);
}

// What a read of the manifest that did not return Ok answers.
const char* manifestError(const FontManifestStatus status, const FontManifestReader& reader) {
  switch (status) {
    case FontManifestStatus::Ok:
      return "";
    case FontManifestStatus::Invalid:
      return "Failed to parse font manifest";
    case FontManifestStatus::UnsupportedVersion:
      return "Unsupported manifest version";
    case FontManifestStatus::OutOfMemory:
      LOG_ERR("WEB", "Font manifest: %s", reader.failure());
      return "Failed to read font manifest: out of memory";
  }
  return "Failed to read font manifest";
}

// {"ok":false,"error":<why>} with a 500, as every font request answers a failure.
void answerFontError(WebServer* server, const char* why) {
  JsonDocument errDoc;
  errDoc["ok"] = false;
  errDoc["error"] = why;
  sendJson(server, 500, errDoc);
}

// The family `i` as the card holds it. On the card, listed or not: a family too large for the glyph store is
// installed, and is not offered again. A hyphenation pack is on the card when the reader finds its file, in our folder
// or CrossInk's.
void markOnCard(const FontInstaller& installer, FontCatalog& families, const size_t i) {
  families.setInstalled(i, installer.isOnCard(families, i));
  families.setHasUpdate(i, families.installed(i) && FontInstaller::hasUpdate(families, i));
}

bool fetchRemoteFontManifest(HttpDownloader::Session& session, FontInstaller& installer, FontCatalog& outFamilies,
                             std::string& outBaseUrl, std::string& outError) {
  if (!downloadFontManifest(session, outError)) return false;

  FsFile manifestFile;
  if (!Storage.openFileForRead("WEB", MANIFEST_TMP, manifestFile)) {
    outError = "Failed to open downloaded manifest";
    Storage.remove(MANIFEST_TMP);
    return false;
  }
  // The list is one block, which the install frees whole before its downloads -- see handleFontDownload().
  FontManifestReader reader = manifestReader();
  const FontManifestStatus status = reader.read(manifestFile, outFamilies, outBaseUrl);
  manifestFile.close();
  Storage.remove(MANIFEST_TMP);
  if (status != FontManifestStatus::Ok) {
    outError = manifestError(status, reader);
    return false;
  }
  for (size_t i = 0; i < outFamilies.count(); i++) markOnCard(installer, outFamilies, i);
  return true;
}

// The catalog for a request, as fetchRemoteFontManifest() reads it, its TLS session closed before the caller goes on
// (the installs open their own). False once the error is answered.
bool fetchCatalogOrAnswer(WebServer* server, FontInstaller& installer, FontCatalog& families, std::string& baseUrl) {
  HttpDownloader::Session manifestSession;
  std::string error;
  if (fetchRemoteFontManifest(manifestSession, installer, families, baseUrl, error)) return true;
  answerFontError(server, error.c_str());
  return false;
}

// Installs the family at `familyIndex` of `families`.
bool installRemoteFamily(HttpDownloader::Session& session, const FontCatalog& families, const size_t familyIndex,
                         const std::string& baseUrl, FontInstaller& installer, std::string& outError) {
  const char* familyName = families.name(familyIndex);
  const size_t fileCount = families.fileCount(familyIndex);
  if (!FontInstaller::isValidFamilyName(familyName)) {
    outError = "Invalid family name";
    return false;
  }
  for (size_t j = 0; j < fileCount; j++) {
    if (!isValidFontFileName(families.fileName(familyIndex, j))) {
      outError = std::string("Invalid file name: ") + families.fileName(familyIndex, j);
      return false;
    }
  }

  char liveDir[128];
  char stagingDir[128];
  char backupDir[128];
  int n;
  n = snprintf(liveDir, sizeof(liveDir), "%s/%s", SdCardFontRegistry::FONTS_DIR, familyName);
  if (n < 0 || static_cast<size_t>(n) >= sizeof(liveDir)) {
    outError = "Family path too long";
    return false;
  }
  n = snprintf(stagingDir, sizeof(stagingDir), "%s/%s__staging", SdCardFontRegistry::FONTS_DIR, familyName);
  if (n < 0 || static_cast<size_t>(n) >= sizeof(stagingDir)) {
    outError = "Family path too long";
    return false;
  }
  n = snprintf(backupDir, sizeof(backupDir), "%s/%s__backup", SdCardFontRegistry::FONTS_DIR, familyName);
  if (n < 0 || static_cast<size_t>(n) >= sizeof(backupDir)) {
    outError = "Family path too long";
    return false;
  }

  // Before the staging folder exists: a family the card cannot hold is refused here, with the numbers the device's
  // Font Manager shows (the total plus the margin, in MB).
  uint64_t freeBytes = 0;
  if (!FontInstaller::hasRoomFor(families.totalSize(familyIndex), &freeBytes)) {
    char needed[24];
    char available[24];
    byte_size::formatTenths(needed, sizeof(needed),
                            families.totalSize(familyIndex) + FontDownloadRules::kSpaceMarginBytes, byte_size::MB);
    byte_size::formatTenths(available, sizeof(available), freeBytes, byte_size::MB);
    char message[96];
    snprintf(message, sizeof(message), "Not enough space on the SD card: %s MB needed, %s MB free", needed, available);
    outError = message;
    return false;
  }

  // Resumable staging: keep an existing __staging dir from a prior attempt so
  // already-downloaded files can be reused (size + CRC validated per file).
  if (!Storage.exists(stagingDir) && !Storage.mkdir(stagingDir)) {
    outError = "Failed to create staging area";
    return false;
  }

  // The session is owned by the caller (handleFontInstall) so it can be
  // reused across the manifest fetch and every family install in one batch.
  for (size_t j = 0; j < fileCount; j++) {
    HalSystem::feedWatchdog();
    yield();

    const char* fileName = families.fileName(familyIndex, j);
    const char* localFilename = families.fileLocalName(familyIndex, j);
    const uint32_t expectedSize = families.fileSize(familyIndex, j);
    const bool hasCrc32 = families.fileHasCrc32(familyIndex, j);
    const uint32_t expectedCrc32 = families.fileCrc32(familyIndex, j);

    char stagedPath[128];
    int sn = snprintf(stagedPath, sizeof(stagedPath), "%s/%s", stagingDir, localFilename);
    if (sn < 0 || static_cast<size_t>(sn) >= sizeof(stagedPath)) {
      // Path-length bugs are not resumable; nuke staging so we don't get stuck.
      Storage.removeDir(stagingDir);
      outError = std::string("File path too long: ") + localFilename;
      return false;
    }

    // Reuse a previously-downloaded file if it still matches the manifest.
    if (Storage.exists(stagedPath)) {
      FsFile f;
      bool sizeOk = false;
      if (Storage.openFileForRead("WEB", stagedPath, f)) {
        sizeOk = (static_cast<size_t>(f.size()) == expectedSize);
        f.close();
      }
      bool crcOk = !hasCrc32;
      if (sizeOk && hasCrc32) {
        uint32_t actualCrc = 0;
        if (FontInstaller::computeFileCrc32(stagedPath, actualCrc)) {
          crcOk = (actualCrc == expectedCrc32);
        }
      }
      if (sizeOk && crcOk && installer.validateFontFile(stagedPath)) {
        LOG_DBG("WEB", "Resuming: reusing %s", stagedPath);
        continue;
      }
      Storage.remove(stagedPath);
    }

    // Ensure intermediate subdirectories exist inside stagingDir
    std::string stagedPathStr(stagedPath);
    size_t lastSlash = stagedPathStr.find_last_of('/');
    if (lastSlash != std::string::npos) {
      Storage.mkdir(stagedPathStr.substr(0, lastSlash).c_str());
    }

    const std::string url = baseUrl + fileName;

    auto result =
        HttpDownloader::downloadToFile(session, url, stagedPath, nullptr, "", "", HttpDownloader::TlsPolicy::Verified);
    if (result != HttpDownloader::OK) {
      // Drop just the failed file; keep already-downloaded siblings.
      Storage.remove(stagedPath);
      outError = std::string("Download failed: ") + fileName;
      return false;
    }

    if (hasCrc32) {
      uint32_t actualCrc = 0;
      if (!FontInstaller::computeFileCrc32(stagedPath, actualCrc) || actualCrc != expectedCrc32) {
        Storage.remove(stagedPath);
        outError = std::string("Checksum mismatch: ") + fileName;
        return false;
      }
    }

    if (!installer.validateFontFile(stagedPath)) {
      Storage.remove(stagedPath);
      outError = std::string("Invalid font file: ") + fileName;
      return false;
    }
  }

  // A pack's file goes to its folder, not into a family folder, as the Font Manager installs it: a hyphenation pack's
  // to /.crosspoint/hyphenation/, and on the X3 and X4 into the flash store there and then; a UI language pack's to
  // /.crosspoint/lang/, read when the session ends (ServerSession::end(), or the restart that ends it).
  if (families.pack(familyIndex)) {
    if (!FontInstaller::installStagedPack(families, familyIndex, stagingDir)) {
      outError = "Failed to finalize the pack";
      return false;
    }
    return true;
  }

  const bool hadLiveDir = Storage.exists(liveDir);
  if (Storage.exists(backupDir) && !Storage.removeDir(backupDir)) {
    Storage.removeDir(stagingDir);
    outError = "Failed to prepare backup area";
    return false;
  }
  if (hadLiveDir && !Storage.rename(liveDir, backupDir)) {
    Storage.removeDir(stagingDir);
    outError = "Failed to replace installed font";
    return false;
  }
  if (!Storage.rename(stagingDir, liveDir)) {
    if (hadLiveDir && Storage.exists(backupDir)) {
      Storage.rename(backupDir, liveDir);
    }
    Storage.removeDir(stagingDir);
    outError = "Failed to finalize font install";
    return false;
  }
  if (Storage.exists(backupDir)) {
    Storage.removeDir(backupDir);
  }

  return true;
}
}  // namespace

void CrossPointWebServer::handleFontsPage() const { serveBundlePage(web_bundle::FontsPageHtml); }

// The page unpacks and checks a dictionary in the browser and writes it through /mkdir,
// /upload and /delete: the device has neither the heap to inflate a .idx.gz nor any reason
// to learn archive formats, so serving the page is all the firmware does.
void CrossPointWebServer::handleDictionaryPage() const { serveBundlePage(web_bundle::DictionaryPageHtml); }

// Both font lists go out a record at a time, as the settings do (handleGetSettings()): one small document, cleared for
// each family, written into the chunked answer, never the whole list in a document and its text beside it.
void CrossPointWebServer::handleFontList() {
  if (rejectIfLowMemory(server.get())) return;
  LOG_WEB_MEM("font_list_enter");
  FontInstaller installer(sdFontSystem.registry());
  installer.refreshRegistry();
  const auto& families = sdFontSystem.registry().getFamilies();

  char head[40];
  snprintf(head, sizeof(head), "{\"maxFamilies\":%d,\"families\":", SdCardFontRegistry::MAX_SD_FAMILIES);
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedJsonArray out(server.get(), head);
  JsonDocument doc;
  for (const auto& family : families) {
    doc.clear();
    doc["name"] = family.name;
    doc["outline"] = family.ttf();

    JsonArray sizes = doc["sizes"].to<JsonArray>();
    for (uint8_t s : family.availableSizes()) {
      sizes.add(s);
    }

    JsonArray files = doc["files"].to<JsonArray>();
    for (const auto& file : family.files) {
      JsonObject fileObj = files.add<JsonObject>();
      const char* name = strrchr(file.path.c_str(), '/');
      fileObj["name"] = name ? name + 1 : file.path.c_str();

      FsFile f;
      if (Storage.openFileForRead("WEB", file.path.c_str(), f)) {
        fileObj["size"] = static_cast<unsigned long>(f.size());
        f.close();
      } else {
        fileObj["size"] = 0;
      }
    }
    JsonText::write(doc, out.nextEntry());
  }
  LOG_WEB_MEM("font_list_exit");
  out.finish("}");
}

// The catalog, read off the downloaded manifest a family at a time (FontManifestReader::forEachFamily()) and written
// as it is read: the list is never held, as a catalog or as an answer. The status line goes once the document has
// passed its check, so a manifest that does not answers 500; a read that breaks off after it ends the answer with
// "ok":false, which the page reads as a failed load.
void CrossPointWebServer::handleFontManifest() {
  if (rejectIfLowMemory(server.get())) return;
  LOG_WEB_MEM("font_manifest_enter");
  FontInstaller installer(sdFontSystem.registry());
  installer.refreshRegistry();

  std::string error;
  {
    HttpDownloader::Session manifestSession;
    if (!downloadFontManifest(manifestSession, error)) {
      answerFontError(server.get(), error.c_str());
      return;
    }
  }  // the TLS session closes before the list is read
  LOG_WEB_MEM("font_manifest_fetched");

  FsFile manifestFile;
  if (!Storage.openFileForRead("WEB", MANIFEST_TMP, manifestFile)) {
    Storage.remove(MANIFEST_TMP);
    answerFontError(server.get(), "Failed to open downloaded manifest");
    return;
  }

  struct Stream {
    WebServer* server;
    const FontInstaller* installer;
    std::optional<ChunkedJsonArray> out;
    JsonDocument doc;
  } stream{server.get(), &installer, std::nullopt, JsonDocument()};
  FontManifestReader::FamilyVisitor visitor;
  visitor.ctx = &stream;
  visitor.checked = [](void* ctx) {
    Stream& s = *static_cast<Stream*>(ctx);
    s.server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    s.server->send(200, "application/json", "");
    s.out.emplace(s.server, "{\"families\":");
  };
  visitor.family = [](void* ctx, FontCatalog& one) {
    Stream& s = *static_cast<Stream*>(ctx);
    markOnCard(*s.installer, one, 0);
    JsonDocument& doc = s.doc;
    doc.clear();
    doc["name"] = one.name(0);
    doc["description"] = one.description(0);
    doc["installed"] = one.installed(0);
    doc["hasUpdate"] = one.hasUpdate(0);
    // The folder is the reader's own family under this name: installing would replace its files.
    doc["ownFiles"] = one.installed(0) && !one.hasUpdate(0) && FontInstaller::holdsOwnFiles(one, 0);
    doc["hyphenation"] = one.hyphenation(0);
    doc["language"] = one.languagePack(0);
    // Written only when true, as the page reads a missing flag as false. A CJK interface pack (ChineseUI) is no
    // reading font, listed with the language packs; a pack of the interface language is one the page warns about
    // before deleting it.
    if (cjk_ui_pack::isFamily(one.name(0))) doc["interfacePack"] = true;
    if (one.installed(0) && UiLanguagePacks::usedByInterface(one, 0)) doc["inUse"] = true;
    doc["totalSize"] = static_cast<unsigned long>(one.totalSize(0));
    doc["fileCount"] = static_cast<unsigned>(one.fileCount(0));
    JsonText::write(doc, s.out->nextEntry());
  };
  FontManifestReader reader = manifestReader();
  std::string baseUrl;
  const FontManifestStatus status = reader.forEachFamily(manifestFile, visitor, baseUrl);
  manifestFile.close();
  Storage.remove(MANIFEST_TMP);
  LOG_WEB_MEM("font_manifest_exit");
  if (!stream.out) {
    answerFontError(server.get(), manifestError(status, reader));
    return;
  }
  if (status != FontManifestStatus::Ok) LOG_ERR("WEB", "Font list broke off: %s", reader.failure());
  stream.out->finish(status == FontManifestStatus::Ok ? ",\"ok\":true}"
                                                      : ",\"ok\":false,\"error\":\"The font list broke off\"}");
}

void CrossPointWebServer::handleFontDownload() {
  String body = server->arg("plain");
  JsonDocument req;
  if (JsonText::parse(req, body)) {
    server->send(400, "application/json", "{\"ok\":false,\"error\":\"Invalid request\"}");
    return;
  }
  body.clear();  // Free memory early!

  const bool installAll = req["all"].as<bool>();
  // Which list's "Download all updates": "fonts" or "packs"; without one, both.
  const char* listName = req["list"] | "";
  const FontDownloadRules::WebList list = strcmp(listName, "fonts") == 0   ? FontDownloadRules::WebList::Fonts
                                          : strcmp(listName, "packs") == 0 ? FontDownloadRules::WebList::Packs
                                                                           : FontDownloadRules::WebList::All;
  const std::string requestedFamily = req["family"] | "";
  if (!installAll && requestedFamily.empty()) {
    server->send(400, "application/json", "{\"ok\":false,\"error\":\"Missing family\"}");
    return;
  }

  FontInstaller installer(sdFontSystem.registry());
  installer.refreshRegistry();

  // The manifest fetch uses its own session, closed before a separate install
  // session is opened for the actual family downloads.
  FontCatalog families;
  std::string baseUrl;
  if (!fetchCatalogOrAnswer(server.get(), installer, families, baseUrl)) return;
  std::string error;

  // The families to install, copied into a block of their own, so the whole
  // list can be freed before the downloads: their TLS session needs a
  // contiguous record buffer, and the list's block comes back in one piece.
  FontCatalog targets;
  bool copied = false;
  if (installAll) {
    copied = targets.copyFrom(
        families,
        [](const void* ctx, const FontCatalog& from, const size_t i) {
          return FontDownloadRules::webAllTakes(from, i, cjk_ui_pack::isFamily(from.name(i)),
                                                *static_cast<const FontDownloadRules::WebList*>(ctx));
        },
        &list);
  } else {
    size_t found = families.count();
    for (size_t i = 0; i < families.count(); i++) {
      if (requestedFamily == families.name(i)) {
        found = i;
        break;
      }
    }
    if (found == families.count()) {
      server->send(404, "application/json", "{\"ok\":false,\"error\":\"Family not found in manifest\"}");
      return;
    }
    copied = targets.copyFamilyFrom(families, found);
  }
  families.clear();
  if (!copied) {
    LOG_ERR("WEB", "OOM: copy of the fonts to install");
    server->send(500, "application/json", "{\"ok\":false,\"error\":\"Out of memory\"}");
    return;
  }

  // One install session covers every family in this batch. TLS handshake
  // happens once on the first file of the first family; subsequent files
  // (within and across families) reuse the open keep-alive connection.
  HttpDownloader::Session installSession;

  size_t installedCount = 0;
  for (size_t i = 0; i < targets.count(); i++) {
    HalSystem::feedWatchdog();
    yield();

    LOG_DBG("WEB", "Installing font family: %s", targets.name(i));

    const bool installed = installRemoteFamily(installSession, targets, i, baseUrl, installer, error);
    SerialTestApi::noteFontInstalled(targets.name(i), installed);
    if (!installed) {
      JsonDocument errDoc;
      errDoc["ok"] = false;
      errDoc["error"] = error;
      errDoc["family"] = targets.name(i);
      errDoc["installedCount"] = static_cast<unsigned>(installedCount);
      sendJson(server.get(), 500, errDoc);
      return;
    }
    installedCount++;
  }

  installer.refreshRegistry();
  JsonDocument res;
  res["ok"] = true;
  res["installedCount"] = static_cast<unsigned>(installedCount);
  // The outline families installed that the reader does not list (too large for the glyph store).
  JsonArray notListed = res["notListed"].to<JsonArray>();
  for (size_t i = 0; i < targets.count(); i++) {
    if (installer.installedButNotListed(targets, i)) notListed.add(targets.name(i));
  }
  sendJson(server.get(), 200, res);
}

void CrossPointWebServer::handleFontUploadData() {
  HTTPUpload& up = server->upload();
  // An upload that does not go in leaves no trace: its part goes, the font it was to replace
  // stays. Closed only when open: a START refused before the open (the first upload since boot
  // with a bad name) never opened the handle, and HalFile::close() asserts on that.
  const auto discardFontUploadPart = [this] {
    if (fontUpload.file) fontUpload.file.close();
    if (!fontUpload.filePath.empty()) Storage.remove((fontUpload.filePath + UPLOAD_PART_SUFFIX).c_str());
  };

  switch (up.status) {
    case UPLOAD_FILE_START: {
      HalSystem::feedWatchdog();
      tolerateUploadStalls(*server);
      String family = server->arg("family");
      fontUpload.valid = false;
      fontUpload.magicChecked = false;
      fontUpload.headerBytesReceived = 0;
      fontUpload.bytesWritten = 0;
      fontUpload.lowMemory = false;
      fontUpload.error = nullptr;
      // END and ABORTED delete filePath's part whenever the upload is not valid; a START refused
      // below (bad family or file name, no family dir) leaves them none to delete.
      fontUpload.filePath.clear();

      if (!FontInstaller::isValidFamilyName(family.c_str())) {
        LOG_ERR("WEB", "Invalid font family name: %s", family.c_str());
        fontUpload.error = "Invalid family name";
        break;
      }

      String filename = up.filename;
      // A .ttf or .otf goes in as it is, for the TrueType engine to draw at every size, as the catalog's own
      // TrueType families; a .cpfont as the converter made it.
      fontUpload.kind = FontDownloadRules::uploadKindOf(filename.c_str());
      if (fontUpload.kind == FontDownloadRules::FileKind::Unknown) {
        LOG_ERR("WEB", "Not a font file the reader takes: %s", filename.c_str());
        fontUpload.error = "Not a font file the reader takes: .ttf, .otf or .cpfont";
        break;
      }
      // No '/' either: the name is one file in the family's folder.
      if (filename.indexOf('/') >= 0 || !isValidFontFileName(filename.c_str())) {
        LOG_ERR("WEB", "Invalid font filename: %s", filename.c_str());
        fontUpload.error = "Invalid file name: at most 60 characters, no / or ..";
        break;
      }
      const bool outline = FontDownloadRules::isOutline(fontUpload.kind);

      // A .ttf beside a .cpfont family would never be drawn, and a .cpfont beside .ttf files would hide them.
      char dirPath[128];
      snprintf(dirPath, sizeof(dirPath), "%s/%s", SdCardFontRegistry::FONTS_DIR, family.c_str());
      const SdCardFontRegistry::FolderFonts held = SdCardFontRegistry::folderFonts(dirPath);
      if (!FontDownloadRules::joinsFolder(fontUpload.kind, held.cpfont, held.outline)) {
        LOG_ERR("WEB", "%s does not join the family %s", filename.c_str(), family.c_str());
        fontUpload.error = outline
                               ? "The family holds .cpfont files: a TrueType or OpenType file is not used beside them"
                               : "The family holds TrueType or OpenType files: a .cpfont file would hide them";
        break;
      }

      // The request is the file and a few hundred bytes of form: refused before a byte is written when the card
      // cannot hold it, as a download is.
      if (!FontInstaller::hasRoomFor(server->clientContentLength())) {
        fontUpload.error = "Not enough space on the SD card for this file";
        break;
      }

      // The write buffer before anything on the card: without it the upload is refused, leaving neither a family
      // folder nor a part behind.
      if (!fontUpload.buffer.take()) {
        LOG_ERR("WEB", "OOM: no upload buffer for %s", filename.c_str());
        fontUpload.lowMemory = true;
        break;
      }

      fontUpload.familyName = family.c_str();

      FontInstaller installer(sdFontSystem.registry());
      if (!installer.ensureFamilyDir(family.c_str())) {
        LOG_ERR("WEB", "Failed to create font family dir");
        fontUpload.error = "Could not write to the SD card";
        break;
      }

      char path[128];
      FontInstaller::buildFontPath(family.c_str(), filename.c_str(), path, sizeof(path));
      fontUpload.filePath = path;

      // Staged in <font>.part, which the registry does not list, and moved in by
      // finishUploadPart() once it has all arrived, as every other upload is. Written in place, an
      // upload cut short left a truncated font for the registry to list and the reader to load,
      // and an aborted one deleted the font it was to replace.
      const std::string partPath = fontUpload.filePath + UPLOAD_PART_SUFFIX;
      if (!Storage.openFileForWrite("WEB", partPath, fontUpload.file)) {
        LOG_ERR("WEB", "Failed to open font file for write: %s", partPath.c_str());
        fontUpload.error = "Could not write to the SD card";
        break;
      }

      fontUpload.valid = true;
      LOG_DBG("WEB", "Font upload started: %s -> %s", filename.c_str(), path);
      break;
    }

    case UPLOAD_FILE_WRITE: {
      if (dropUploadIfCancelled() || !fontUpload.valid) break;
      HalSystem::feedWatchdog();

      if (!fontUpload.magicChecked) {
        size_t needed = 8 - fontUpload.headerBytesReceived;
        size_t take = (up.currentSize < needed) ? up.currentSize : needed;
        if (take > 0) {
          memcpy(fontUpload.header + fontUpload.headerBytesReceived, up.buf, take);
          fontUpload.headerBytesReceived += take;
        }
        if (fontUpload.headerBytesReceived == 8) {
          // As a download is checked (FontInstaller::validateFontFile()): a .cpfont's magic, a .ttf's TrueType
          // outlines, an .otf's CFF ones.
          if (!FontDownloadRules::headOk(fontUpload.kind, fontUpload.header, sizeof fontUpload.header)) {
            LOG_ERR("WEB", "Upload does not start as its kind of font file must");
            fontUpload.error = FontDownloadRules::isOutline(fontUpload.kind) ? "Not a TrueType or OpenType font file"
                                                                             : "Not a .cpfont file";
            fontUpload.valid = false;
            fontUpload.file.close();
            return;
          }
          fontUpload.magicChecked = true;
        }
      }

      size_t remaining = up.currentSize;
      const uint8_t* src = up.buf;
      while (remaining > 0) {
        const size_t chunk = fontUpload.buffer.fill(src, remaining);
        src += chunk;
        remaining -= chunk;

        if (fontUpload.buffer.full()) {
          const size_t expected = fontUpload.buffer.size();
          const size_t written = fontUpload.file.write(fontUpload.buffer.data(), expected);
          fontUpload.bytesWritten += written;
          if (written != expected) {
            LOG_ERR("WEB", "Failed writing uploaded font chunk (%u/%u bytes)", static_cast<unsigned>(written),
                    static_cast<unsigned>(expected));
            fontUpload.error = "Could not write to the SD card";
            fontUpload.valid = false;
            fontUpload.file.close();
            return;
          }
          fontUpload.buffer.clear();
          HalSystem::feedWatchdog();
        }
      }
      break;
    }

    case UPLOAD_FILE_END: {
      // As in handleUpload(): a cancel on the last chunk still reaches END, with ABORTED straight
      // after, so installing the font here would keep the font of an aborted upload.
      if (!server->client().connected()) break;
      if (fontUpload.valid && !fontUpload.magicChecked) {
        LOG_ERR("WEB", "Invalid font upload: header not fully received");
        fontUpload.error = "The file is too short to be a font";
        fontUpload.valid = false;
      }
      if (fontUpload.valid && fontUpload.buffer.size() > 0) {
        const size_t expected = fontUpload.buffer.size();
        const size_t written = fontUpload.file.write(fontUpload.buffer.data(), expected);
        fontUpload.bytesWritten += written;
        if (written != expected) {
          LOG_ERR("WEB", "Failed flushing uploaded font chunk (%u/%u bytes)", static_cast<unsigned>(written),
                  static_cast<unsigned>(expected));
          fontUpload.error = "Could not write to the SD card";
          fontUpload.valid = false;
        }
        fontUpload.buffer.clear();
      }
      if (fontUpload.valid && FontDownloadRules::isOutline(fontUpload.kind)) {
        // finishUploadPart() in two steps, so the whole part is read as discovery will read it before it replaces a
        // file of its name: one the engine cannot draw would leave the family without that style, or unlisted.
        const std::string partPath = fontUpload.filePath + UPLOAD_PART_SUFFIX;
        if (!fontUpload.file.close()) {
          fontUpload.error = "Could not write to the SD card";
          fontUpload.valid = false;
        } else if (!SdCardFontRegistry::drawsOutlineFile(partPath.c_str())) {
          LOG_ERR("WEB", "Uploaded font is not one the engine draws: %s", fontUpload.filePath.c_str());
          fontUpload.error =
              "Not a font the reader can draw: a variable CFF2 font, or one without a Unicode character map";
          fontUpload.valid = false;
        } else if (!FileReplace::replace(partPath.c_str(), fontUpload.filePath.c_str())) {
          fontUpload.error = "Could not write to the SD card";
          fontUpload.valid = false;
        }
      } else if (fontUpload.valid && !finishUploadPart(fontUpload.file, fontUpload.filePath.c_str())) {
        LOG_ERR("WEB", "Failed to install uploaded font: %s", fontUpload.filePath.c_str());
        fontUpload.error = "Could not write to the SD card";
        fontUpload.valid = false;
      }
      if (!fontUpload.valid) discardFontUploadPart();

      fontUpload.buffer.release();
      LOG_DBG("WEB", "Font upload end: valid=%d, %zu bytes", fontUpload.valid, fontUpload.bytesWritten);
      break;
    }

    case UPLOAD_FILE_ABORTED: {
      discardFontUploadPart();
      fontUpload.valid = false;
      fontUpload.buffer.release();
      LOG_DBG("WEB", "Font upload aborted");
      break;
    }
  }
}

void CrossPointWebServer::handleFontUpload() {
  if (fontUpload.lowMemory) {
    sendLowMemory(server.get());
    return;
  }
  JsonDocument res;
  res["ok"] = fontUpload.valid;
  if (fontUpload.valid) {
    FontInstaller installer(sdFontSystem.registry());
    installer.refreshRegistry();
    // Whether the reader lists the family now: a TrueType family too large for the font area is on the card but not
    // listed (FontInstaller::installedButNotListed()). Under its folder's spelling, which FAT matched whatever the
    // case.
    const auto& families = sdFontSystem.registry().getFamilies();
    res["listed"] = std::any_of(families.begin(), families.end(), [this](const SdCardFontFamilyInfo& family) {
      return strcasecmp(family.name.c_str(), fontUpload.familyName.c_str()) == 0;
    });
    LOG_DBG("WEB", "Font upload complete: %s", fontUpload.filePath.c_str());
  } else {
    res["error"] = fontUpload.error ? fontUpload.error : "Invalid font file";
  }
  sendJson(server.get(), fontUpload.valid ? 200 : 400, res);
}

void CrossPointWebServer::handleFontDelete() {
  String body = server->arg("plain");
  JsonDocument doc;
  DeserializationError err = JsonText::parse(doc, body);

  if (err || !doc["family"].is<const char*>()) {
    server->send(400, "application/json", "{\"error\":\"Invalid request\"}");
    return;
  }

  const char* familyName = doc["family"];
  if (doc["pack"].as<bool>()) {
    deletePack(familyName);
    return;
  }
  FontInstaller installer(sdFontSystem.registry());
  auto result = installer.deleteFamily(familyName);

  if (result == FontInstaller::Error::OK) {
    installer.refreshRegistry();
    server->send(200, "application/json", "{\"ok\":true}");
    LOG_DBG("WEB", "Deleted font family: %s", familyName);
  } else {
    server->send(500, "application/json", "{\"error\":\"Delete failed\"}");
    LOG_ERR("WEB", "Failed to delete font family: %s", familyName);
  }
}

// A language or hyphenation pack, deleted as the reader's Font Manager deletes it (FontInstaller::deletePack()). Its
// files are known from the catalog alone, so the manifest is fetched as for a download.
void CrossPointWebServer::deletePack(const char* name) {
  if (rejectIfLowMemory(server.get())) return;
  FontInstaller installer(sdFontSystem.registry());
  FontCatalog families;
  std::string baseUrl;
  if (!fetchCatalogOrAnswer(server.get(), installer, families, baseUrl)) return;
  for (size_t i = 0; i < families.count(); i++) {
    if (strcmp(name, families.name(i)) != 0 || !families.pack(i)) continue;
    if (FontInstaller::deletePack(families, i) != FontInstaller::Error::OK) {
      server->send(500, "application/json", "{\"ok\":false,\"error\":\"Delete failed\"}");
      return;
    }
    LOG_DBG("WEB", "Deleted pack: %s", name);
    server->send(200, "application/json", "{\"ok\":true}");
    return;
  }
  server->send(404, "application/json", "{\"ok\":false,\"error\":\"Pack not found in manifest\"}");
}

// ---- Wi-Fi Credentials API ----

void CrossPointWebServer::handleGetWifiNetworks() const {
  const auto& credentials = WIFI_STORE.getCredentials();
  const std::string& lastConnectedSsid = WIFI_STORE.getLastConnectedSsid();

  // Stream JSON array incrementally to avoid allocating the full response in memory
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedJsonArray out(server.get());

  char output[320];
  constexpr size_t outputSize = sizeof(output);
  JsonDocument doc;

  for (size_t i = 0; i < credentials.size(); i++) {
    doc.clear();
    doc["index"] = i;
    doc["ssid"] = credentials[i].ssid;
    // Never expose Wi-Fi passwords over the API — only indicate whether one is set
    doc["hasPassword"] = !credentials[i].password.empty();
    doc["isLastConnected"] = credentials[i].ssid == lastConnectedSsid;

    const size_t written = JsonText::write(doc, output, outputSize);
    if (written >= outputSize) continue;

    out.addEntry(output, written);
  }

  out.finish();
  LOG_DBG("WEB", "Served Wi-Fi credentials API (%zu network(s))", credentials.size());
}

void CrossPointWebServer::handlePostWifiNetwork() {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }

  const String body = server->arg("plain");
  JsonDocument doc;
  const DeserializationError err = JsonText::parse(doc, body);
  if (err) {
    server->send(400, "text/plain", String("Invalid JSON: ") + err.c_str());
    return;
  }

  std::string ssid = doc["ssid"] | std::string("");
  if (ssid.empty()) {
    server->send(400, "text/plain", "SSID is required");
    return;
  }

  // The password field is optional in the JSON payload. When absent (vs. present but empty), an
  // update keeps the existing password if it keeps the SSID (WifiNetworkEdit). Empty passwords are
  // valid for open networks.
  bool hasPasswordField = doc["password"].is<const char*>() || doc["password"].is<std::string>();
  std::string password = doc["password"] | std::string("");

  if (doc["index"].is<int>()) {
    int idx = doc["index"].as<int>();
    const auto& credentials = WIFI_STORE.getCredentials();
    if (idx < 0 || idx >= static_cast<int>(credentials.size())) {
      server->send(400, "text/plain", "Invalid network index");
      return;
    }

    const std::string oldSsid = credentials[static_cast<size_t>(idx)].ssid;
    const std::string& storedPassword = credentials[static_cast<size_t>(idx)].password;
    if (!hasPasswordField && oldSsid != ssid && !storedPassword.empty()) {
      LOG_INF("WEB", "Wi-Fi network %d renamed, stored password dropped", idx);
    }
    password = WifiNetworkEdit::password(oldSsid, storedPassword, ssid,
                                         hasPasswordField ? std::optional<std::string>(password) : std::nullopt);

    bool ok = true;
    if (oldSsid != ssid) {
      ok = WIFI_STORE.removeCredential(oldSsid) && WIFI_STORE.addCredential(ssid, password);
    } else {
      ok = WIFI_STORE.addCredential(ssid, password);
    }

    // The entry is there and an edit makes no new one, so a failure is a failed save.
    if (!ok) {
      server->send(500, "text/plain", "Failed to update Wi-Fi network");
      return;
    }

    LOG_DBG("WEB", "Updated Wi-Fi network at index %d (SSID: %s)", idx, ssid.c_str());
  } else {
    // A full list apart: addCredential() refusing a network with room is a failed save, which was
    // reported as the limit.
    if (!WIFI_STORE.hasRoomFor(ssid)) {
      server->send(400, "text/plain", "Cannot add network (limit reached)");
      return;
    }
    if (!WIFI_STORE.addCredential(ssid, password)) {
      server->send(500, "text/plain", "Failed to save Wi-Fi network");
      return;
    }
    LOG_DBG("WEB", "Added Wi-Fi network: %s", ssid.c_str());
  }

  server->send(200, "text/plain", "OK");
}

// Uses POST (not HTTP DELETE) because ESP32 WebServer doesn't support DELETE with body.
void CrossPointWebServer::handleDeleteWifiNetwork() {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }

  const String body = server->arg("plain");
  JsonDocument doc;
  const DeserializationError err = JsonText::parse(doc, body);
  if (err) {
    server->send(400, "text/plain", String("Invalid JSON: ") + err.c_str());
    return;
  }

  if (!doc["index"].is<int>()) {
    server->send(400, "text/plain", "Missing index");
    return;
  }

  int idx = doc["index"].as<int>();
  const auto& credentials = WIFI_STORE.getCredentials();
  if (idx < 0 || idx >= static_cast<int>(credentials.size())) {
    server->send(400, "text/plain", "Invalid network index");
    return;
  }

  const std::string ssid = credentials[static_cast<size_t>(idx)].ssid;
  if (!WIFI_STORE.removeCredential(ssid)) {  // found by index, so a failed save
    server->send(500, "text/plain", "Failed to delete Wi-Fi network");
    return;
  }

  LOG_DBG("WEB", "Deleted Wi-Fi network at index %d (SSID: %s)", idx, ssid.c_str());
  server->send(200, "text/plain", "OK");
}

// ---- OPDS Server API ----

void CrossPointWebServer::handleGetOpdsServers() const {
  const auto& servers = OPDS_STORE.getServers();

  // Stream JSON array incrementally to avoid allocating the full response in memory
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedJsonArray out(server.get());

  char output[512];
  constexpr size_t outputSize = sizeof(output);
  JsonDocument doc;

  for (size_t i = 0; i < servers.size(); i++) {
    doc.clear();
    doc["index"] = i;
    doc["name"] = servers[i].name;
    doc["url"] = servers[i].url;
    doc["username"] = servers[i].username;
    // Never expose passwords over the API — only indicate whether one is set
    doc["hasPassword"] = !servers[i].password.empty();

    const size_t written = JsonText::write(doc, output, outputSize);
    if (written >= outputSize) continue;

    out.addEntry(output, written);
  }

  out.finish();
  LOG_DBG("WEB", "Served OPDS servers API (%zu servers)", servers.size());
}

void CrossPointWebServer::handlePostOpdsServer() {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }

  const String body = server->arg("plain");
  JsonDocument doc;
  const DeserializationError err = JsonText::parse(doc, body);
  if (err) {
    server->send(400, "text/plain", String("Invalid JSON: ") + err.c_str());
    return;
  }

  const std::string name = doc["name"] | std::string("");
  const std::string rawUrl = doc["url"] | std::string("");
  const std::string username = doc["username"] | std::string("");

  // The password field is optional in the JSON payload. When absent (vs. present but empty),
  // we preserve the existing password — the web UI omits it when the user hasn't changed it.
  bool hasPasswordField = doc["password"].is<const char*>() || doc["password"].is<std::string>();
  std::string password = doc["password"] | std::string("");

  const auto normalizedUrl = OpdsServerValidation::normalizeUrl(rawUrl);
  if (!normalizedUrl) {
    server->send(400, "text/plain", "Invalid URL");
    return;
  }
  if (name.size() > OpdsServerStore::MAX_NAME_LENGTH) {
    server->send(400, "text/plain", "Server name too long");
    return;
  }
  if (normalizedUrl->size() > OpdsServerStore::MAX_URL_LENGTH) {
    server->send(400, "text/plain", "URL too long");
    return;
  }
  if (username.size() > OpdsServerStore::MAX_USERNAME_LENGTH) {
    server->send(400, "text/plain", "Username too long");
    return;
  }

  OpdsServer opdsServer;
  opdsServer.name = name;
  opdsServer.url = *normalizedUrl;
  opdsServer.username = username;

  if (doc["index"].is<int>()) {
    int idx = doc["index"].as<int>();
    if (idx < 0 || idx >= static_cast<int>(OPDS_STORE.getCount())) {
      server->send(400, "text/plain", "Invalid server index");
      return;
    }
    // An edit that leaves the password out keeps the stored one, but only on the catalog's own origin:
    // the API never returns a password, so whoever points the entry at another host could not see that
    // the next browse would hand that host the login.
    if (!hasPasswordField) {
      const auto* existing = OPDS_STORE.getServer(static_cast<size_t>(idx));
      if (existing && OpdsLoginScope::reaches(existing->url, opdsServer.url)) {
        password = existing->password;
      } else if (existing && !existing->password.empty()) {
        LOG_INF("WEB", "OPDS server %d moved to another origin, stored password dropped", idx);
      }
    }
    if (password.size() > OpdsServerStore::MAX_PASSWORD_LENGTH) {
      server->send(400, "text/plain", "Password too long");
      return;
    }
    opdsServer.password = password;
    if (!OPDS_STORE.updateServer(static_cast<size_t>(idx), opdsServer)) {
      server->send(500, "text/plain", "Failed to save server");
      return;
    }
    LOG_DBG("WEB", "Updated OPDS server at index %d", idx);
  } else {
    if (OPDS_STORE.getCount() >= OpdsServerStore::MAX_SERVERS) {
      server->send(400, "text/plain", "Cannot add server (limit reached)");
      return;
    }
    if (password.size() > OpdsServerStore::MAX_PASSWORD_LENGTH) {
      server->send(400, "text/plain", "Password too long");
      return;
    }
    opdsServer.password = password;
    const auto insertedIndex = OPDS_STORE.addServer(opdsServer);
    if (!insertedIndex) {
      server->send(500, "text/plain", "Failed to save server");
      return;
    }
    LOG_DBG("WEB", "Added new OPDS server at index %zu: %s", *insertedIndex, opdsServer.name.c_str());
  }

  server->send(200, "text/plain", "OK");
}

// Uses POST (not HTTP DELETE) because ESP32 WebServer doesn't support DELETE with body.
void CrossPointWebServer::handleDeleteOpdsServer() {
  if (!server->hasArg("plain")) {
    server->send(400, "text/plain", "Missing JSON body");
    return;
  }

  const String body = server->arg("plain");
  JsonDocument doc;
  const DeserializationError err = JsonText::parse(doc, body);
  if (err) {
    server->send(400, "text/plain", String("Invalid JSON: ") + err.c_str());
    return;
  }

  if (!doc["index"].is<int>()) {
    server->send(400, "text/plain", "Missing index");
    return;
  }

  int idx = doc["index"].as<int>();
  if (idx < 0 || idx >= static_cast<int>(OPDS_STORE.getCount())) {
    server->send(400, "text/plain", "Invalid server index");
    return;
  }

  if (!OPDS_STORE.removeServer(static_cast<size_t>(idx))) {
    server->send(500, "text/plain", "Failed to delete server");
    return;
  }
  LOG_DBG("WEB", "Deleted OPDS server at index %d", idx);
  server->send(200, "text/plain", "OK");
}

// GET /api/plugins -> [{"name","title","mount","description","version","requires","allowedHosts",
//                       "root","disabled"}, ...]
// Only folders carrying a plugin.js are listed, since the pages' whole job is
// to load that file; manifest.json supplies the label, mount point and what the
// Plugins page shows about it. The pages skip a disabled plugin; the Plugins
// page lists it with the rest.
// Streamed rather than assembled: a JsonDocument holding every entry plus a
// manifest string each would be the largest allocation on this path.
void CrossPointWebServer::handlePluginList() const {
  if (rejectIfLowMemory(server.get())) return;

  // An entry with a description and a host list can pass 1 KB; on the heap, not the stack.
  constexpr size_t kEntryBytes = 1536;
  auto output = makeUniqueNoThrow<char[]>(kEntryBytes);
  if (!output) {
    server->send(500, "application/json", "{\"error\":\"OOM\"}");
    return;
  }

  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  ChunkedJsonArray out(server.get());

  JsonDocument doc;
  size_t listed = 0;

  for (const auto& e : PluginLocations::scanPlugins()) {
    if (!e.hasPluginJs && !e.hasDeviceJson) continue;

    doc.clear();
    doc["name"] = e.name;
    doc["title"] = e.name;      // manifest overrides below
    doc["mount"] = "settings";  // default page
    doc["root"] = e.root;
    doc["disabled"] = e.disabled;
    // What it has: a web part the pages load (plugin.js), and a catalog manifest the Plugins page runs (device.json).
    doc["web"] = e.hasPluginJs;
    doc["device"] = e.hasDeviceJson;

    std::string manifest;
    if (e.hasManifest &&
        Storage.readFileToString("WEB", e.dir + "/manifest.json", PLUGIN_MANIFEST_MAX_BYTES, manifest)) {
      JsonDocument m;
      if (JsonText::parse(m, manifest) == DeserializationError::Ok) {
        if (m["title"].is<const char*>()) doc["title"] = m["title"];
        if (m["mount"].is<const char*>()) doc["mount"] = m["mount"];
        if (m["description"].is<const char*>()) doc["description"] = m["description"];
        if (m["version"].is<const char*>()) doc["version"] = m["version"];
        // The page refuses a plugin whose required capabilities it lacks (missingCapabilities() in
        // PluginHost.js.inc), which it can only do if the list says what those are.
        if (m["requires"].is<JsonArrayConst>()) doc["requires"] = m["requires"];
        // Shown on the Plugins page, so who a plugin can reach is visible before it is used.
        if (m["allowedHosts"].is<JsonArrayConst>()) doc["allowedHosts"] = m["allowedHosts"];
      } else {
        LOG_DBG("WEB", "Plugin %s: unparseable manifest.json", e.name.c_str());
      }
    }

    // The hosts its device events were refused for, which the Plugins page offers to Allow or Dismiss.
    const std::string wanted = e.hasDeviceJson ? PluginReach::loadWanted(e.dir) : std::string();
    std::string_view wants[PluginHosts::kMaxWanted];
    const size_t wantCount = PluginHosts::wantedHosts(wanted, wants);
    if (wantCount > 0) {
      JsonArray list = doc["wants"].to<JsonArray>();
      for (size_t i = 0; i < wantCount; i++) list.add(std::string(wants[i]));
    }

    size_t written = JsonText::write(doc, output.get(), kEntryBytes);
    if (written >= kEntryBytes && wantCount > 0) {
      // Listed without its requests rather than not at all.
      doc.remove("wants");
      written = JsonText::write(doc, output.get(), kEntryBytes);
    }
    if (written >= kEntryBytes) {
      LOG_DBG("WEB", "Plugin %s: entry too long, skipped", e.name.c_str());
      continue;
    }
    out.addEntry(output.get(), written);
    listed++;
  }

  out.finish();
  // Logged even when empty: "no plugins" and "the page never asked" look
  // identical from the outside otherwise.
  LOG_DBG("WEB", "Served plugin list (%u plugins)", static_cast<unsigned>(listed));
}

// GET /plugin?name=<plugin>&file=<file> -> that file from the plugin's folder.
// Both components are validated as single path segments, so a request cannot
// reach outside the folder findPluginDir resolved.
void CrossPointWebServer::handlePluginFile() const {
  // Streaming claims a 4KB chunk buffer, same as /download.
  if (rejectIfLowMemory(server.get())) return;

  const String name = server->arg("name");
  const String file = server->arg("file");
  if (!isSafePathComponent(name) || !isSafePathComponent(file)) {
    server->send(400, "text/plain", "Bad plugin path");
    return;
  }

  const std::string pluginDir = PluginLocations::findPluginDir(name.c_str());
  if (pluginDir.empty()) {
    LOG_DBG("WEB", "Plugin not found in any root: %s", name.c_str());
    server->send(404, "text/plain", "Plugin not found");
    return;
  }

  const std::string path = pluginDir + "/" + file.c_str();
  FsFile f = Storage.open(path.c_str());
  if (!f || !f.isOpen() || f.isDirectory()) {
    if (f) f.close();
    LOG_DBG("WEB", "Plugin file not found: %s", path.c_str());
    server->send(404, "text/plain", "File not found");
    return;
  }
  LOG_DBG("WEB", "Serving plugin file: %s (%u bytes)", path.c_str(), static_cast<unsigned>(f.size()));

  server->setContentLength(f.size());
  server->send(200, pluginContentType(file), "");

  NetworkClient client = server->client();
  const bool ok = HttpFileStreamer::streamFileToClient(f, client);
  client.clear();
  f.close();
  if (!ok) {
    LOG_DBG("WEB", "Plugin file streaming interrupted: %s/%s", name.c_str(), file.c_str());
  }
}

// GET /api/relay?plugin=<name>&url=<url>
//
// Fetches a URL the browser cannot reach itself. A page served from this device
// may not read a cross-origin response unless the remote sends CORS headers, and
// most do not; the device is not a browser and has no such restriction, so it
// fetches on the page's behalf and answers same-origin.
//
// That is a real capability, so it is fenced: GET only, and only to hosts the
// calling plugin declares in its own manifest. A redirect is followed only to a
// host the manifest allows too, and one elsewhere fails the request: otherwise an
// allowed host could 302 anywhere and the host actually fetched would never have
// been checked, which is how upstream's version could be bypassed. (Handing the
// 3xx back for the plugin to follow could not work: a page's fetch() follows
// redirects itself.)
//
// The body is streamed straight through rather than buffered: during a web
// session the heap has around 110KB free with a ~53KB largest block, and a
// single cover image can exceed that on its own.
void CrossPointWebServer::handleRelay() {
  if (rejectIfLowMemory(server.get())) return;

  const String plugin = server->arg("plugin");
  const String urlArg = server->arg("url");
  const std::string url = urlArg.c_str();

  if (!isSafePathComponent(plugin) || url.empty()) {
    server->send(400, "application/json", "{\"error\":\"missing plugin or url\"}");
    return;
  }
  // Only http(s): the client speaks nothing else, and this keeps the scheme out
  // of the allowlist's business.
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
    server->send(400, "application/json", "{\"error\":\"only http(s) urls\"}");
    return;
  }
  PluginHosts::Reach reach;
  if (!requireReachable(server.get(), "Relay", plugin, url, reach)) return;

  LOG_DBG("WEB", "Relay %s -> %s", plugin.c_str(), url.c_str());

  bool headerSent = false;
  bool overLimit = false;
  size_t total = 0;
  std::string refusedHost;

  const bool ok = HttpDownloader::fetchUrl(
      url,
      [&](const uint8_t* data, size_t len) {
        if (total + len > MAX_RELAY_BYTES) {
          overLimit = true;
          return false;  // aborts the transfer
        }
        if (!headerSent) {
          // Content type is not forwarded - HttpDownloader does not surface response
          // headers - so the caller infers it from what it asked for.
          server->setContentLength(CONTENT_LENGTH_UNKNOWN);
          server->send(200, "application/octet-stream", "");
          headerSent = true;
        }
        HalSystem::feedWatchdog();
        server->sendContent(reinterpret_cast<const char*>(data), len);
        total += len;
        return true;
      },
      false, "", "", redirectsWithinAllowlist(plugin, reach, &refusedHost));

  // cppcheck-suppress knownConditionTrueFalse ; the redirect filter sets refusedHost through its pointer
  if (!headerSent && !refusedHost.empty()) {
    sendRefusedHost(server.get(), refusedHost);
    return;
  }
  if (!headerSent) {
    server->send(502, "application/json", "{\"error\":\"fetch failed\"}");
    return;
  }
  if (!ok || overLimit) {
    LOG_ERR("WEB", "Relay truncated after %u bytes%s: %s", static_cast<unsigned>(total),
            overLimit ? " (size limit)" : "", url.c_str());
    // No final chunk: with one, the browser takes what arrived for the whole body. From
    // crosspoint-reader #4289 (Arthur Tazhitdinov).
    server->client().stop();
    return;
  }
  server->sendContent("");  // terminate the chunked response
  LOG_DBG("WEB", "Relay served %u bytes", static_cast<unsigned>(total));
}

// POST /api/relay  {plugin, method, url, headers, body}  (application/json)
//
// The relay's second form, upstream crosspoint-reader's contract (#3114, Justin Mitchell; streaming #4286 and #4289
// by Arthur Tazhitdinov), so plugins written for upstream run: any method PluginRelay allows, the caller's headers
// and body, and the answer's status in X-Relay-Status, its headers in X-Relay-Headers (a JSON list of [name, value]
// pairs) and its body streamed. A 3xx comes back as it is, not followed. Unlike upstream, the host must still be one
// the plugin may reach (requireReachable(): its manifest, or the user's approval), a request carrying headers or a
// body, or one that is not a GET or HEAD, is a credentialed one (TLS verified, no fallback:
// crosspoint::requestCarriesCredentials()), and only an application/json POST is taken (requireJsonBody()).
void CrossPointWebServer::handleRelayPost() {
  if (rejectIfLowMemory(server.get())) return;
  if (!requireJsonBody(server.get())) return;

  JsonDocument req;
  if (!parsePluginRequest(server.get(), req)) return;
  const String plugin = req["plugin"] | "";
  const std::string url = req["url"] | "";
  const std::string method = upperAscii(req["method"] | "GET");
  // Sent from the document's own copy, which is therefore kept until the answer has streamed: a std::string of it was
  // a third block of the body's size beside the server's copy and the document, from the throwing operator new, which
  // aborts when it does not fit (-fno-exceptions); a 20-30 KB WebDAV PUT through the relay asks that of the X3's heap.
  const std::string_view body = req["body"] | "";

  if (!isSafePathComponent(plugin) || url.empty()) {
    server->send(400, "application/json", "{\"error\":\"missing plugin or url\"}");
    return;
  }
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
    server->send(400, "application/json", "{\"error\":\"only http(s) urls\"}");
    return;
  }
  if (!PluginRelay::methodAllowed(method)) {
    server->send(400, "application/json", "{\"error\":\"method not allowed\"}");
    return;
  }
  HttpDownloader::Headers headers;
  if (!parseRelayHeaders(req["headers"], headers)) {
    server->send(400, "application/json", "{\"error\":\"header not allowed\"}");
    return;
  }
  PluginHosts::Reach reach;
  if (!requireReachable(server.get(), "Relay", plugin, url, reach)) return;
  LOG_DBG("WEB", "Relay %s %s -> %s", plugin.c_str(), method.c_str(), url.c_str());

  // Bounded: the list rides in one header of this response.
  PluginRelay::HeaderList responseHeaders(3072);
  bool headerSent = false;
  bool overLimit = false;
  size_t total = 0;
  int status = 0;
  const auto sendHead = [&]() {
    server->sendHeader("X-Relay-Status", String(status));
    server->sendHeader("X-Relay-Headers", responseHeaders.json().c_str());
    server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    server->send(200, "application/octet-stream", "");
    headerSent = true;
  };
  const int rc = HttpDownloader::request(
      method.c_str(), url, headers, body,
      [&](const std::string& name, const std::string& value) { responseHeaders.add(name, value); },
      [&](const int answerStatus, const uint8_t* data, const size_t len) {
        if (total + len > MAX_RELAY_BYTES) {
          overLimit = true;
          return false;
        }
        if (!headerSent) {
          status = answerStatus;
          sendHead();
        }
        HalSystem::feedWatchdog();
        server->sendContent(reinterpret_cast<const char*>(data), len);
        total += len;
        return true;
      },
      HttpDownloader::TlsPolicy::VerifiedThenUnverified);

  if (responseHeaders.dropped() > 0) {
    LOG_DBG("WEB", "Relay left out %u response headers over the size cap",
            static_cast<unsigned>(responseHeaders.dropped()));
  }
  if (!headerSent) {
    if (rc <= 0) {
      LOG_ERR("WEB", "Relay failed (%d): %s", rc, url.c_str());
      server->send(502, "application/json", "{\"error\":\"relay failed\"}");
      return;
    }
    // An answer without a body: a 204, a 3xx, a reply to HEAD.
    status = rc;
    sendHead();
    server->sendContent("");
    return;
  }
  if (rc < 0 || overLimit) {
    LOG_ERR("WEB", "Relay truncated after %u bytes%s: %s", static_cast<unsigned>(total),
            overLimit ? " (size limit)" : "", url.c_str());
    // No final chunk, so the browser does not take what arrived for the whole body (#4289).
    server->client().stop();
    return;
  }
  server->sendContent("");
}

// POST /api/fetch?plugin=<name>&url=<url>&dest=<sd path>, or the same as application/json with headers, method and
// body (upstream's form): download straight to the card, see fetchToSd().
// POST /api/book-key {path, key (base64, 16 or 32 bytes), expires?} -> {ok}: a protected book's
// content key, from the plugin that fulfilled the book, stored wrapped to this device as
// "<path>.key" (BookKey.h). The endpoint of crosspoint-reader PR #3824 (Justin Mitchell); here the
// path must name an EPUB a web request may reach.
void CrossPointWebServer::handleBookKey() {
  if (rejectIfLowMemory(server.get())) return;
  if (!requireJsonBody(server.get())) return;
  JsonDocument req;
  if (JsonText::parse(req, server->arg("plain")) != DeserializationError::Ok) {
    server->send(400, "application/json", "{\"error\":\"invalid JSON\"}");
    return;
  }
  const String path = normalizeWebPath(String(req["path"] | ""));
  const char* keyB64 = req["key"] | "";
  // The loan's end in epoch seconds, absent or 0 for none. A value that is not a whole number is refused: read as
  // 0, it would store a key that never ends.
  const JsonVariantConst expiresField = req["expires"];
  const bool expiresValid = expiresField.isNull() || expiresField.is<int64_t>();
  const int64_t expires = expiresValid && !expiresField.isNull() ? expiresField.as<int64_t>() : 0;
  // Base64_Decode wants room for every 4 characters' 3 bytes, padding included.
  uint8_t key[bookkey::MAX_KEY_LEN + 3];
  word32 keyLen = sizeof(key);
  const bool decoded =
      Base64_Decode(reinterpret_cast<const byte*>(keyB64), static_cast<word32>(strlen(keyB64)), key, &keyLen) == 0;
  if (path.isEmpty() || !FsHelpers::checkFileExtension(path, ".epub") ||
      isProtectedWebPath(path, Target::Item, false) || !decoded || (keyLen != 16 && keyLen != 32) || !expiresValid ||
      expires < 0) {
    memset(key, 0, sizeof(key));
    server->send(400, "application/json", "{\"error\":\"bad path/key\"}");
    return;
  }
  const bool stored = bookkey::write(path.c_str(), key, keyLen, expires);
  memset(key, 0, sizeof(key));
  if (!stored) {
    server->send(500, "application/json", "{\"error\":\"cannot store key\"}");
    return;
  }
  LOG_INF("WEB", "Stored the content key of %s", path.c_str());
  server->send(200, "application/json", "{\"ok\":true}");
}

namespace {

// Crypto inputs are keys, certificates and PKCS#12 bundles, a few KB: the cap keeps a client on the network from
// making the device hold more.
constexpr size_t MAX_CRYPTO_FIELD = 64u * 1024u;
// The largest block an RSA or PKCS#12 op is started with: WolfsslCrypto keeps its RsaKey (~8.4 KB, its own comment)
// on the heap, beside the math's temporaries.
constexpr uint32_t MIN_HEAP_FOR_CRYPTO = 16u * 1024u;
// RSA output up to a 4096-bit modulus.
constexpr size_t MAX_RSA_BYTES = 512;

struct CryptoBytes {
  std::unique_ptr<uint8_t[]> data;
  size_t size = 0;
  // Never null, so an empty field is still a valid zero-length input.
  const uint8_t* ptr() const {
    static constexpr uint8_t kEmpty = 0;
    return data ? data.get() : &kEmpty;
  }
};

// A base64 field of a crypto request. False only when the heap had no room; a missing, oversized or malformed field
// decodes to nothing, and the op then refuses it.
bool decodeCryptoField(const JsonDocument& req, const char* field, CryptoBytes* out) {
  const char* value = req[field] | "";
  const size_t len = strlen(value);
  if (len == 0 || len > MAX_CRYPTO_FIELD) return true;
  word32 cap = static_cast<word32>(len * 3 / 4 + 3);
  out->data = makeUniqueNoThrow<uint8_t[]>(cap);
  if (!out->data) return false;
  if (Base64_Decode(reinterpret_cast<const byte*>(value), static_cast<word32>(len), out->data.get(), &cap) != 0) {
    out->data.reset();
    return true;
  }
  out->size = cap;
  return true;
}

}  // namespace

// POST /api/crypto {op, ...base64 fields} -> {data} | {public, private} | {key, cert}, or {error}: the crypto a
// plugin's page needs and cannot do itself, as SubtleCrypto exists only in a secure context and the reader serves
// http://. The Plugin Hub's protected-content (Adobe ADEPT activation and fulfilment, the way to Libby and Onleihe
// loans) uses every op. Stateless: keys come in the request and go out in the reply. A failed op answers 200 with
// {error}, as upstream's does; no room on the heap answers 503.
//   random {len}               sha1, sha256 {data}             aesenc, aesdec {key, iv, data}: AES-128-CBC, aesenc
//   rsadec {private, data}     raw m^d with a PKCS#8 key        pads PKCS#7, aesdec returns the raw blocks
//   sign {private, hash}       PKCS#1 type 1 over a 20-byte hash    keygen: RSA-1024, SPKI and PKCS#8
//   pubencrypt {cert, data}    PKCS#1 v1.5 to a certificate's key   pkcs12 {data, password} -> {key, cert}
// Upstream's endpoint and ops, from crosspoint-reader PR #3114 (Justin Mitchell), on the Free-Ink SDK's WolfsslCrypto
// (lib/PluginCrypto).
void CrossPointWebServer::handleCrypto() {
  if (rejectIfLowMemory(server.get(), MIN_HEAP_FOR_CRYPTO)) return;
  if (!requireJsonBody(server.get())) return;
  JsonDocument req;
  if (JsonText::parse(req, server->arg("plain")) != DeserializationError::Ok) {
    server->send(400, "application/json", "{\"error\":\"invalid JSON\"}");
    return;
  }
  const std::string op = req["op"] | "";
  const auto sendOom = [this](const char* what) {
    LOG_ERR("WEB", "OOM: crypto %s", what);
    sendLowMemory(server.get());
  };

  JsonDocument resp;
  bool encodeFailed = false;
  const auto setField = [&resp, &encodeFailed](const char* name, const uint8_t* data, const size_t size) {
    const String encoded = base64::encode(data, size);
    if ((size > 0 && encoded.isEmpty()) || encoded == "-FAIL-") {
      encodeFailed = true;
      return;
    }
    resp[name] = encoded;
  };

  freeink::content::WolfsslCrypto c;
  if (op == "random") {
    static constexpr int kMaxRandomBytes = 4096;
    const int n = std::clamp(static_cast<int>(req["len"] | 16), 0, kMaxRandomBytes);
    const auto out = makeUniqueNoThrow<uint8_t[]>(static_cast<size_t>(n) + 1);
    if (!out) return sendOom("random");
    c.randomBytes(out.get(), static_cast<size_t>(n));
    setField("data", out.get(), static_cast<size_t>(n));
  } else if (op == "sha1" || op == "sha256") {
    CryptoBytes d;
    if (!decodeCryptoField(req, "data", &d)) return sendOom("input");
    uint8_t digest[32];
    if (op == "sha1") {
      c.sha1(d.ptr(), d.size, digest);
      setField("data", digest, 20);
    } else {
      c.sha256(d.ptr(), d.size, digest);
      setField("data", digest, 32);
    }
  } else if (op == "aesenc" || op == "aesdec") {
    CryptoBytes key, iv, d;
    if (!decodeCryptoField(req, "key", &key) || !decodeCryptoField(req, "iv", &iv) ||
        !decodeCryptoField(req, "data", &d)) {
      return sendOom("input");
    }
    if (key.size != 16 || iv.size != 16) {
      resp["error"] = "key/iv must be 16 bytes";
    } else if (op == "aesenc") {
      // PKCS#7 inside the output buffer: the SDK's aes128CbcEncrypt pads into a second copy, a std::vector.
      const size_t outSize = (d.size / 16 + 1) * 16;
      const auto out = makeUniqueNoThrow<uint8_t[]>(outSize);
      const auto aes = makeUniqueNoThrow<Aes>();
      if (!out || !aes) return sendOom("AES output");
      memcpy(out.get(), d.ptr(), d.size);
      memset(out.get() + d.size, static_cast<int>(outSize - d.size), outSize - d.size);
      const bool ok = wc_AesInit(aes.get(), nullptr, INVALID_DEVID) == 0 &&
                      wc_AesSetKey(aes.get(), key.ptr(), 16, iv.ptr(), AES_ENCRYPTION) == 0 &&
                      wc_AesCbcEncrypt(aes.get(), out.get(), out.get(), static_cast<word32>(outSize)) == 0;
      wc_AesFree(aes.get());
      if (ok) {
        setField("data", out.get(), outSize);
      } else {
        resp["error"] = "aesenc failed";
      }
    } else if (d.size % 16 != 0) {
      resp["error"] = "data not block-aligned";
    } else {
      const auto out = makeUniqueNoThrow<uint8_t[]>(d.size + 1);
      if (!out) return sendOom("AES output");
      if (c.aes128CbcDecrypt(key.ptr(), iv.ptr(), d.ptr(), d.size, out.get())) {
        setField("data", out.get(), d.size);
      } else {
        resp["error"] = "aesdec failed";
      }
    }
  } else if (op == "rsadec") {
    CryptoBytes priv, d;
    if (!decodeCryptoField(req, "private", &priv) || !decodeCryptoField(req, "data", &d)) return sendOom("input");
    const auto out = makeUniqueNoThrow<uint8_t[]>(MAX_RSA_BYTES);
    if (!out) return sendOom("RSA output");
    const int32_t n = c.rsaPrivateRaw(priv.ptr(), priv.size, d.ptr(), d.size, out.get(), MAX_RSA_BYTES);
    if (n > 0) {
      setField("data", out.get(), static_cast<size_t>(n));
    } else {
      resp["error"] = "rsadec failed";
    }
  } else if (op == "sign") {
    CryptoBytes priv, hash;
    if (!decodeCryptoField(req, "private", &priv) || !decodeCryptoField(req, "hash", &hash)) return sendOom("input");
    uint8_t sig[128];
    if (hash.size != 20) {
      resp["error"] = "hash must be 20 bytes";
    } else if (c.rsaPrivateSignRaw(priv.ptr(), priv.size, hash.ptr(), sig)) {
      setField("data", sig, sizeof(sig));
    } else {
      resp["error"] = "sign failed";
    }
  } else if (op == "keygen") {
    freeink::content::RsaKeyPairDer pair;
    if (c.rsaGenerate(&pair)) {
      setField("public", pair.spki.data(), pair.spki.size());
      setField("private", pair.pkcs8.data(), pair.pkcs8.size());
    } else {
      resp["error"] = "keygen failed: " + c.lastError;
    }
  } else if (op == "pubencrypt") {
    CryptoBytes cert, d;
    if (!decodeCryptoField(req, "cert", &cert) || !decodeCryptoField(req, "data", &d)) return sendOom("input");
    const auto out = makeUniqueNoThrow<uint8_t[]>(MAX_RSA_BYTES);
    if (!out) return sendOom("RSA output");
    size_t outLen = 0;
    if (c.rsaPublicEncrypt(cert.ptr(), cert.size, d.ptr(), d.size, out.get(), MAX_RSA_BYTES, &outLen)) {
      setField("data", out.get(), outLen);
    } else {
      resp["error"] = "pubencrypt failed: " + c.lastError;
    }
  } else if (op == "pkcs12") {
    CryptoBytes bundle;
    if (!decodeCryptoField(req, "data", &bundle)) return sendOom("input");
    const std::string password = req["password"] | "";
    // The decoded bundle no longer needs the request: give its base64 back before the KDF and the certificate parse.
    req.clear();
    // The SDK returns the key and the certificate in std::vectors, whose growth aborts without the room
    // (-fno-exceptions); each is smaller than the bundle they come from.
    if (!heapHasBlockFor(bundle.size)) return sendOom("pkcs12");
    std::vector<uint8_t> key, cert;
    if (bundle.size == 0) {
      resp["error"] = "pkcs12 failed: bundle missing or invalid";
    } else if (c.pkcs12Extract(bundle.ptr(), bundle.size, password, &key, &cert)) {
      setField("key", key.data(), key.size());
      setField("cert", cert.data(), cert.size());
    } else {
      resp["error"] = "pkcs12 failed: " + c.lastError;
    }
  } else {
    resp["error"] = "unknown op";
  }

  if (encodeFailed || resp.overflowed()) return sendOom("response");
  sendJson(server.get(), 200, resp);
}

void CrossPointWebServer::handleFetchToSd() {
  if (rejectIfLowMemory(server.get())) return;
  if (!server->header("Content-Type").startsWith("application/json")) {
    const String plugin = server->arg("plugin");
    fetchToSd(plugin, server->arg("url").c_str(), pluginWriteTarget(plugin, server->arg("dest")), {}, "GET", "");
    return;
  }
  // POST /api/fetch  {plugin, url, dest, headers, method, body}  (application/json)
  //
  // Upstream's form (#4202 by Justin Mitchell added method and body), so plugins written for it run. Its
  // browser-side segments (offset, maxBytes) only work around mobile browsers dropping long requests: the plugin
  // host here makes one call, and the answer reports the whole file.
  JsonDocument req;
  if (!parsePluginRequest(server.get(), req)) return;
  HttpDownloader::Headers headers;
  if (!parseRelayHeaders(req["headers"], headers)) {
    server->send(400, "application/json", "{\"error\":\"header not allowed\"}");
    return;
  }
  const String plugin = req["plugin"] | "";
  const String dest = pluginWriteTarget(plugin, String(req["dest"] | ""));
  const std::string url = req["url"] | "";
  const std::string method = upperAscii(req["method"] | "GET");
  // From the document's own copy, kept until the transfer is done, as the relay sends its body (handleRelayPost()).
  fetchToSd(plugin, url, dest, headers, method, req["body"] | "");
}

// Downloads straight to the card. Doing this through /api/relay plus /upload would move the file twice over WiFi and
// hold all of it in browser memory; for a cover that is merely wasteful, for a book it is prohibitive.
//
// Same fence as the relay - the plugin's allowed hosts, redirects only within them - plus the write target must pass
// pluginWriteTarget(). Headers, a body or a method other than GET make the download a credentialed one (TLS verified,
// no fallback). A GET goes through downloadToFile(), Range chunks on a tight heap included; another method, or a body,
// is sent once and its answer streamed to the file.
void CrossPointWebServer::fetchToSd(const String& plugin, const std::string& url, const String& dest,
                                    const HttpDownloader::Headers& headers, const std::string& method,
                                    const std::string_view body) {
  if (!isSafePathComponent(plugin) || url.empty() || dest.isEmpty()) {
    server->send(400, "application/json", "{\"error\":\"missing plugin, url or dest\"}");
    return;
  }
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
    server->send(400, "application/json", "{\"error\":\"only http(s) urls\"}");
    return;
  }
  if (!PluginRelay::methodAllowed(method) || method == "HEAD") {
    server->send(400, "application/json", "{\"error\":\"method not allowed\"}");
    return;
  }
  PluginHosts::Reach reach;
  if (!requireReachable(server.get(), "Fetch", plugin, url, reach)) return;

  LOG_DBG("WEB", "Fetch %s %s -> %s", method.c_str(), url.c_str(), dest.c_str());
  // The status of the server's answer, 0 or less when none came. A failure reports it (describeFetchFailure).
  int status = 0;
  size_t bytes = 0;
  bool ok = false;
  std::string refusedHost;
  if (method == "GET" && body.empty()) {
    const HttpDownloader::DownloadError result = HttpDownloader::downloadToFile(
        url, dest.c_str(), nullptr, "", "", HttpDownloader::TlsPolicy::VerifiedThenUnverified,
        redirectsWithinAllowlist(plugin, reach, &refusedHost), headers, &status);
    ok = result == HttpDownloader::OK;
    if (ok) {
      HalFile f = Storage.open(dest.c_str());
      if (f) bytes = f.size();
    }
  } else {
    const String temp = dest + ".part";
    FsFile file;
    if (!Storage.openFileForWrite("WEB", temp.c_str(), file)) {
      server->send(500, "application/json", "{\"error\":\"could not create file\"}");
      return;
    }
    bool writeFailed = false;
    status = HttpDownloader::request(
        method.c_str(), url, headers, body, nullptr,
        [&](int, const uint8_t* data, const size_t len) {
          if (file.write(data, len) != len) {
            writeFailed = true;
            return false;
          }
          bytes += len;
          HalSystem::feedWatchdog();
          return true;
        },
        HttpDownloader::TlsPolicy::VerifiedThenUnverified);
    const bool closed = file.close();
    ok = !writeFailed && closed && status >= 200 && status < 300 && FileReplace::replace(temp.c_str(), dest.c_str());
    if (!ok) Storage.remove(temp.c_str());
  }

  // cppcheck-suppress knownConditionTrueFalse ; the redirect filter sets refusedHost through its pointer
  if (!ok && !refusedHost.empty()) {
    sendRefusedHost(server.get(), refusedHost);
    return;
  }
  JsonDocument doc;
  doc["ok"] = ok;
  doc["complete"] = ok;
  doc["status"] = status;
  doc["bytes"] = static_cast<uint32_t>(bytes);
  doc["dest"] = dest.c_str();
  if (!ok) {
    const PluginRelay::FetchFailure failure = PluginRelay::describeFetchFailure(status);
    LOG_ERR("WEB", "Fetch to SD failed (%d): %s", status, url.c_str());
    doc["error"] = failure.error;
    if (failure.unauthorized) doc["unauthorized"] = true;
    sendJson(server.get(), 502, doc);
    return;
  }
  // A downloaded book replaces whatever was cached for that path.
  clearBookCacheIfNeeded(dest, BookCache::Keep::ReadingState);
  sendJson(server.get(), 200, doc);
}

// GET /api/plugins/hosts -> {"<plugin>": ["host", ...]}: the hosts the user approved.
void CrossPointWebServer::handlePluginHostsList() const {
  JsonDocument doc;
  PluginReach::loadApprovals(doc);
  sendJson(server.get(), 200, doc);
}

// POST /api/plugins/hosts  {plugin, host, allow}  (application/json): approve a host for a plugin, or take the
// approval back. {plugin, host, dismiss: true} drops a request its device events made (PluginReach::recordWanted())
// and keeps it from being asked again; an approval answers one. The page asks the user first; the plugin itself never
// calls this.
void CrossPointWebServer::handlePluginHostsSet() const {
  if (!requireJsonBody(server.get())) return;
  JsonDocument req;
  if (JsonText::parse(req, server->arg("plain")) != DeserializationError::Ok) {
    server->send(400, "application/json", "{\"error\":\"invalid JSON\"}");
    return;
  }
  const String plugin = req["plugin"] | "";
  String host = req["host"] | "";
  host.toLowerCase();
  // Absent means approve. Spelled out: cppcheck takes ArduinoJson's `| true` default for a bitwise or
  // (badBitmaskCheck).
  const bool allow = !req["allow"].is<bool>() || req["allow"].as<bool>();
  const bool dismiss = req["dismiss"].is<bool>() && req["dismiss"].as<bool>();
  // An approval holds a host as PluginHosts::urlHost() judges one, or it could never match. One stored by an older
  // firmware may not be, and can still be taken back.
  const bool judgeable = PluginHosts::urlHost("https://" + std::string(host.c_str()) + "/") == host.c_str();
  if (!isSafePathComponent(plugin) || host.isEmpty() || host.length() > 253 || host.indexOf('/') >= 0 ||
      host.indexOf(':') >= 0 || host.indexOf('@') >= 0 || (allow && !dismiss && !judgeable)) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin or host\"}");
    return;
  }
  const std::string dir = PluginLocations::findPluginDir(plugin.c_str());
  if (dir.empty()) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin or host\"}");
    return;
  }
  if (dismiss) {
    if (!PluginReach::settleWanted(dir, host.c_str(), true)) {
      server->send(500, "application/json", "{\"error\":\"could not save\"}");
      return;
    }
    LOG_INF("WEB", "Plugin %s: request for %s dismissed", plugin.c_str(), host.c_str());
    server->send(200, "application/json", "{\"ok\":true}");
    return;
  }
  JsonDocument doc;
  PluginReach::loadApprovals(doc);
  JsonArray hosts =
      doc[plugin.c_str()].is<JsonArray>() ? doc[plugin.c_str()].as<JsonArray>() : doc[plugin.c_str()].to<JsonArray>();
  for (size_t i = hosts.size(); i-- > 0;) {
    if (host == hosts[i].as<const char*>()) hosts.remove(i);
  }
  if (allow) {
    if (hosts.size() >= PluginReach::kMaxApprovalsPerPlugin) {
      server->send(400, "application/json", "{\"error\":\"too many hosts for this plugin\"}");
      return;
    }
    hosts.add(host.c_str());
  }
  if (hosts.size() == 0) doc.remove(plugin.c_str());
  if (!PluginReach::saveApprovals(doc)) {
    server->send(500, "application/json", "{\"error\":\"could not save\"}");
    return;
  }
  // An approval answers the plugin's request for that host, if it made one.
  if (allow && !PluginReach::settleWanted(dir, host.c_str(), false)) {
    LOG_ERR("WEB", "Plugin %s: could not clear its request for %s", plugin.c_str(), host.c_str());
  }
  LOG_INF("WEB", "Plugin %s: host %s %s", plugin.c_str(), host.c_str(), allow ? "approved" : "revoked");
  server->send(200, "application/json", "{\"ok\":true}");
}

// ---- Files that replace a target once whole --------------------------------------------------------

void CrossPointWebServer::StagedUpload::start(const String& target, const size_t maxBytes) {
  if (file) file.close();  // left by a request the client dropped mid-body
  status = 0;
  error = "";
  written = 0;
  cap = maxBytes;
  path = target;
  temp = "";
  if (path.isEmpty()) {
    fail(400, "missing or invalid target");
    return;
  }
  temp = path + ".part";
  if (!Storage.openFileForWrite("WEB", temp.c_str(), file)) {
    temp = "";
    fail(500, "could not create file");
  }
}

void CrossPointWebServer::StagedUpload::fail(const int httpStatus, const char* message) {
  status = httpStatus;
  error = message;
  if (file) file.close();
  if (!temp.isEmpty()) Storage.remove(temp.c_str());
}

void CrossPointWebServer::StagedUpload::feed(const HTTPUpload& up) {
  switch (up.status) {
    case UPLOAD_FILE_START:  // start() handles it, once the caller knows the target
      return;
    case UPLOAD_FILE_WRITE:
      if (status != 0) return;
      if (written + up.currentSize > cap) {
        fail(413, "file too large");
        return;
      }
      if (file.write(up.buf, up.currentSize) != up.currentSize) {
        LOG_ERR("WEB", "staged upload short write at %u B to %s", static_cast<unsigned>(written), temp.c_str());
        fail(500, "short write");
        return;
      }
      written += up.currentSize;
      HalSystem::feedWatchdog();
      return;
    case UPLOAD_FILE_END:
      if (status != 0) return;
      // close() writes the last cached sector and the directory entry: a failure there leaves the
      // file cut short. The file it replaces steps aside until the new one is in its place, and
      // comes back if it cannot be; it used to be removed first.
      if (!file.close()) {
        fail(500, "could not finish writing file");
      } else if (!FileReplace::replace(temp.c_str(), path.c_str())) {
        fail(500, "could not replace file");
      }
      return;
    case UPLOAD_FILE_ABORTED:
      fail(400, "upload interrupted");
      return;
  }
}

bool CrossPointWebServer::StagedUpload::answerFailure(WebServer& server) {
  if (status == 0) return false;
  JsonDocument err;
  err["error"] = error;
  sendJson(&server, status, err);
  return true;
}

// POST /api/plugin-fs?plugin=<name>&path=<sd path>  (multipart: the file)
//
// Writes one small file to the card. /upload already does this, so this exists
// for compatibility with plugins written against the upstream API rather than
// because the web UI needs it - hence the modest cap, which keeps it to the
// small-file job it advertises and leaves bulk transfers to /upload. The body streams through
// stagedUpload, never held whole, so it needs no low-memory gate.
void CrossPointWebServer::handlePluginFs() {
  if (stagedUpload.answerFailure(*server)) return;
  LOG_DBG("WEB", "plugin-fs wrote %u bytes to %s", static_cast<unsigned>(stagedUpload.written),
          stagedUpload.path.c_str());
  clearBookCacheIfNeeded(stagedUpload.path, BookCache::Keep::ReadingState);
  JsonDocument doc;
  doc["ok"] = true;
  doc["path"] = stagedUpload.path.c_str();
  sendJson(server.get(), 200, doc);
}

void CrossPointWebServer::handlePluginFsData() {
  const HTTPUpload& up = server->upload();
  if (up.status == UPLOAD_FILE_START) {
    tolerateUploadStalls(*server);
    const String plugin = server->arg("plugin");
    stagedUpload.start(isSafePathComponent(plugin) ? pluginWriteTarget(plugin, server->arg("path")) : String(),
                       PLUGIN_FS_MAX_BYTES);
    return;
  }
  stagedUpload.feed(up);
}

// ---- The Plugins page ----------------------------------------------------------------------------
//
// The browser does the fetching and unpacking (from a .zip the user picked, or from the catalog on
// GitHub, which allows cross-origin reads); the device only stores what it is sent. An install goes
// into a staging folder file by file and replaces the plugin in one rename, so a half-sent plugin
// never runs.

namespace {

constexpr size_t PLUGIN_FILE_MAX_BYTES = 512u * 1024u;
constexpr char PLUGIN_DISABLED_MARKER[] = "disabled";

std::string pluginInstallDir(const String& name) {
  return std::string(PluginLocations::kInstallRoot) + "/" + name.c_str();
}

std::string pluginStagingDir(const String& name) { return pluginInstallDir(name) + ".new"; }

}  // namespace

void CrossPointWebServer::handlePluginsPage() const { serveBundlePage(web_bundle::PluginsPageHtml); }

// GET /api/book/opf?path=<epub> -> the OPF package document from inside the book, as it is.
//
// What the Details dialog reads a book's own metadata from when no sidecar overrides it. The dialog
// used to download the whole EPUB, often tens of MB over the device's one connection, to read a few
// KB of it in the browser.
void CrossPointWebServer::handleBookOpf() const {
  if (rejectIfLowMemory(server.get())) return;
  const String path = normalizeWebPath(server->arg("path"));
  if (!FsHelpers::hasEpubExtension(path) || isProtectedWebPath(path, Target::Item, hiddenAllowed()) ||
      !Storage.exists(path.c_str())) {
    server->send(404, "application/json", "{\"error\":\"no such EPUB\"}");
    return;
  }
  const Epub epub(path.c_str(), "/.crosspoint");
  std::string opfPath;
  if (!epub.contentOpfPath(&opfPath)) {
    server->send(422, "application/json", "{\"error\":\"no OPF in this EPUB\"}");
    return;
  }
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/oebps-package+xml", "");
  ChunkedResponse out(server.get());
  ChunkedPrint body(out);
  // A failure from here on reaches the page as truncated XML, which it treats as unreadable and
  // falls back to downloading the book.
  if (!epub.readItemContentsToStream(opfPath, body, 1024)) LOG_ERR("WEB", "Reading the OPF of %s failed", path.c_str());
  out.finish();
}

// POST /api/book/replace?path=<book.epub>[&keep=1]  (multipart: the new book)
//
// The File Manager's in-place optimize: it downloads a book, optimizes it in the browser and sends
// it back here. The new file is written beside the book and swapped in only once complete. The
// original stays as <book>.bak - unless a .bak is already there, which then holds the older
// original and is kept. keep=1 means the optimizer left the chapter list as it was: the reading
// position and the bookmarks stay, and only what the new content makes wrong (laid-out chapters,
// indexes, thumbnails) goes. Without it the book starts afresh: its position names a chapter that moved.
//
// A .txt or .md takes the same way back from the page's converter to UTF-8, and always starts afresh.

namespace {

// A book of any size the card holds; the browser cannot send what it could not optimize anyway.
constexpr size_t BOOK_REPLACE_MAX_BYTES = 512u * 1024u * 1024u;

// A plain text book, which the File Manager sends back converted to UTF-8.
bool isTextBook(const String& path) {
  return FsHelpers::hasTxtExtension(path) || FsHelpers::hasMarkdownExtension(path);
}

// The target /api/book/replace accepts: an existing EPUB or text book the web interface may write.
String bookReplaceTarget(const String& rawPath) {
  const String path = pluginWriteTarget(rawPath);
  if (path.isEmpty() || !(FsHelpers::hasEpubExtension(path) || isTextBook(path)) || !Storage.exists(path.c_str())) {
    return "";
  }
  return path;
}

// Everything in the book's cache folder except its reading state (BookCache::isReadingState()).
void dropLayoutCache(const String& bookPath) {
  BookCache::clear(Epub(bookPath.c_str(), "/.crosspoint").getCachePath(), BookCache::Keep::ReadingState);
}

}  // namespace

void CrossPointWebServer::handleBookReplace() {
  const String path = bookReplacePath;  // validated in handleBookReplaceData(); stagedUpload.path is <path>.new
  bookReplacePath = "";
  if (stagedUpload.answerFailure(*server)) return;
  const String fresh = path + ".new";
  const String backup = path + ".bak";
  // The upload wrote <path>.new.part and renamed it to <path>.new; now <path> itself moves.
  const bool keepOlderBackup = Storage.exists(backup.c_str());
  if (keepOlderBackup) {
    // The older original stays the backup. This one steps aside only until the new book is in its
    // place, and comes back if it cannot be; removing it first lost the book when the swap failed.
    if (!FileReplace::replace(fresh.c_str(), path.c_str())) {
      Storage.remove(fresh.c_str());
      server->send(500, "application/json", "{\"error\":\"could not replace the book\"}");
      return;
    }
  } else {
    if (!Storage.rename(path.c_str(), backup.c_str())) {
      Storage.remove(fresh.c_str());
      server->send(500, "application/json", "{\"error\":\"could not set the original aside\"}");
      return;
    }
    if (!Storage.rename(fresh.c_str(), path.c_str())) {
      LOG_ERR("WEB", "Could not swap in %s", fresh.c_str());
      Storage.rename(backup.c_str(), path.c_str());
      server->send(500, "application/json", "{\"error\":\"could not replace the book\"}");
      return;
    }
  }

  // A text's reading state is offsets into its bytes, and those moved: never kept, whatever was asked.
  const bool keep = server->arg("keep") == "1" && !isTextBook(path);
  if (keep) {
    dropLayoutCache(path);
  } else {
    clearBookCacheIfNeeded(path, BookCache::Keep::Nothing);
    GLOBAL_BOOKMARKS.removeBySourcePath(path.c_str());
  }
  LOG_DBG("WEB", "Replaced %s (%u B, %s)", path.c_str(), static_cast<unsigned>(stagedUpload.written),
          keep ? "reading state kept" : "reading state reset");

  JsonDocument doc;
  doc["ok"] = true;
  doc["path"] = path.c_str();
  doc["backup"] = backup.c_str();
  doc["keptOlderBackup"] = keepOlderBackup;
  doc["keptReadingState"] = keep;
  sendJson(server.get(), 200, doc);
}

void CrossPointWebServer::handleBookReplaceData() {
  const HTTPUpload& up = server->upload();
  if (up.status == UPLOAD_FILE_START) {
    tolerateUploadStalls(*server);
    const String target = bookReplaceTarget(server->arg("path"));
    bookReplacePath = target;
    stagedUpload.start(target.isEmpty() ? target : target + ".new", BOOK_REPLACE_MAX_BYTES);
    return;
  }
  stagedUpload.feed(up);
}

void CrossPointWebServer::handlePluginInstallBegin() const {
  const String name = server->arg("name");
  if (!isSafePathComponent(name)) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin name\"}");
    return;
  }
  const std::string staging = pluginStagingDir(name);
  Storage.mkdir(PluginLocations::kInstallRoot);
  if (Storage.exists(staging.c_str())) Storage.removeDir(staging.c_str());  // left by a cut install
  if (!Storage.mkdir(staging.c_str())) {
    server->send(500, "application/json", "{\"error\":\"could not create the staging folder\"}");
    return;
  }
  server->send(200, "application/json", "{\"ok\":true}");
}

void CrossPointWebServer::handlePluginInstallFile() {
  if (stagedUpload.answerFailure(*server)) return;
  LOG_DBG("WEB", "plugin file %s (%u B)", stagedUpload.path.c_str(), static_cast<unsigned>(stagedUpload.written));
  server->send(200, "application/json", "{\"ok\":true}");
}

void CrossPointWebServer::handlePluginInstallFileData() {
  const HTTPUpload& up = server->upload();
  if (up.status == UPLOAD_FILE_START) {
    tolerateUploadStalls(*server);
    // Flat files only: /plugin serves single path components, so a nested one could never load.
    const String name = server->arg("name");
    const String fileName = server->arg("file");
    const std::string staging = pluginStagingDir(name);
    const bool valid = isSafePathComponent(name) && isSafePathComponent(fileName) && Storage.exists(staging.c_str());
    stagedUpload.start(valid ? String((staging + "/" + fileName.c_str()).c_str()) : String(), PLUGIN_FILE_MAX_BYTES);
    return;
  }
  stagedUpload.feed(up);
}

void CrossPointWebServer::handlePluginInstallCommit() const {
  const String name = server->arg("name");
  if (!isSafePathComponent(name)) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin name\"}");
    return;
  }
  const std::string staging = pluginStagingDir(name);
  // A plugin is a web part (plugin.js), upstream's catalog manifest (device.json), or both.
  if (!Storage.exists((staging + "/plugin.js").c_str()) && !Storage.exists((staging + "/device.json").c_str())) {
    server->send(400, "application/json", "{\"error\":\"no plugin.js or device.json was sent\"}");
    return;
  }
  const std::string live = pluginInstallDir(name);
  if ((Storage.exists(live.c_str()) && !Storage.removeDir(live.c_str())) ||
      !Storage.rename(staging.c_str(), live.c_str())) {
    server->send(500, "application/json", "{\"error\":\"could not replace the plugin\"}");
    return;
  }
  LOG_INF("WEB", "Plugin %s installed", name.c_str());
  server->send(200, "application/json", "{\"ok\":true}");
}

// Removes the plugin from every root, so a copy in another root does not take its place.
void CrossPointWebServer::handlePluginRemove() const {
  const String name = server->arg("name");
  if (!isSafePathComponent(name)) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin name\"}");
    return;
  }
  bool removed = false;
  for (const char* root : PluginLocations::kRoots) {
    const std::string dir = std::string(root) + "/" + name.c_str();
    if (!Storage.exists(dir.c_str())) continue;
    if (!Storage.removeDir(dir.c_str())) {
      server->send(500, "application/json", "{\"error\":\"could not remove the plugin\"}");
      return;
    }
    removed = true;
  }
  if (!removed) {
    server->send(404, "application/json", "{\"error\":\"no such plugin\"}");
    return;
  }
  // Its approvals go with it: a later plugin of the same name starts without them.
  JsonDocument hosts;
  PluginReach::loadApprovals(hosts);
  if (hosts[name.c_str()].is<JsonArray>()) {
    hosts.remove(name.c_str());
    if (!PluginReach::saveApprovals(hosts)) LOG_ERR("WEB", "Could not drop the approved hosts of %s", name.c_str());
  }
  LOG_INF("WEB", "Plugin %s removed", name.c_str());
  server->send(200, "application/json", "{\"ok\":true}");
}

// A disabled plugin keeps its folder and carries a "disabled" marker, which /api/plugins reports and
// the pages honour: kept on the card rather than in one browser, so it holds for every browser.
void CrossPointWebServer::handlePluginEnable() const {
  const String name = server->arg("name");
  if (!isSafePathComponent(name)) {
    server->send(400, "application/json", "{\"error\":\"invalid plugin name\"}");
    return;
  }
  const std::string dir = PluginLocations::findPluginDir(name.c_str());
  if (dir.empty()) {
    server->send(404, "application/json", "{\"error\":\"no such plugin\"}");
    return;
  }
  const std::string marker = dir + "/" + PLUGIN_DISABLED_MARKER;
  const bool enable = server->arg("on") != "0";
  bool ok = true;
  if (enable) {
    if (Storage.exists(marker.c_str())) ok = Storage.remove(marker.c_str());
  } else if (!Storage.exists(marker.c_str())) {
    FsFile f;
    ok = Storage.openFileForWrite("WEB", marker.c_str(), f);
    if (ok) f.close();
  }
  if (!ok) {
    server->send(500, "application/json", "{\"error\":\"could not change the plugin\"}");
    return;
  }
  server->send(200, "application/json", "{\"ok\":true}");
}

// WebSocket callback trampoline
void CrossPointWebServer::wsEventCallback(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  if (wsInstance) {
    wsInstance->onWebSocketEvent(num, type, payload, length);
  }
}

// WebSocket event handler for fast binary uploads
// Protocol:
//   1. Client sends TEXT message: "START:<filename>:<size>:<path>"
//   2. Client sends BINARY messages with file data chunks
//   3. Server sends TEXT "PROGRESS:<received>:<total>" after each chunk
//   4. Server sends TEXT "DONE" or "ERROR:<message>" when complete
void CrossPointWebServer::onWebSocketEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_DISCONNECTED:
      LOG_DBG("WS", "Client %u disconnected", num);
      // Only clean up if this is the client that owns the active upload.
      // A new client may have already started a fresh upload before this
      // DISCONNECTED event fires (race condition on quick cancel + retry).
      if (num == wsUploadClientNum && wsUploadInProgress && wsUploadFile) {
        abortWsUpload("WS");
      }
      break;

    case WStype_CONNECTED: {
      LOG_DBG("WS", "Client %u connected", num);
      break;
    }

    case WStype_TEXT: {
      // Parse control messages
      String msg = String(reinterpret_cast<const char*>(payload));
      LOG_DBG("WS", "Text from client %u: %s", num, msg.c_str());

      if (msg.startsWith("START:")) {
        // Reject any START while an upload is already active to prevent
        // leaking the open wsUploadFile handle (owning client re-START included)
        if (wsUploadInProgress) {
          wsServer->sendTXT(num, "ERROR:Upload already in progress");
          break;
        }

        // Parse: START:<filename>:<size>:<path>
        int firstColon = msg.indexOf(':', 6);
        int secondColon = msg.indexOf(':', firstColon + 1);

        if (firstColon > 0 && secondColon > 0) {
          wsUploadFileName = msg.substring(6, firstColon);
          String sizeToken = msg.substring(firstColon + 1, secondColon);
          bool sizeValid = sizeToken.length() > 0;
          int digitStart = (sizeValid && sizeToken[0] == '+') ? 1 : 0;
          if (digitStart > 0 && sizeToken.length() < 2) sizeValid = false;
          for (int i = digitStart; i < (int)sizeToken.length() && sizeValid; i++) {
            if (!isdigit((unsigned char)sizeToken[i])) sizeValid = false;
          }
          if (!sizeValid) {
            LOG_DBG("WS", "START rejected: invalid size token '%s'", sizeToken.c_str());
            wsServer->sendTXT(num, "ERROR:Invalid START format");
            return;
          }
          wsUploadSize = sizeToken.toInt();
          wsUploadPath = msg.substring(secondColon + 1);
          wsUploadReceived = 0;
          wsLastProgressSent = 0;
          wsUploadStartTime = millis();

          // Same containment rule as the HTTP upload above. This path is ours, not
          // upstream's -- they have no WebSocket upload -- but the exposure is
          // identical: both the directory and the client-supplied file name are
          // concatenated into a write target.
          if (!isSafePathComponent(wsUploadFileName)) {
            LOG_DBG("WS", "START rejected: unsafe file name '%s'", wsUploadFileName.c_str());
            wsServer->sendTXT(num, "ERROR:Invalid file name");
            return;
          }
          wsUploadPath = normalizeWebPath(wsUploadPath);

          // Build file path
          String filePath = wsUploadPath;
          if (!filePath.endsWith("/")) filePath += "/";
          filePath += wsUploadFileName;

          // Before anything is written; same rule as the HTTP upload.
          if (isProtectedWebPath(wsUploadPath, Target::Directory, hiddenAllowed()) ||
              isProtectedWebPath(filePath, Target::Item, hiddenAllowed())) {
            LOG_DBG("WS", "START rejected: protected target '%s'", filePath.c_str());
            wsServer->sendTXT(num, "ERROR:Cannot write to a protected location");
            return;
          }

          LOG_DBG("WS", "Starting upload: %s (%d bytes) to %s", wsUploadFileName.c_str(), wsUploadSize,
                  filePath.c_str());

          // Open file for writing: <name>.part, as for the HTTP upload. An existing file stays
          // until the upload has all arrived (finishUploadPart()).
          HalSystem::feedWatchdog();
          if (!Storage.openFileForWrite("WS", filePath + UPLOAD_PART_SUFFIX, wsUploadFile)) {
            wsServer->sendTXT(num, "ERROR:Failed to create file");
            wsUploadInProgress = false;
            wsUploadClientNum = 255;
            return;
          }
          HalSystem::feedWatchdog();

          // Zero-byte upload: complete immediately without waiting for BIN frames
          if (wsUploadSize == 0) {
            if (!finishUploadPart(wsUploadFile, filePath)) {
              abortWsUpload("WS");
              wsServer->sendTXT(num, "ERROR:Failed to save file");
              return;
            }
            wsLastCompleteName = wsUploadFileName;
            wsLastCompleteSize = 0;
            wsLastCompleteAt = millis();
            LOG_DBG("WS", "Zero-byte upload complete: %s", filePath.c_str());
            clearBookCacheIfNeeded(filePath, BookCache::Keep::ReadingState);
            wsServer->sendTXT(num, "DONE");
            wsLastProgressSent = 0;
            break;
          }

          wsUploadClientNum = num;
          wsUploadInProgress = true;
          wsServer->sendTXT(num, "READY");
        } else {
          wsServer->sendTXT(num, "ERROR:Invalid START format");
        }
      }
      break;
    }

    case WStype_BIN: {
      if (!wsUploadInProgress || !wsUploadFile || num != wsUploadClientNum) {
        wsServer->sendTXT(num, "ERROR:No upload in progress");
        return;
      }

      // Write binary data directly to file
      size_t remaining = wsUploadSize - wsUploadReceived;
      if (length > remaining) {
        abortWsUpload("WS");
        wsServer->sendTXT(num, "ERROR:Upload overflow");
        return;
      }
      HalSystem::feedWatchdog();
      size_t written = wsUploadFile.write(payload, length);
      HalSystem::feedWatchdog();

      if (written != length) {
        abortWsUpload("WS");
        wsServer->sendTXT(num, "ERROR:Write failed - disk full?");
        return;
      }

      wsUploadReceived += written;

      // Send progress update (every 64KB or at end)
      if (wsUploadReceived - wsLastProgressSent >= 65536 || wsUploadReceived >= wsUploadSize) {
        String progress = "PROGRESS:" + String(wsUploadReceived) + ":" + String(wsUploadSize);
        wsServer->sendTXT(num, progress);
        wsLastProgressSent = wsUploadReceived;
      }

      // Check if upload complete
      if (wsUploadReceived >= wsUploadSize) {
        String filePath = wsUploadPath;
        if (!filePath.endsWith("/")) filePath += "/";
        filePath += wsUploadFileName;
        if (!finishUploadPart(wsUploadFile, filePath)) {
          abortWsUpload("WS");
          wsServer->sendTXT(num, "ERROR:Failed to save file");
          return;
        }
        wsUploadInProgress = false;
        wsUploadClientNum = 255;

        wsLastCompleteName = wsUploadFileName;
        wsLastCompleteSize = wsUploadSize;
        wsLastCompleteAt = millis();

        [[maybe_unused]] const unsigned long elapsed = millis() - wsUploadStartTime;  // for the log
        LOG_DBG("WS", "Upload complete: %s (%d bytes in %lu ms, %s KB/s)", wsUploadFileName.c_str(), wsUploadSize,
                elapsed, kbPerSecond(wsUploadSize, elapsed).text);

        // Clear epub cache to prevent stale metadata issues when overwriting files
        clearBookCacheIfNeeded(filePath, BookCache::Keep::ReadingState);

        wsServer->sendTXT(num, "DONE");
        wsLastProgressSent = 0;
      }
      break;
    }

    default:
      break;
  }
}
