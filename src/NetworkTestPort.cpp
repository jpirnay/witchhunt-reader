#include "NetworkTestPort.h"

#if NETWORK_TEST_API

#include "SerialTestApi.h"
#if !SERIAL_TEST_API
#error "NETWORK_TEST_API belongs in default_netapi only: a release build must not be driven over Wi-Fi"
#endif

#include <Arduino.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <NetworkClient.h>
#include <NetworkServer.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_random.h>
#include <lwip/sockets.h>
#include <wolfssl/wolfcrypt/settings.h>
// after settings.h
#include <wolfssl/wolfcrypt/hmac.h>  // GPL-2.0-or-later (LICENSES/README.md)

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

#include "WifiCredentialStore.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/NetworkMemoryTrim.h"
#include "activities/reader/KOReaderAutoSync.h"
#include "util/NetworkTestHandshake.h"
#include "util/SerialLineBuffer.h"
#if CROSSPOINT_KOREADER_AUTOSYNC
#include "activities/reader/KOReaderSyncWorker.h"
#endif

namespace NetworkTestPort {
namespace {

constexpr const char* kKeyFile = "/net-test.key";
constexpr const char* kNvsSpace = "nettest";
constexpr const char* kNvsKey = "key";
constexpr unsigned long kJoinMs = 20000;         // a join that has not come up by then starts over
constexpr unsigned long kLoginMs = 5000;         // a connection that has not logged in by then goes
constexpr unsigned long kAfterRefusalMs = 1000;  // no new connection for so long after a wrong answer
constexpr unsigned long kLogStallMs = 1000;      // a host that takes no log line for so long has gone
constexpr unsigned long kQuietMs = 500;          // the reader's work has ended when nothing followed it for so long
constexpr unsigned long kAwayMaxMs = 300000;     // work without an end does not keep the port away for good
constexpr unsigned long kReturnMs = 30000;       // for the join and the host's login

GfxRenderer* renderer = nullptr;
String key;  // empty: the port stays closed
bool joining = false;
unsigned long joinStartedMs = 0;

// The radio against the reader's need for memory, on a C3. A boot starts Away: it may open a book.
enum class Turn : uint8_t { Port, Wanted, Away, Returning };
std::atomic<Turn> turn{Turn::Port};
unsigned long turnSinceMs = 0;
unsigned long busyMs = 0;

// The port is back. The render task may ask for the memory again just now, which must not get lost: it has drawn
// nothing.
void settle() {
  Turn returning = Turn::Returning;
  turn.compare_exchange_strong(returning, Turn::Port);
}

NetworkServer server(kPort, 1);
bool listening = false;

// One connection at a time logs in, and takes the place of the one before: a host that vanished without a word would
// otherwise keep everyone out.
NetworkClient guest;
unsigned long guestSinceMs = 0;
unsigned long refusedMs = 0;
bool refused = false;
uint8_t expected[WC_SHA256_DIGEST_SIZE];
SerialLineBuffer guestLine;

NetworkClient host;
SerialLineBuffer hostLine;
uint8_t inbox[256];  // read ahead of the caller, for peek() and lines
size_t inboxAt = 0;
size_t inboxEnd = 0;

void loadKey() {
  Preferences nvs;
  if (!nvs.begin(kNvsSpace, /*readOnly=*/false)) {
    LOG_ERR("NETTEST", "NVS did not open: the network test port stays closed");
    return;
  }
  char text[network_test::kMaxKeyChars + 8] = "";
  if (Storage.exists(kKeyFile) && Storage.readFileToBuffer(kKeyFile, text, sizeof(text), sizeof(text) - 1) > 0) {
    const std::string_view found = network_test::keyFrom(text);
    bool done = false;
    if (!found.empty()) {
      done = nvs.putString(kNvsKey, String(found.data(), found.size())) == found.size();
      LOG_INF("NETTEST", done ? "Took the key from %s" : "Could not keep the key from %s", kKeyFile);
    } else if (network_test::turnsOff(text)) {
      nvs.remove(kNvsKey);
      done = true;
      LOG_INF("NETTEST", "%s says off: the port is closed", kKeyFile);
    } else {
      LOG_ERR("NETTEST", "%s holds no key (%u to %u printable characters)", kKeyFile,
              static_cast<unsigned>(network_test::kMinKeyChars), static_cast<unsigned>(network_test::kMaxKeyChars));
    }
    if (done && !Storage.remove(kKeyFile)) LOG_ERR("NETTEST", "Could not remove %s", kKeyFile);
  }
  if (nvs.isKey(kNvsKey)) key = nvs.getString(kNvsKey);
  nvs.end();
}

// Another part of the firmware uses the radio now, or brings it up itself.
bool radioTaken() {
  if (activityManager.wifiActivityOnStack()) return true;
#if CROSSPOINT_KOREADER_AUTOSYNC
  if (KOReaderSyncWorker::isBusy()) return true;
#endif
  return WiFi.getMode() != WIFI_MODE_NULL && WiFi.getMode() != WIFI_MODE_STA;
}

void keepJoined() {
  if (WiFi.status() == WL_CONNECTED) {
    if (joining) {
      joining = false;
      LOG_INF("NETTEST", "Joined after %lu ms, listening on %s:%u (heap %u, largest %u)", millis() - joinStartedMs,
              WiFi.localIP().toString().c_str(), static_cast<unsigned>(kPort), static_cast<unsigned>(ESP.getFreeHeap()),
              static_cast<unsigned>(ESP.getMaxAllocHeap()));
    }
    return;
  }
  if (radioTaken()) {
    joining = false;
    return;
  }
  if (joining && millis() - joinStartedMs < kJoinMs) return;
  if (WIFI_STORE.getCredentials().empty()) WIFI_STORE.loadFromFile();
  const WifiCredential* network = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (network == nullptr && !WIFI_STORE.getCredentials().empty()) network = &WIFI_STORE.getCredentials().front();
  joining = true;
  joinStartedMs = millis();
  if (network == nullptr) {
    LOG_ERR("NETTEST", "No saved Wi-Fi network to join");
    return;
  }
  LOG_INF("NETTEST", "Joining (heap %u, largest %u)", static_cast<unsigned>(ESP.getFreeHeap()),
          static_cast<unsigned>(ESP.getMaxAllocHeap()));
  // cppcheck-suppress knownConditionTrueFalse ; differs per board, and this one build has one
  if (!HalCapabilities::keepsSecondaryBuffer()) {
    trimMemoryForNetworkSession(*renderer, "NETTEST");
    display.setSecondaryStaysReleased(true);
  }
  const HalPowerManager::Lock fullSpeed;  // an association does not come up from the low clock
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // a reply within milliseconds rather than at the next beacon
  WiFi.begin(network->ssid.c_str(), network->password.c_str());
}

// Up to `len` bytes that have arrived; 0 when none have. A closed or broken connection is stopped.
size_t receive(NetworkClient& from, uint8_t* out, const size_t len) {
  if (from.fd() < 0) return 0;
  const int got = ::recv(from.fd(), out, len, MSG_DONTWAIT);
  if (got > 0) return static_cast<size_t>(got);
  if (got < 0 && (errno == EWOULDBLOCK || errno == EAGAIN)) return 0;
  from.stop();
  return 0;
}

size_t transmit(NetworkClient& to, const uint8_t* data, const size_t len) {
  if (to.fd() < 0) return 0;
  const int sent = ::send(to.fd(), data, len, MSG_DONTWAIT);
  if (sent >= 0) return static_cast<size_t>(sent);
  if (errno != EWOULDBLOCK && errno != EAGAIN && errno != ENOMEM) to.stop();
  return 0;
}

// The greeting's few bytes fit a new connection's empty send buffer.
void say(NetworkClient& to, const char* line) { transmit(to, reinterpret_cast<const uint8_t*>(line), strlen(line)); }

bool expectAnswerTo(const char* nonce) {
  Hmac hmac;
  if (wc_HmacInit(&hmac, nullptr, INVALID_DEVID) != 0) return false;
  const bool ok = wc_HmacSetKey(&hmac, WC_SHA256, reinterpret_cast<const uint8_t*>(key.c_str()), key.length()) == 0 &&
                  wc_HmacUpdate(&hmac, reinterpret_cast<const uint8_t*>(nonce), strlen(nonce)) == 0 &&
                  wc_HmacFinal(&hmac, expected) == 0;
  wc_HmacFree(&hmac);
  return ok;
}

void greet() {
  if (guest.fd() < 0) {
    if (refused && millis() - refusedMs < kAfterRefusalMs) return;
    refused = false;
    guest = server.accept();
    if (guest.fd() < 0) return;
    guest.setNoDelay(true);
    guestSinceMs = millis();
    guestLine.reset();
    uint32_t words[4];
    esp_fill_random(words, sizeof(words));  // the radio is on: true random numbers
    char nonce[33];
    snprintf(nonce, sizeof(nonce), "%08lx%08lx%08lx%08lx", static_cast<unsigned long>(words[0]),
             static_cast<unsigned long>(words[1]), static_cast<unsigned long>(words[2]),
             static_cast<unsigned long>(words[3]));
    if (!expectAnswerTo(nonce)) {
      LOG_ERR("NETTEST", "No HMAC: the connection is refused");
      guest.stop();
      return;
    }
    char hello[64];
    snprintf(hello, sizeof(hello), "NET_HELLO:1 %s\n", nonce);
    say(guest, hello);
    return;
  }
  // Byte by byte: what follows the answer is the host's already and stays in the socket.
  uint8_t c = 0;
  while (guest.fd() >= 0 && receive(guest, &c, 1) == 1) {
    if (!guestLine.feed(static_cast<char>(c))) continue;
    if (!network_test::answers(guestLine.take(), expected, sizeof(expected))) {
      LOG_ERR("NETTEST", "Refused %s: the answer is wrong", guest.remoteIP().toString().c_str());
      say(guest, "AUTH_ERROR\n");
      guest.stop();
      refused = true;
      refusedMs = millis();
      return;
    }
    say(guest, "AUTH_OK\n");
    host.stop();
    host = guest;
    guest = NetworkClient();
    settle();
    hostLine.reset();
    inboxAt = inboxEnd = 0;
    if (!startLogTap()) LOG_ERR("NETTEST", "No memory for the log over the network: replies only");
    LOG_INF("NETTEST", "%s logged in (heap %u, largest %u)", host.remoteIP().toString().c_str(),
            static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getMaxAllocHeap()));
    return;
  }
  if (guest.fd() >= 0 && millis() - guestSinceMs > kLoginMs) guest.stop();
}

void go(const Turn next) {
  turnSinceMs = busyMs = millis();
  turn = next;
}

void leave() {
  if (radioTaken()) {  // not this port's to turn off: the chapter gets what there is
    go(Turn::Away);
    activityManager.requestUpdate();
    return;
  }
  LOG_INF("NETTEST", "Leaving Wi-Fi: the reader lays a chapter out (heap %u, largest %u)",
          static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getMaxAllocHeap()));
  if (connected()) say(host, SerialTestApi::owesNetworkAnswer() ? "NET_ASIDE:1\n" : "NET_ASIDE:0\n");
  finish();
  drop("back when the reader is done");
  guest.stop();
  server.end();
  listening = joining = false;
  HalClock::wifiOff();
  LOG_INF("NETTEST", "Wi-Fi is off (heap %u, largest %u)", static_cast<unsigned>(ESP.getFreeHeap()),
          static_cast<unsigned>(ESP.getMaxAllocHeap()));
  go(Turn::Away);
  activityManager.requestUpdate();
}

