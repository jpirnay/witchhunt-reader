#pragma once

// Plugin events without the card or the network: the event names, what a plugin's device.json subscribes to, the
// queue's line format, the "require_meta" filter, the drain's view of a manifest, and the request templates. The
// device side (PluginEvents.h) reads and writes the files and sends the requests; everything here is host-tested
// (test/plugin_events).
//
// Upstream CrossPoint's design and file formats, so plugins written for it run here: crosspoint-reader PR #3114
// ("feat: SD card based plugin system", Justin Mitchell / @itsthisjustin) and PR #4200 ("feat: filter plugin events by
// book metadata", Arthur Tazhitdinov). The contract is docs/sd-plugins.md, "Events".

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace PluginHosts {
class Reach;
}

namespace plugin_events {

// Names are a compatibility promise with upstream's manifests: semantic, never activity names. Append only.
enum class Event : uint8_t {
  ReaderOpen,      // "reader.open"      book
  ReaderExit,      // "reader.exit"      book, percent, end_percent
  ReaderSession,   // "reader.session"   book, document, start_time, end_time, duration_seconds, ... (ReaderSession.h)
  BookDownloaded,  // "book.downloaded"  path, title, plugin
  SleepEnter,      // "sleep.enter"      book, percent, end_percent when sleeping out of a book, else none
  COUNT
};
inline constexpr size_t kEventCount = static_cast<size_t>(Event::COUNT);

inline constexpr size_t kMaxOutboxBytes = 4 * 1024;    // then the queue is dropped wholesale: its events are stale
inline constexpr size_t kMaxEventLine = 512;           // one queued event
inline constexpr size_t kMaxManifestBytes = 8 * 1024;  // device.json
inline constexpr size_t kMaxSmallFile = 2 * 1024;      // token, config and <book>.meta.json files

const char* eventName(Event e);
// -1 for a name this firmware does not know (a manifest written for newer firmware).
int eventFromName(const char* name);
inline uint8_t eventBit(const Event e) { return static_cast<uint8_t>(1u << static_cast<uint8_t>(e)); }

struct Var {
  const char* key;    // the name inside {event.*}
  const char* value;  // NUL-terminated UTF-8; every event variable is a string
};

// FNV-1a of a "require_meta" key, never 0 (0 marks a handler for every book). A collision only queues an extra
// event; the drain still substitutes the real value.
uint32_t metaKeyHash(const char* key);

// What a device.json subscribes to.
struct Subscription {
  uint8_t mask = 0;  // bit per Event
  // Events whose handler may bring Wi-Fi up at sleep entry: "connect": true, and sleep.enter always.
  uint8_t connectMask = 0;
  uint32_t metaKeyHash[kEventCount] = {};  // per event, 0 = every book
};
// False when the text is not JSON. Unknown event names are skipped; a handler whose require_meta is not a string is
// dropped, so a wrong type cannot widen the filter to every book.
bool parseSubscription(const std::string& json, Subscription& out);

// The sleep join's record, kept in NVS by PluginEvents.cpp: a sleep joins the last network to send queued events, and
// one that is out of reach would cost every sleep the whole join. After kSleepJoinFailuresBeforeBackoff failed joins in
// a row a sleep tries once in kSleepJoinBackoffSeconds, or, on a clock that did not keep time through the sleeps (an X4
// with Clock off), once in kSleepJoinBackoffSleeps sleeps, until a join or any drain succeeds.
struct SleepJoinRecord {
  uint8_t failures = 0;        // failed sleep joins in a row (saturates at 255)
  int64_t lastTryEpoch = 0;    // the clock at the last try (see sleepJoinDue()); 0: not known
  uint8_t skipped = 0;         // sleeps passed over since the last try (saturates at 255)
  bool noticePending = false;  // set by the failure that starts the back-off; cleared once shown, by a join, a drain
};
inline constexpr uint8_t kSleepJoinFailuresBeforeBackoff = 3;
inline constexpr int64_t kSleepJoinBackoffSeconds = 3600;
inline constexpr uint8_t kSleepJoinBackoffSleeps = 10;

// Whether this sleep joins. trustedNow: a trusted clock that kept time through the sleeps (trustedEpoch() and
// clock_authority::keptTimeThroughSleep()), else 0. A clock behind the last try (reset, or moved) or a last try made
// without a clock makes it due rather than skipped for hours.
bool sleepJoinDue(const SleepJoinRecord& r, int64_t trustedNow);
// After a sleep join that connected or failed (a join a power press ended is not a try).
SleepJoinRecord afterSleepJoin(SleepJoinRecord r, bool joined, int64_t trustedNow);
// After a sleep that sleepJoinDue() passed over.
SleepJoinRecord afterSleepJoinSkipped(SleepJoinRecord r);
// After any drain (one runs only while Wi-Fi is up): the reader was online, so the next sleep tries again.
SleepJoinRecord afterDrain(SleepJoinRecord r);

// One queue line, '\n'-terminated: {"e":"reader.exit","id":"...","ts":...,"vars":{...}}. Empty when longer than
// kMaxEventLine.
std::string eventLine(Event e, const Var* vars, size_t count, const char* id, int64_t ts);

// The book an event is about: "book", or "path" for book.downloaded. Empty when none.
const char* eventBook(JsonVariantConst vars);

// Whether a book's flat <book>.meta.json holds a non-empty string or a whole number under a key hashing to `wanted`.
bool metaMatches(const std::string& json, uint32_t wanted);

// The sleep join's notice: `format` (STR_SLEEP_JOIN_FAILED in the UI language, one %s) with the network's name.
std::string sleepJoinNotice(const char* format, const char* ssid);

// Takes the sleep.enter lines about `book` ("" for a sleep outside a book) out of a queue, in place, and returns how
// many went: a newer sleep.enter for the same book replaces them, so a queue that waited through many sleeps sends one
// request per book rather than one per sleep. A line it cannot read stays for the drain to judge.
size_t dropQueuedSleepEnter(std::string& outbox, const char* book);

// A request's identity for the drain's duplicate check (FNV-1a, 64 bits): its method, URL, headers, body and, for a
// download, the file it fills. Queued events that come out as the same request do the same thing, so the drain sends
// one (monthwallpaper's sleep.enter: its URL holds only its settings). Each part goes in with its length, so parts
// cannot run into each other.
class RequestKey {
 public:
  RequestKey& add(const std::string& part);
  uint64_t value() const { return hash_; }