// Whether the port may use the radio in this pass.
bool myTurn() {
  switch (turn.load()) {
    case Turn::Port:
      return true;
    case Turn::Wanted:
      leave();
      return false;
    case Turn::Away:
      if (activityManager.busyReason(/*includeBackground=*/true) != nullptr) busyMs = millis();
      if (millis() - busyMs < kQuietMs && millis() - turnSinceMs < kAwayMaxMs) return false;
      go(Turn::Returning);
      return true;
    case Turn::Returning:
      if (millis() - turnSinceMs >= kReturnMs) settle();
      return true;
  }
  return true;
}

}  // namespace

void begin(GfxRenderer& screen) {
  renderer = &screen;
  loadKey();
  // cppcheck-suppress knownConditionTrueFalse ; differs per board, and this one build has one
  if (!key.isEmpty() && !HalCapabilities::keepsSecondaryBuffer()) go(Turn::Away);
  if (key.isEmpty()) LOG_INF("NETTEST", "No key is set: the port stays closed");
}

bool connected() { return host.fd() >= 0; }

bool holdsRadio() { return !key.isEmpty() && WiFi.getMode() == WIFI_MODE_STA; }

bool stepAside() {
  if (key.isEmpty() || HalCapabilities::keepsSecondaryBuffer() || !holdsRadio()) return false;
  // Not while Away: there is nothing more to give.
  for (Turn now = turn; now != Turn::Away;) {
    if (now == Turn::Wanted || turn.compare_exchange_weak(now, Turn::Wanted)) return true;
  }
  return false;
}