 private:
  void mix(const uint8_t* bytes, size_t n);
  uint64_t hash_ = 14695981039346656037ull;
};

// Whether sending a request twice does what sending it once does (RFC 9110 9.2.2): a download, GET, HEAD, PUT, DELETE.
// A POST or a PATCH may count each one, so it always goes.
bool repeatIsHarmless(const char* method, bool download);

// The requests one drain delivered for one plugin (RequestKey), so a queued event that comes out as one of them goes
// unsent. Past kCapacity a new one is not remembered, and its repeat goes as it did before the check.
class DeliveredRequests {
 public:
  static constexpr size_t kCapacity = 8;
  bool contains(uint64_t key) const;
  void add(uint64_t key);

 private:
  uint64_t keys_[kCapacity] = {};
  size_t count_ = 0;
};

// Whether a queue holds an event whose bit is set in `connectMask`.
bool outboxWantsConnect(const std::string& outbox, uint8_t connectMask);

// The handler a device.json declares for `e` that this firmware can run, or null: a "request" with a URL, or a
// "download" with a URL and a "dest". Read from the manifest as parsed, so nothing is copied out of it.
JsonVariantConst handlerFor(JsonVariantConst manifest, Event e);
// A handler's request object: its "download" or its "request".
inline JsonVariantConst requestOf(JsonVariantConst handler) {
  return handler["download"]["url"].is<const char*>() ? handler["download"] : handler["request"];
}
inline bool isDownload(JsonVariantConst handler) { return handler["download"]["url"].is<const char*>(); }

// A token or config file a device.json names, by the rules the web server reads the same names with, so the reader
// reads no file the plugin could not read over the web: PluginLocations::namedFilePath() (a relative name is in the
// plugin's folder, an absolute one as written, a name with ".." names nothing), then `isProtected` on the result, which
// the device answers with isProtectedPluginFile() (a credential store, a system folder, an 8.3 alias spelling). "" for
// none and for a refused name.
using PathCheck = bool (*)(const std::string& path);
std::string pluginFile(const std::string& pluginDir, const char* name, PathCheck isProtected);
// The value at a dotted path ("access_token", "data.token", "list.0") of a parsed token file, as text.
std::string valueAt(JsonVariantConst root, const char* dottedPath);

// What a template is filled from: {token}, {cfg.KEY} (the config file), {meta.KEY} (the book's <book>.meta.json),
// {event.ts}, {event.id} and {event.NAME} (the queued line's variables). Strings and whole numbers go in as text,
// anything else as nothing; a placeholder it does not know stays as written. One pass: a value is never read again
// for placeholders.
struct TemplateContext {
  const char* token = "";
  JsonVariantConst cfg;
  JsonVariantConst meta;
  JsonVariantConst vars;
  int64_t ts = 0;
  const char* id = "";
};
std::string expand(const char* tpl, const TemplateContext& ctx);
// The URL a handler's request or download goes to: its "url" filled in (expand()) and escaped (escapeUrl()). What the
// HTTP client is handed, so it is what the drain's host check judges.
std::string handlerUrl(JsonVariantConst handler, const TemplateContext& ctx);
// Spaces, control characters and non-ASCII bytes of a URL percent-encoded; '&', '?', '#', '+' and '/' left alone.
std::string escapeUrl(const std::string& url);

// The host an event URL template writes out, lower-cased: its authority holds no placeholder, so no filled-in value can
// move it. Read as every URL is judged (PluginHosts::urlHost()), so "" when a placeholder, user info or anything else
// urlHost() refuses sits in the authority ("{cfg.server}/x", "https://{cfg.host}/", "https://a.org{cfg.x}/"). Such a
// host counts as declared by the plugin, as an allowedHosts entry does: it is written in its device.json, readable
// before the plugin is installed, and the Plugins page lists it under Reaches (js/plugin-catalog.js, literalHost()).
std::string literalHost(const char* urlTemplate);
// The bytes declareLiteralHosts() adds: each literal host's length plus one.
size_t literalHostBytes(JsonVariantConst manifest);
// Declares in `reach` the literal host of every handler this firmware can run (handlerFor()). The caller asks HeapFit
// for literalHostBytes() first.
void declareLiteralHosts(JsonVariantConst manifest, PluginHosts::Reach& reach);

}  // namespace plugin_events