bool aside() { return turn != Turn::Port; }

void drop(const char* why) {
  if (host.fd() >= 0) host.stop();
  stopLogTap();
  inboxAt = inboxEnd = 0;
  hostLine.reset();
  LOG_INF("NETTEST", "Connection closed: %s", why);
}

void finish() {
  if (host.fd() < 0) return;
  sendLog();
  if (host.fd() < 0) return;
  ::shutdown(host.fd(), SHUT_WR);  // what is queued goes out first
  delay(150);
  host.stop();
}

bool service(const bool mayRead, std::string& line) {
  if (key.isEmpty() || !myTurn()) return false;
  const bool wasConnected = connected();
  keepJoined();
  if (WiFi.status() != WL_CONNECTED) {
    if (wasConnected) drop("Wi-Fi is gone");
    return false;
  }
  if (!listening) {
    server.begin();
    server.setNoDelay(true);
    listening = true;
  }
  greet();
  if (!connected()) return false;
  sendLog();
  bool complete = false;
  while (mayRead && !complete && available() > 0) complete = hostLine.feed(static_cast<char>(read()));
  if (complete) line = hostLine.take();
  if (!connected()) drop("the host left");
  return complete;
}

size_t write(const uint8_t* data, const size_t len) { return connected() ? transmit(host, data, len) : len; }

int available() {
  if (inboxAt == inboxEnd) {
    inboxAt = 0;
    inboxEnd = receive(host, inbox, sizeof(inbox));
  }
  return static_cast<int>(inboxEnd - inboxAt);
}

int peek() { return available() > 0 ? inbox[inboxAt] : -1; }

int read() { return available() > 0 ? inbox[inboxAt++] : -1; }

size_t read(uint8_t* out, const size_t len) {
  const size_t count = std::min(len, static_cast<size_t>(available()));
  memcpy(out, inbox + inboxAt, count);
  inboxAt += count;
  return count;
}

void sendLog() {
  // Held back while a command sends or takes binary data, as on the USB port (SerialTestApi::LogHold).
  if (isSerialWireMuted()) return;
  char chunk[256];
  // As much as waits now: lines that come in meanwhile are for the next pass.
  for (size_t left = tappedLogBytes(); left != 0 && connected();) {
    const size_t len = takeTappedLog(chunk, std::min(left, sizeof(chunk)));
    if (len == 0) return;
    left -= len;
    unsigned long lastProgressMs = millis();
    for (size_t sent = 0; sent < len && connected();) {
      const size_t n = transmit(host, reinterpret_cast<const uint8_t*>(chunk) + sent, len - sent);
      sent += n;
      if (n > 0) {
        lastProgressMs = millis();
      } else if (millis() - lastProgressMs > kLogStallMs) {
        drop("the host stopped reading");
        return;
      } else {
        delay(1);
      }
    }
  }
}

}  // namespace NetworkTestPort

#endif
