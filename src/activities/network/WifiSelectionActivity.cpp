// Hidden-network entry ported from crosspoint-reader (PR #2360 by Mr.Catfood). Reworked here so the
// synthetic entry stays out of the saved-network auto-cycle.
// Interruptible auto-connect ported from crosspoint-reader (PR #2189 by Alexander Hoffer). Reworked
// here onto the AUTO_CONNECTING -> scan -> AUTO_CYCLING flow this activity already had.
#include "WifiSelectionActivity.h"

#include <GfxRenderer.h>
#include <HTTPClient.h>
#include <HalClock.h>
#include <HalPowerManager.h>
#include <I18n.h>
#include <Logging.h>
#include <NetworkClient.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_wifi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>

#include "MappedInputManager.h"
#include "WifiCredentialStore.h"
#include "activities/NetworkMemoryTrim.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "components/themes/PanelMetrics.h"
#include "fontIds.h"
#include "network/BackgroundSyncWait.h"
#include "network/MacFormat.h"
#include "network/WifiApChoice.h"
#include "network/WifiFallback.h"
#include "network/WifiJoinTally.h"
#include "network/WifiJoinVerdict.h"
#include "util/PluginEvents.h"
#include "util/QrUtils.h"
#include "util/ToggleNotice.h"

namespace {

std::atomic<uint32_t> wifiEventGeneration{0};
std::atomic<unsigned long> wifiEventConnectionStartMs{0};
std::atomic<bool> wifiEventAttemptAssociated{false};
// What the failures of the current attempt say about its password; see passwordLikelyWrong().
std::atomic<uint8_t> wifiEventKeyFailures{0};
std::atomic<uint8_t> wifiEventOtherFailures{0};

// Sorts one disconnect reason into the counters above.
void countDisconnectReason(const uint8_t reason) {
  switch (reason) {
    // The key exchange failed after the AP let us in. WPA2 never says "wrong password": the AP
    // ignores a message signed with the wrong key, and the station reports the silence as a
    // handshake timeout. AUTH_FAIL is how WPA3 (SAE) reports the same.
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
      wifiEventKeyFailures.fetch_add(1, std::memory_order_relaxed);
      break;
    // Our own disconnect, not a verdict on the network.
    case WIFI_REASON_ASSOC_LEAVE:
    case WIFI_REASON_STA_LEAVING:
      break;
    default:
      wifiEventOtherFailures.fetch_add(1, std::memory_order_relaxed);
      break;
  }
}

static_assert(wifi_join::STATUS_CONNECT_FAILED == WL_CONNECT_FAILED);
static_assert(wifi_join::SCAN_FAILED == WIFI_SCAN_FAILED);

// What a join that ended without a link tells the reader.
const char* joinErrorText(const wifi_join::Verdict verdict) {
  switch (verdict) {
    case wifi_join::Verdict::NotFound:
      return tr(STR_ERROR_NETWORK_NOT_FOUND);
    case wifi_join::Verdict::TimedOut:
      return tr(STR_ERROR_CONNECTION_TIMEOUT);
    case wifi_join::Verdict::Failed:
    case wifi_join::Verdict::Wait:
      break;
  }
  return tr(STR_ERROR_GENERAL_FAILURE);
}

void readDeviceBaseMac(uint8_t mac[6]) { esp_efuse_mac_get_default(mac); }

std::string formatMacLabel(const uint8_t mac[6]) {
  char macStr[64];
  snprintf(macStr, sizeof(macStr), "%s %02x-%02x-%02x-%02x-%02x-%02x", tr(STR_MAC_ADDRESS), mac[0], mac[1], mac[2],
           mac[3], mac[4], mac[5]);
  return std::string(macStr);
}

String formatMacCompact(const uint8_t mac[6]) {
  char compactMac[13];
  snprintf(compactMac, sizeof(compactMac), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(compactMac);
}

}  // namespace

void WifiSelectionActivity::onEnter() {
  Activity::onEnter();
  const uint32_t eventGeneration = wifiEventGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;

  // Timing instrumentation: split total connect time into association vs DHCP.
  // STA_CONNECTED = association (auth + 4-way handshake done).
  // STA_GOT_IP    = DHCP done.
  evtIdConnected = WiFi.onEvent(
      [eventGeneration](WiFiEvent_t /*event*/, WiFiEventInfo_t info) {
        if (wifiEventGeneration.load(std::memory_order_acquire) != eventGeneration) return;
        wifiEventAttemptAssociated.store(true, std::memory_order_relaxed);
        // Which AP we landed on, not just when. On a mesh SSID the sorted candidate list is the
        // whole story: pairing this BSSID with the one in the disconnect below says whether a
        // failed attempt cost us a bad node, or whether the same node needed two tries.
        LOG_DBG("WIFI", "EVT associated at %lu ms: bssid=%s ch=%u",
                millis() - wifiEventConnectionStartMs.load(std::memory_order_relaxed),
                formatMacDashed(info.wifi_sta_connected.bssid).c_str(), info.wifi_sta_connected.channel);
      },
      ARDUINO_EVENT_WIFI_STA_CONNECTED);
  evtIdGotIp = WiFi.onEvent(
      [eventGeneration](WiFiEvent_t /*event*/, WiFiEventInfo_t /*info*/) {
        if (wifiEventGeneration.load(std::memory_order_acquire) != eventGeneration) return;
        LOG_DBG("WIFI", "EVT got_ip at %lu ms", millis() - wifiEventConnectionStartMs.load(std::memory_order_relaxed));
      },
      ARDUINO_EVENT_WIFI_STA_GOT_IP);
  // STA_START = the driver finished esp_wifi_start() (PHY init + RF calibration). Splits
  // driver bring-up from the scan/auth/assoc that follows it, which the association timestamp
  // alone cannot: measured begin->associated is a flat ~2.5 s regardless of scan method, hint,
  // or RSSI, and that invariance is what this pair exists to explain.
  evtIdStaStart = WiFi.onEvent(
      [eventGeneration](WiFiEvent_t /*event*/, WiFiEventInfo_t /*info*/) {
        if (wifiEventGeneration.load(std::memory_order_acquire) != eventGeneration) return;
        LOG_DBG("WIFI", "EVT sta_start at %lu ms (driver up; scan/auth begins here)",
                millis() - wifiEventConnectionStartMs.load(std::memory_order_relaxed));
      },
      ARDUINO_EVENT_WIFI_STA_START);
  // The one that should settle it. A cost that flat across every configuration looks like a
  // fixed retry/backoff rather than a negotiation, and a retry means a disconnect event with a
  // reason code. If nothing fires between begin() and STA_CONNECTED, the ~2.5 s is genuinely
  // the AP taking that long and there is nothing here to win; if AUTH_EXPIRE / ASSOC_EXPIRE /
  // HANDSHAKE_TIMEOUT shows up mid-connect, that names the second we are paying for.
  evtIdDisconnected = WiFi.onEvent(
      [eventGeneration](WiFiEvent_t /*event*/, WiFiEventInfo_t info) {
        if (wifiEventGeneration.load(std::memory_order_acquire) != eventGeneration) return;
        const uint8_t reason = info.wifi_sta_disconnected.reason;
        countDisconnectReason(reason);
        // bssid/rssi name the AP that failed and how loud it was at the moment it gave up, which
        // is what separates "the driver picked a node it cannot actually hold" from "the whole
        // SSID is too weak here".
        LOG_DBG("WIFI", "EVT disconnected at %lu ms: reason=%u (%s) assoc=%d bssid=%s rssi=%d",
                millis() - wifiEventConnectionStartMs.load(std::memory_order_relaxed), reason,
                WiFi.disconnectReasonName(static_cast<wifi_err_reason_t>(reason)),
                wifiEventAttemptAssociated.load(std::memory_order_relaxed) ? 1 : 0,
                formatMacDashed(info.wifi_sta_disconnected.bssid).c_str(),
                static_cast<int>(info.wifi_sta_disconnected.rssi));
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

  // Load saved WiFi credentials - SD card operations need lock as we use SPI
  // for both
  {
    RenderLock lock(*this);
    WIFI_STORE.loadFromFile();
  }

  // Use base MAC from eFuse (stable per-device, independent of WiFi init timing).
  uint8_t mac[6];
  readDeviceBaseMac(mac);
  cachedMacAddress = formatMacLabel(mac);

  // Reset state
  selectedNetworkIndex = 0;
  networks.clear();
  realNetworkCount = 0;
  state = WifiSelectionState::SCANNING;
  selectedSSID.clear();
  connectedIP.clear();
  connectionError.clear();
  enteredPassword.clear();
  usedSavedPassword = false;
  autoConnecting = false;
  autoCycleCandidates.clear();
  autoCycleCandidateIndex = 0;
  autoCycleAfterScan = false;
  passwordSuspectSsid.clear();

  const std::string persistedMac = formatMacDashed(mac);
  if (WIFI_STORE.getLastKnownMacAddress() != persistedMac) {
    RenderLock lock(*this);
    WIFI_STORE.setLastKnownMacAddress(persistedMac);
  }

  // Free the large blocks BEFORE the radio comes up, for every caller at once.
  //
  // This is the one place every WiFi session passes through, and the callers had drifted: five
  // trimmed before launching this activity, while the web server, Calibre, Weather and OPDS
  // trimmed only after a successful join — which is too late to help the join itself. Bringing
  // up the stack is already allocation-heavy (RX/TX buffers, the WPA supplicant, RF calibration
  // data), so on a lean heap the association is exactly what fails, and it surfaces as a plain
  // connect timeout with no association event rather than as an obvious OOM.
  //
  // Doing it here costs the callers that already trim nothing: the helper is idempotent, and
  // every one of them releases the secondary buffer during its session anyway, so this only
  // moves the release earlier. The primary buffer stays, so this activity keeps rendering.
  trimMemoryForNetworkSession(renderer, "WIFI");

  // The scan or the join below would cut off a background push mid-request (seen on the Murphy, 2026-11-27: the scan
  // disconnected the worker, reason 8, and its push was lost): wait for it first, with the scanning message up.
  background_sync::waitBeforeRadioUse("WIFI", [this] { requestUpdateAndWait(); });

  // Trigger first update to show scanning message
  requestUpdate();

  // Attempt to auto-connect to the last network
  if (allowAutoConnect) {
    const std::string lastSsid = WIFI_STORE.getLastConnectedSsid();
    if (!lastSsid.empty()) {
      const auto* cred = WIFI_STORE.findCredential(lastSsid);
      if (cred) {
        LOG_DBG("WIFI", "Attempting to auto-connect to %s", lastSsid.c_str());
        selectedSSID = cred->ssid;
        enteredPassword = cred->password;
        selectedRequiresPassword = !cred->password.empty();
        usedSavedPassword = true;
        autoConnecting = true;
        attemptConnection();
        requestUpdate();
        return;
      }
    }

    // No usable last network (never set, or since forgotten), but other saved networks may be in
    // range: let the scan feed the auto-cycle instead of going straight to the list.
    autoCycleAfterScan = !WIFI_STORE.getCredentials().empty();
  }

  // Fallback to scanning
  startWifiScan();
}

void WifiSelectionActivity::onExit() {
  wifiEventGeneration.fetch_add(1, std::memory_order_acq_rel);
  Activity::onExit();

  if (evtIdConnected != 0) {
    WiFi.removeEvent(evtIdConnected);
    evtIdConnected = 0;
  }
  if (evtIdGotIp != 0) {
    WiFi.removeEvent(evtIdGotIp);
    evtIdGotIp = 0;
  }
  if (evtIdStaStart != 0) {
    WiFi.removeEvent(evtIdStaStart);
    evtIdStaStart = 0;
  }
  if (evtIdDisconnected != 0) {
    WiFi.removeEvent(evtIdDisconnected);
    evtIdDisconnected = 0;
  }

  LOG_DBG("WIFI", "Free heap at onExit start: %d bytes", ESP.getFreeHeap());

  // Stop any ongoing WiFi scan
  LOG_DBG("WIFI", "Deleting WiFi scan...");
  WiFi.scanDelete();
  LOG_DBG("WIFI", "Free heap after scanDelete: %d bytes", ESP.getFreeHeap());

  // Note: We do NOT disconnect WiFi here - the parent activity
  // (CrossPointWebServerActivity) manages WiFi connection state. We just clean
  // up the scan and task.
  //
  // An abandoned attempt turned the core's automatic reconnection off (abandonConnectAttempt());
  // give the next WiFi user its default back. KOReaderSyncWorker calls WiFi.begin() itself.
  WiFi.setAutoReconnect(true);

  LOG_DBG("WIFI", "Free heap at onExit end: %d bytes", ESP.getFreeHeap());
}

void WifiSelectionActivity::startWifiScan() {
  autoConnecting = false;
  // autoCycleAfterScan intentionally preserved when set by the auto-cycle flow
  {
    // A rescan starts from the list, and a drawing may be reading its rows.
    RenderLock lock(*this);
    state = WifiSelectionState::SCANNING;
    networks.clear();
    realNetworkCount = 0;
  }
  requestUpdate();

  // Set WiFi mode to station. Abandoned rather than merely disconnected: a reconnect the core
  // starts by itself would take the radio away from the scan.
  //
  // Twice. The core reconnects once after the first disconnect since boot whatever the reason and
  // whatever setAutoReconnect() says ("Retry once for all failure reasons", first_connect in
  // STA.cpp). An auto-connect stopped with Confirm went through 2 s later, and the scan below,
  // started meanwhile, failed: an empty list. The second disconnect cancels that one retry.
  WiFi.mode(WIFI_STA);
  abandonConnectAttempt();
  delay(100);
  abandonConnectAttempt();
  delay(100);

  scanRetry = {};
  requestScan();
}

void WifiSelectionActivity::requestScan() {
  scanPausing = false;
  scanStepStartedAt = millis();
  WiFi.scanNetworks(true);  // true = async scan
}

void WifiSelectionActivity::buildAutoCycleCandidates() {
  autoCycleCandidates.clear();
  autoCycleCandidateIndex = 0;

  // The last network has been tried, but its sweeps can have missed it. Not again with a password the router turned
  // down: that one is asked for when the others fail too (promptForSuspectNetwork()).
  const std::string& last = WIFI_STORE.getLastConnectedSsid();
  WifiFallback fallback(last, last == passwordSuspectSsid ? WifiFallback::Again::No : WifiFallback::Again::AfterOthers);
  for (const auto& net : networks) {
    if (net.isHiddenPlaceholder) continue;
    fallback.hear(net.ssid, net.rssi, WIFI_STORE.hasSavedCredential(net.ssid));
  }
  autoCycleCandidates = fallback.candidates();

  LOG_DBG("WIFI", "Auto-cycle candidates: %zu", autoCycleCandidates.size());
}

void WifiSelectionActivity::tryNextAutoCycleCandidate() {
  if (autoCycleCandidateIndex >= autoCycleCandidates.size()) {
    // All candidates exhausted — fall through to manual selection
    LOG_DBG("WIFI", "Auto-cycle exhausted, falling through to network list");
    showListFromTop();
    // Nothing else worked, and a saved password was turned down along the way: ask for it now,
    // with the list behind the keyboard, rather than leaving the user to find the network and
    // pick it first.
    if (promptForSuspectNetwork()) return;
    requestUpdate();
    return;
  }

  const std::string& ssid = autoCycleCandidates[autoCycleCandidateIndex++];
  const auto* cred = WIFI_STORE.findCredential(ssid);
  if (!cred) {
    tryNextAutoCycleCandidate();  // Credential disappeared, skip
    return;
  }

  LOG_DBG("WIFI", "Auto-cycle trying %s (%zu/%zu)", ssid.c_str(), autoCycleCandidateIndex, autoCycleCandidates.size());

  {
    // The network tried before may still be being drawn, by its name.
    RenderLock lock(*this);
    selectedSSID = cred->ssid;
    connectedIP.clear();
    connectionError.clear();
    state = WifiSelectionState::AUTO_CYCLING;
  }
  enteredPassword = cred->password;
  selectedRequiresPassword = !cred->password.empty();
  usedSavedPassword = true;
  autoConnecting = false;
  connectionStartTime = millis();
  wifiEventConnectionStartMs.store(connectionStartTime, std::memory_order_relaxed);
  apChoiceTried = false;
  requestUpdate();

  prepareForConnect();
  issueWifiBegin();
}

bool WifiSelectionActivity::isAutoConnectInProgress() const {
  switch (state) {
    case WifiSelectionState::AUTO_CONNECTING:
    case WifiSelectionState::AUTO_CYCLING:
      return true;
    case WifiSelectionState::SCANNING:
      return autoCycleAfterScan;
    case WifiSelectionState::NETWORK_LIST:
    case WifiSelectionState::HIDDEN_SSID_ENTRY:
    case WifiSelectionState::PASSWORD_ENTRY:
    case WifiSelectionState::CONNECTING:
    case WifiSelectionState::CONNECTED:
    case WifiSelectionState::SAVE_PROMPT:
    case WifiSelectionState::CONNECTION_FAILED:
    case WifiSelectionState::FORGET_PROMPT:
    case WifiSelectionState::CAPTIVE_PORTAL:
      return false;
  }
  return false;
}

// Both at once: a drawing in between would look for the old selection in the new list.
void WifiSelectionActivity::showListFromTop() {
  RenderLock lock(*this);
  selectedNetworkIndex = 0;
  state = WifiSelectionState::NETWORK_LIST;
}

void WifiSelectionActivity::showNetworkListFromAutoConnect() {
  LOG_DBG("WIFI", "User stopped auto-connect, showing network list");
  autoConnecting = false;
  autoCycleAfterScan = false;
  autoCycleCandidates.clear();
  autoCycleCandidateIndex = 0;

  // AUTO_CONNECTING runs before any scan, so there is no list to show yet. startWifiScan()
  // disconnects the attempt in flight before it scans.
  if (networks.empty()) {
    startWifiScan();
    return;
  }

  abandonConnectAttempt();
  showListFromTop();
  requestUpdate();
}

void WifiSelectionActivity::processWifiScanResults() {
  const unsigned long stepMs = millis() - scanStepStartedAt;
  if (scanPausing) {
    if (stepMs >= wifi_join::SCAN_RETRY_MS) requestScan();
    return;
  }

  const int16_t scanResult = WiFi.scanComplete();

  if (scanResult == WIFI_SCAN_RUNNING) {
    // Scan still in progress
    return;
  }

  if (scanRetry.askAgain(scanResult, stepMs)) {
    LOG_INF("WIFI", "Scan %s after %lu ms: asking again", scanResult == WIFI_SCAN_FAILED ? "refused" : "heard nothing",
            stepMs);
    // A join that took the radio from the scan is stopped first, and has the pause to let go of it.
    abandonConnectAttempt();
    scanPausing = true;
    scanStepStartedAt = millis();
    return;
  }

  if (scanResult == WIFI_SCAN_FAILED) {
    networks.clear();
    realNetworkCount = 0;
    appendHiddenNetworkEntry();
    autoCycleAfterScan = false;
    showListFromTop();
    requestUpdate();
    return;
  }

  // Scan complete, process results — deduplicate in-place, keeping the strongest signal.
  // +1 for the hidden-network entry appended below.
  networks.clear();
  networks.reserve(static_cast<size_t>(scanResult) + 1);
  // Saved networks heard, and on how many APs (the scan lists each BSSID once).
  std::vector<std::pair<std::string, uint8_t>> savedApsHeard;

  for (int i = 0; i < scanResult; i++) {
    char ssid[33];
    strlcpy(ssid, WiFi.SSID(i).c_str(), sizeof(ssid));
    const int32_t rssi = WiFi.RSSI(i);

    // Skip hidden networks (empty SSID)
    if (ssid[0] == '\0') {
      continue;
    }

    // Every access point of a saved network, as this scan heard it (it listens up to 300 ms a
    // channel, longer than the connect's sweep), counted so a mesh is known as one.
    if (WIFI_STORE.hasSavedCredential(ssid)) {
      LOG_DBG("WIFI", "Scan heard %s from %s ch %d at %d dBm", ssid, formatMacDashed(WiFi.BSSID(i)).c_str(),
              static_cast<int>(WiFi.channel(i)), static_cast<int>(rssi));
      auto seen = std::find_if(savedApsHeard.begin(), savedApsHeard.end(),
                               [&ssid](const std::pair<std::string, uint8_t>& s) { return s.first == ssid; });
      if (seen == savedApsHeard.end()) {
        savedApsHeard.emplace_back(ssid, 1);
      } else if (seen->second < 255) {
        seen->second++;
      }
    }

    auto it =
        std::find_if(networks.begin(), networks.end(), [&ssid](const WifiNetworkInfo& n) { return n.ssid == ssid; });
    if (it == networks.end()) {
      WifiNetworkInfo network;
      network.ssid = ssid;
      network.rssi = rssi;
      network.isEncrypted = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
      network.hasSavedPassword = WIFI_STORE.hasSavedCredential(network.ssid);
      networks.push_back(std::move(network));
    } else if (rssi > it->rssi) {
      it->rssi = rssi;
      it->isEncrypted = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    }
  }

  // Sort: saved-password networks first, then by signal strength (strongest first)
  std::sort(networks.begin(), networks.end(), [](const WifiNetworkInfo& a, const WifiNetworkInfo& b) {
    if (a.hasSavedPassword != b.hasSavedPassword) {
      return a.hasSavedPassword;
    }
    return a.rssi > b.rssi;
  });

  realNetworkCount = networks.size();
  appendHiddenNetworkEntry();

  WiFi.scanDelete();

  // Only ever raises a count, so the SD write is rare. SD card operations need the display lock.
  if (!savedApsHeard.empty()) {
    RenderLock lock(*this);
    for (const auto& [ssid, aps] : savedApsHeard) WIFI_STORE.noteApCount(ssid, aps);
  }

  if (autoCycleAfterScan) {
    autoCycleAfterScan = false;
    buildAutoCycleCandidates();
    tryNextAutoCycleCandidate();
    return;
  }

  showListFromTop();
  requestUpdate();
}

void WifiSelectionActivity::appendHiddenNetworkEntry() {
  // Synthetic list entry that lets the user type an SSID that is not broadcast.
  // ESP32 can join hidden APs as long as the SSID is supplied to WiFi.begin().
  WifiNetworkInfo placeholder;
  placeholder.rssi = 0;
  placeholder.isEncrypted = true;  // Treated as encrypted; an empty password still connects open APs
  placeholder.hasSavedPassword = false;
  placeholder.isHiddenPlaceholder = true;
  networks.push_back(std::move(placeholder));
}

void WifiSelectionActivity::selectNetwork(const int index) {
  if (index < 0 || index >= static_cast<int>(networks.size())) {
    return;
  }

  const auto& network = networks[index];

  // Synthetic "Add hidden network..." entry: prompt the user to type the SSID first
  if (network.isHiddenPlaceholder) {
    promptHiddenSsid();
    return;
  }

  selectedSSID = network.ssid;
  selectedRequiresPassword = network.isEncrypted;
  usedSavedPassword = false;
  enteredPassword.clear();
  autoConnecting = false;

  // Check if we have saved credentials for this network
  const auto* savedCred = WIFI_STORE.findCredential(selectedSSID);
  if (savedCred && !savedCred->password.empty() && selectedSSID == passwordSuspectSsid) {
    // The saved-network attempt already failed the way a wrong password does; trying it again
    // would only cost another full timeout.
    LOG_DBG("WIFI", "Saved password for %s failed earlier, asking for it", selectedSSID.c_str());
    promptPasswordEntry(tr(STR_WIFI_SAVED_PASSWORD_WRONG));
    return;
  }
  if (savedCred && !savedCred->password.empty()) {
    // Use saved password - connect directly
    enteredPassword = savedCred->password;
    usedSavedPassword = true;
    LOG_DBG("WiFi", "Using saved password for %s, length: %zu", selectedSSID.c_str(), enteredPassword.size());
    attemptConnection();
    return;
  }

  if (selectedRequiresPassword) {
    promptPasswordEntry();
  } else {
    // Connect directly for open networks
    attemptConnection();
  }
}

void WifiSelectionActivity::promptPasswordEntry(const char* title) {
  // Show password entry
  state = WifiSelectionState::PASSWORD_ENTRY;
  // Don't allow screen updates while changing activity
  startActivityForResult(
      std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, title ? title : tr(STR_ENTER_WIFI_PASSWORD),
                                              "",  // No initial text
                                              64,  // Max password length
                                              InputType::Password),
      [this](const ActivityResult& result) {
        if (result.isCancelled) {
          state = WifiSelectionState::NETWORK_LIST;
        } else {
          enteredPassword = std::get<KeyboardResult>(result.data).text;
          // state will be updated in next loop iteration
        }
      });
}

void WifiSelectionActivity::promptHiddenSsid() {
  selectedSSID.clear();
  selectedRequiresPassword = true;  // Hidden networks are usually encrypted; empty password still joins open APs
  usedSavedPassword = false;
  enteredPassword.clear();
  autoConnecting = false;

  // Suppress rendering during the activity transition (see render()).
  state = WifiSelectionState::HIDDEN_SSID_ENTRY;
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_ENTER_WIFI_SSID),
                                                                 "",  // No initial text
                                                                 32,  // Max SSID length (IEEE 802.11: 32 bytes)
                                                                 InputType::Text),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             state = WifiSelectionState::NETWORK_LIST;
                             return;
                           }
                           selectedSSID = std::get<KeyboardResult>(result.data).text;
                           if (selectedSSID.empty()) {
                             state = WifiSelectionState::NETWORK_LIST;
                           }
                           // Otherwise stay in HIDDEN_SSID_ENTRY; loop() continues the flow.
                         });
}

void WifiSelectionActivity::attemptConnection() {
  state = autoConnecting ? WifiSelectionState::AUTO_CONNECTING : WifiSelectionState::CONNECTING;
  connectionStartTime = millis();
  wifiEventConnectionStartMs.store(connectionStartTime, std::memory_order_relaxed);
  connectedIP.clear();
  connectionError.clear();
  apChoiceTried = false;
  requestUpdate();

  prepareForConnect();
  issueWifiBegin();
}

void WifiSelectionActivity::prepareForConnect() {
  // Before anything touches the radio. WiFi does not work below 80 MHz on this SoC and the idle
  // governor parks the CPU at 10 MHz, so association from there hangs rather than failing — the
  // observed symptom was a dead device after a long-press into KOReader sync, whose hold crossed
  // the idle threshold before the action fired. main.cpp now keeps the clock up while a button is
  // held, which removes that particular trigger; this stays as the guarantee at the point that
  // actually depends on it, for every other way the clock could be low when we get here.
  powerManager.ensureFullSpeed();

  WiFi.persistent(false);  // Credentials are managed by WifiCredentialStore; suppress SDK NVS auto-connect

  // Only switch mode if we're not already STA — the mode setter touches the netif and
  // can take 50+ ms even when "no change" semantically.
  if (WiFi.getMode() != WIFI_STA) {
    WiFi.mode(WIFI_STA);
  }

  // Only do the heavy disconnect(true,true) — which erases NVS and tears down the WPA
  // state machine — when there's actually something to tear down. From a fresh/idle
  // state it's a pure cost (~50–80 ms on this SoC).
  const wl_status_t status = WiFi.status();
  const bool needsReset = (status == WL_CONNECTED) || (status == WL_CONNECT_FAILED) || (status == WL_CONNECTION_LOST) ||
                          (status == WL_NO_SSID_AVAIL);
  if (needsReset) {
    WiFi.disconnect(true, true);
  }

  // Modem sleep OFF for the whole network session. The Arduino core arms WIFI_PS_MIN_MODEM at
  // STA_START, so it is active across the scan/auth/assoc we are about to pay for: the radio
  // dozes between DTIM beacons, and a missed beacon on a weak link is reported as
  // reason=200 (BEACON_TIMEOUT) with assoc=0 -- a ~10 s dead attempt before the driver retries.
  // OtaUpdater already does this for its transfer (WifiPowerSaveGuard); the connect itself is
  // just as beacon-sensitive. Set before begin() so the STA_START handler picks up this value
  // rather than the default. Left off for the session: every network activity here stops the
  // radio outright when it is done, so there is no idle-with-WiFi-up state to save power in.
  WiFi.setSleep(WIFI_PS_NONE);

  // Ranks what the full scan collected, so the strongest AP for the SSID wins. This is what makes
  // dropping the channel/BSSID hint correct on a mesh -- see issueWifiBegin().
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // Use stable base MAC so hostname suffix is deterministic across WiFi states.
  uint8_t baseMac[6];
  readDeviceBaseMac(baseMac);
  String hostname = "CrossPoint-Reader-" + formatMacCompact(baseMac);
  WiFi.setHostname(hostname.c_str());

  applyScanBudget();
}

// Bounds how long the connect-time scan may take.
//
// esp_wifi_set_scan_parameters() is explicit that "the values set using this API are also used
// for scans used while connecting", so this is the real knob for the full sweep issueWifiBegin()
// now always performs -- not a workaround.
//
// Worth being precise about what the cost actually depends on: a scan sits on each channel for a
// fixed dwell and collects whatever answers within it, so the duration is CHANNELS x DWELL and is
// independent of how many SSIDs are in the air. A crowded band costs driver memory for the AP
// record list, not time. At the IDF default of 120 ms a 13-channel sweep is ~1560 ms, which is
// most of the ~2.57 s that unhinted associations used to take (the rest being auth/assoc).
//
// 80 ms was tried here and is back out: it produced exactly the miss this comment used to warn
// about -- "EVT disconnected at 1546 ms: reason=201 (NO_AP_FOUND) assoc=0
// bssid=00-00-00-00-00-00 rssi=-128", an all-zero BSSID meaning the sweep never saw the AP at
// all, followed by the driver's own full re-sweep. A miss costs a whole second sweep (~1.5 s),
// three times what the shorter dwell saves, so the trade only paid when it happened to work.
//
// 120 ms is the IDF default and there is a reason it sits above 100: the standard beacon
// interval IS 100 ms, so a dwell shorter than that is not guaranteed to overlap a single beacon
// on the channel -- it leaves the scan depending on catching the probe response alone, and a
// probe response is one frame that can be lost. Do not go below 100 again without a mechanism
// that does not need to hear a beacon.
//
// home_chan_dwell_time is set to its documented 30 ms minimum: it only matters while already
// associated (returning to the home channel between scanned ones), which is not this path.
void WifiSelectionActivity::applyScanBudget() {
  wifi_scan_default_params_t params = {};
  params.scan_time.active.min = 0;
  params.scan_time.active.max = SCAN_ACTIVE_DWELL_MAX_MS;
  params.scan_time.passive = SCAN_PASSIVE_DWELL_MS;
  params.home_chan_dwell_time = SCAN_HOME_CHAN_DWELL_MS;

  // Requires station mode to have been started (returns ESP_FAIL otherwise), which is why this
  // runs at the end of prepareForConnect() rather than alongside the other WiFi.set* calls.
  const esp_err_t err = esp_wifi_set_scan_parameters(&params);
  if (err != ESP_OK) {
    LOG_DBG("WIFI", "Scan budget not applied (%s); driver defaults apply (~120 ms/channel)", esp_err_to_name(err));
    return;
  }
  LOG_DBG("WIFI", "Scan budget: active<=%u ms/chan, passive %u ms, home dwell %u ms", SCAN_ACTIVE_DWELL_MAX_MS,
          SCAN_PASSIVE_DWELL_MS, SCAN_HOME_CHAN_DWELL_MS);
}

void WifiSelectionActivity::issueWifiBegin() {
  wifiEventAttemptAssociated.store(false, std::memory_order_relaxed);
  wifiEventKeyFailures.store(0, std::memory_order_relaxed);
  wifiEventOtherFailures.store(0, std::memory_order_relaxed);
  // The core's own retries are wanted within an attempt: a key exchange lost once on a weak link
  // gets another go before our timeout. Only an abandoned attempt turns them off.
  WiFi.setAutoReconnect(true);

  // Always a full, signal-sorted scan. The cached channel/BSSID hint that used to shortcut this
  // is gone, and the device data is unambiguous about why:
  //
  //  - It never paid. Hinted association measured 2517/2518/2535 ms against unhinted
  //    2569/2571 ms -- ~40 ms apart, because under WIFI_ALL_CHANNEL_SCAN conf.sta.channel cannot
  //    short-circuit the sweep at all.
  //  - Made to work (WIFI_FAST_SCAN), it became a coin flip: 201 ms when the pinned probe hit,
  //    but "EVT disconnected: reason=201 (NO_AP_FOUND)" at 2462 ms when it missed, with the
  //    driver's own retry then associating 150 ms later. That is the whole of the supposed
  //    "flat ~2.5 s association".
  //  - Unpinning the BSSID to fix that broke AP selection instead: WIFI_FAST_SCAN takes the
  //    FIRST match, and setSortMethod() only ranks what a full scan collected. On a mesh SSID it
  //    attached to a -86 dBm AP on channel 1 in place of the -63 dBm one on channel 11.
  //
  // A full scan sees every AP for the SSID and sort-by-signal picks the strongest, which is the
  // only correct answer on a mesh -- and the cost is bounded by applyScanBudget(), not by how
  // many SSIDs are in the air.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);

  // Reset to DHCP in case a previous attempt left a static config behind.
  WiFi.config(IPAddress(), IPAddress(), IPAddress(), IPAddress());

  const char* pwd = (selectedRequiresPassword && !enteredPassword.empty()) ? enteredPassword.c_str() : nullptr;
  const unsigned long preBeginMs = millis() - connectionStartTime;
  LOG_DBG("WIFI", "WiFi.begin -> %s (scan=all-channel sorted-by-signal, pre-begin %lu ms)", selectedSSID.c_str(),
          preBeginMs);
  joinWatch.start();
  joinBegun = WiFi.begin(selectedSSID.c_str(), pwd) != WL_CONNECT_FAILED;
  if (!joinBegun) {
    LOG_ERR("WIFI", "The radio did not take the join (heap %u, largest %u)", static_cast<unsigned>(ESP.getFreeHeap()),
            static_cast<unsigned>(ESP.getMaxAllocHeap()));
  }
}

bool WifiSelectionActivity::checkCaptivePortal() {
  // Probe a known HTTP endpoint that returns 204 on open internet.
  // Captive portals intercept this and return a redirect (3xx) or 200 with a login page.
  NetworkClient client;
  HTTPClient http;
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setTimeout(5000);
  const unsigned long probeStart = millis();
  LOG_DBG("WIFI", "Captive portal probe start: dns=%s gw=%s rssi=%d", WiFi.dnsIP().toString().c_str(),
          WiFi.gatewayIP().toString().c_str(), WiFi.RSSI());
  if (!http.begin(client, "http://connectivitycheck.gstatic.com/generate_204")) {
    LOG_DBG("WIFI", "Captive portal probe setup failed after %lu ms", millis() - probeStart);
    return false;
  }
  const int code = http.GET();
  String location = http.getLocation();
  http.end();

  if (code < 0) {
    LOG_DBG("WIFI", "Captive portal probe failed after %lu ms (connection error %d, dns=%s)", millis() - probeStart,
            code, WiFi.dnsIP().toString().c_str());
    return false;
  }

  LOG_DBG("WIFI", "Captive portal probe completed after %lu ms (HTTP %d)", millis() - probeStart, code);

  if (code == 204) {
    return false;  // Open internet, no captive portal
  }

  // Any redirect or unexpected 200 means a captive portal is intercepting.
  captivePortalUrl = location.length() > 0 ? location.c_str() : "http://connectivitycheck.gstatic.com/generate_204";
  LOG_DBG("WIFI", "Captive portal detected (HTTP %d), URL: %s", code, captivePortalUrl.c_str());
  return true;
}

void WifiSelectionActivity::checkConnectionStatus() {
  if (state != WifiSelectionState::CONNECTING && state != WifiSelectionState::AUTO_CONNECTING &&
      state != WifiSelectionState::AUTO_CYCLING) {
    return;
  }

  const wl_status_t status = WiFi.status();

  if (status == WL_CONNECTED) {
    // Successfully connected
    joinWatch.stop();
    IPAddress ip = WiFi.localIP();
    char ipStr[16];
    snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);

    LOG_DBG("WIFI", "Connected to %s in %lu ms (rssi=%d ch=%d ip=%s gw=%s mask=%s dns=%s)", selectedSSID.c_str(),
            millis() - connectionStartTime, WiFi.RSSI(), WiFi.channel(), ipStr, WiFi.gatewayIP().toString().c_str(),
            WiFi.subnetMask().toString().c_str(), WiFi.dnsIP().toString().c_str());

    // On a mesh the sweep can have joined a far AP: move to a clearly stronger one if there is.
    // Before the record below, whose AP it reads as the one the last session ended on.
    WifiApChoice::Result apChoice;
    if (!apChoiceTried) {
      apChoiceTried = true;
      apChoice = WifiApChoice::improve(selectedSSID, "WIFI");
    }
    // A failed move can leave no link yet. Carry on as a connect in progress, under the attempt's
    // own timeout, rather than hand over a dead link: that made a web server start with no network
    // and the session end before it began.
    if (WiFi.status() != WL_CONNECTED) {
      LOG_DBG("WIFI", "No link after looking for a better AP; still connecting");
      connectionStartTime = millis();  // the reconnect gets a timeout of its own
      return;
    }
    if (apChoice.moved) {
      ip = WiFi.localIP();
      snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    }
    connectedIP = ipStr;
    autoConnecting = false;
    if (selectedSSID == passwordSuspectSsid) passwordSuspectSsid.clear();

    // Records the AP the connect ended on, for WifiApChoice::improve() next time (connects never
    // shortcut through it: issueWifiBegin() always sweeps every channel), and the IP profile for
    // diagnostics. "Reset info" below clears both, and the AP count.
    // SD card operations need the display lock.
    {
      RenderLock lock(*this);
      WIFI_STORE.setLastConnectedSsid(selectedSSID);
      if (apChoice.apsHeard > 0) WIFI_STORE.noteApCount(selectedSSID, apChoice.apsHeard);
      const uint8_t* actualBssid = WiFi.BSSID();
      int actualChannel = WiFi.channel();
      // A weak AP is not worth remembering: WifiApChoice::improve() listens on the remembered AP's
      // channel first, and a far AP the reader stayed on (because the near one went unheard) would
      // displace the near one it should look for. Keep the AP recorded before.
      const WifiCredential* known = WIFI_STORE.findCredential(selectedSSID);
      if (WiFi.RSSI() < WifiApChoice::WEAK_RSSI && known && known->channel != 0) {
        actualBssid = known->bssid;
        actualChannel = known->channel;
      }
      if (actualBssid && actualChannel > 0 && actualChannel <= 255) {
        const IPAddress gw = WiFi.gatewayIP();
        const IPAddress mask = WiFi.subnetMask();
        const IPAddress dns = WiFi.dnsIP();
        const uint8_t ipBytes[4] = {ip[0], ip[1], ip[2], ip[3]};
        const uint8_t gwBytes[4] = {gw[0], gw[1], gw[2], gw[3]};
        const uint8_t maskBytes[4] = {mask[0], mask[1], mask[2], mask[3]};
        const uint8_t dnsBytes[4] = {dns[0], dns[1], dns[2], dns[3]};
        const time_t nowEpoch = HalClock::now();
        WIFI_STORE.updateConnectionCache(selectedSSID, actualBssid, static_cast<uint8_t>(actualChannel), ipBytes,
                                         gwBytes, maskBytes, dnsBytes,
                                         nowEpoch > 0 ? static_cast<uint32_t>(nowEpoch) : 0u);
      }
    }

    // Only probe for a captive portal on a network that is not saved: one the user just typed the password of, or an
    // open one, where a login page is most likely. A saved network is one we've reached the internet on before, so the
    // probe can only waste time there. It blocks the loop: up to 5 s for the connection and 5 s for the answer, after a
    // name lookup with retries of its own. The store is asked too, because a saved open network picked from the list
    // does not count as a saved password (selectNetwork()).
    const bool passwordTyped = !usedSavedPassword && !enteredPassword.empty();
    const bool openAndNotSaved =
        !usedSavedPassword && enteredPassword.empty() && !WIFI_STORE.hasSavedCredential(selectedSSID);
    // Check for captive portal before declaring success
    if ((passwordTyped || openAndNotSaved) && checkCaptivePortal()) {
      state = WifiSelectionState::CAPTIVE_PORTAL;
      requestUpdate();
      return;
    }

    if (passwordTyped) {
      askToSavePassword();
    } else {
      // Using saved password or open network - complete immediately
      LOG_DBG("WIFI",
              "Connected with saved/open credentials, "
              "completing immediately");
      onComplete(true);
    }
    return;
  }

  const unsigned long elapsed = millis() - connectionStartTime;
  const bool missing = joinWatch.networkMissing();
  const bool associated = wifiEventAttemptAssociated.load(std::memory_order_relaxed);
  const wifi_join::Verdict verdict = wifi_join::judge(joinTarget(), {joinBegun, status, missing, associated, elapsed});
  if (verdict == wifi_join::Verdict::Wait) return;
  if (missing) {
    LOG_INF("WIFI", "%s not found after %u sweeps (+%lu ms)", selectedSSID.c_str(),
            static_cast<unsigned>(wifi_join::MISSING_AFTER_REPORTS), elapsed);
  }

  // Stopped on a failure too, not only on timeout: the core keeps retrying a failed connect by itself.
  abandonConnectAttempt();
  if (usedSavedPassword && passwordLikelyWrong()) passwordSuspectSsid = selectedSSID;
  if (state == WifiSelectionState::AUTO_CONNECTING) {
    // Primary SSID failed — scan and try remaining saved credentials
    autoCycleAfterScan = true;
    startWifiScan();
    return;
  }
  if (state == WifiSelectionState::AUTO_CYCLING) {
    tryNextAutoCycleCandidate();
    return;
  }
  if (askForPasswordIfLikelyWrong()) return;
  connectionError = passwordLikelyWrong() ? tr(STR_AUTH_FAILED) : joinErrorText(verdict);
  state = WifiSelectionState::CONNECTION_FAILED;
  requestUpdate();
}

wifi_join::Target WifiSelectionActivity::joinTarget() const {
  if (state == WifiSelectionState::AUTO_CONNECTING) return wifi_join::Target::Last;
  if (state == WifiSelectionState::AUTO_CYCLING) return wifi_join::Target::Fallback;
  return wifi_join::Target::Picked;
}

// Stops the attempt in flight and keeps it stopped. WiFi.disconnect() alone does not: the Arduino
// core reconnects by itself after every failure it counts as retryable (handshake timeout, no AP
// found, ...), and an attempt still running when we disconnect fails afterwards and starts the
// next one. On a T5S3 with a rejected password the failures went on at 18, 23 and 35 s after the
// 15 s timeout had already shown the error. issueWifiBegin() turns the retries back on.
void WifiSelectionActivity::abandonConnectAttempt() {
  joinWatch.stop();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
}

// The network turned the password down: every failure of the attempt was a failed key
// exchange, and nothing else (no AP found, no beacon, no association) went wrong. A weak link can
// lose a key exchange too, so this is a likelihood, and the prompt for a saved password says "may be
// wrong". For a typed one the failure screen names the authentication, where it named a timeout or a
// general failure (crosspoint-reader PR #4925).
bool WifiSelectionActivity::passwordLikelyWrong() {
  return wifiEventKeyFailures.load(std::memory_order_relaxed) > 0 &&
         wifiEventOtherFailures.load(std::memory_order_relaxed) == 0;
}

// Opens the keyboard for passwordSuspectSsid if the scan found it, selecting its row so that
// Cancel lands there. False, with nothing changed, when there is no such network in range.
bool WifiSelectionActivity::promptForSuspectNetwork() {
  if (passwordSuspectSsid.empty()) return false;
  for (size_t i = 0; i < realNetworkCount; i++) {
    if (networks[i].ssid != passwordSuspectSsid) continue;
    selectedNetworkIndex = static_cast<int>(i);
    selectNetwork(selectedNetworkIndex);  // a suspect network goes to the keyboard, see there
    return true;
  }
  return false;
}

// For a connect the user started: instead of the timeout message and the network options, go
// straight to typing the password, saying why. Cancel returns to the list with the saved password
// kept; a password that works is offered for saving over the old one.
bool WifiSelectionActivity::askForPasswordIfLikelyWrong() {
  if (state != WifiSelectionState::CONNECTING || !usedSavedPassword || !passwordLikelyWrong()) return false;
  LOG_DBG("WIFI", "Saved password for %s rejected (%u key-exchange failures), asking for it", selectedSSID.c_str(),
          static_cast<unsigned>(wifiEventKeyFailures.load(std::memory_order_relaxed)));
  usedSavedPassword = false;
  enteredPassword.clear();
  promptPasswordEntry(tr(STR_WIFI_SAVED_PASSWORD_WRONG));
  return true;
}

void WifiSelectionActivity::loop() {
  // Check scan progress
  if (state == WifiSelectionState::SCANNING) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      WiFi.scanDelete();
      onComplete(false);
      return;
    }
    if (autoCycleAfterScan && mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      // Let the scan finish, but land on the list rather than cycling through saved networks
      LOG_DBG("WIFI", "User stopped auto-connect during scan");
      autoCycleAfterScan = false;
      requestUpdate();
    }
    processWifiScanResults();
    return;
  }

  // Check connection progress
  if (state == WifiSelectionState::CONNECTING || state == WifiSelectionState::AUTO_CONNECTING ||
      state == WifiSelectionState::AUTO_CYCLING) {
    if (isAutoConnectInProgress()) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
        abandonConnectAttempt();
        onComplete(false);
        return;
      }
      if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        showNetworkListFromAutoConnect();
        return;
      }
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      // A manual connect always starts from the list, so Back abandons the attempt and returns
      // there. Without it a hidden SSID that does not exist holds the screen for the whole timeout.
      LOG_DBG("WIFI", "User abandoned connect to %s", selectedSSID.c_str());
      abandonConnectAttempt();
      state = WifiSelectionState::NETWORK_LIST;
      requestUpdate();
      return;
    }
    checkConnectionStatus();
    return;
  }

  // Reached once the hidden-network SSID has been entered (and was non-empty).
  if (state == WifiSelectionState::HIDDEN_SSID_ENTRY) {
    const auto* savedCred = WIFI_STORE.findCredential(selectedSSID);
    if (savedCred && !savedCred->password.empty()) {
      // We already know this hidden network - connect with the saved password
      enteredPassword = savedCred->password;
      usedSavedPassword = true;
      LOG_DBG("WiFi", "Using saved password for hidden network %s", selectedSSID.c_str());
      attemptConnection();
    } else {
      // Prompt for the password (empty password connects to open hidden APs)
      promptPasswordEntry();
    }
    return;
  }

  if (state == WifiSelectionState::PASSWORD_ENTRY) {
    // Reach here once password entry finished in subactivity
    attemptConnection();
    return;
  }

  // Handle captive portal state - user must authorize on another device
  if (state == WifiSelectionState::CAPTIVE_PORTAL) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      // User says they've completed browser auth - proceed as connected
      if (!usedSavedPassword && !enteredPassword.empty()) {
        askToSavePassword();
      } else {
        onComplete(true);
      }
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      WiFi.disconnect();
      startWifiScan();
    }
    return;
  }

  // Handle connected state (should not normally be reached - connection
  // completes immediately)
  if (state == WifiSelectionState::CONNECTED) {
    // Safety fallback - immediately complete
    onComplete(true);
    return;
  }

  // Handle connection failed state
  if (state == WifiSelectionState::CONNECTION_FAILED) {
    const bool confirmPressed = mappedInput.wasPressed(MappedInputManager::Button::Confirm);
    // Joined with its saved password: the key is labelled Options then, where the password can be forgotten.
    if (confirmPressed && usedSavedPassword) {
      promptNetworkOptions();
      return;
    }
    if (confirmPressed || mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      state = WifiSelectionState::NETWORK_LIST;
      requestUpdate();
      return;
    }
  }

  // Handle network list state
  if (state == WifiSelectionState::NETWORK_LIST) {
    // Check for Back button to exit (cancel)
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      onComplete(false);
      return;
    }

    // Check for Confirm button to select network or rescan
    if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      if (!networks.empty()) {
        selectNetwork(selectedNetworkIndex);
      } else {
        startWifiScan();
      }
      return;
    }

    if (mappedInput.wasLogicalPressed(MappedInputManager::Direction::Right)) {
      startWifiScan();
      return;
    }

    const bool leftPressed = mappedInput.wasLogicalPressed(MappedInputManager::Direction::Left);
    if (leftPressed) {
      const bool hasSavedPassword = !networks.empty() && networks[selectedNetworkIndex].hasSavedPassword;
      if (hasSavedPassword) {
        selectedSSID = networks[selectedNetworkIndex].ssid;
        promptNetworkOptions();
        return;
      }
    }

    // Handle navigation
    // Step on logical Up/Down only: logical Left opens the saved-network options and logical Right
    // rescans (handled above), so they must not also move the selection. The page jump is the
    // double-click on Up/Down.
    buttonNavigator.onNextList(ButtonNavigator::getStepNextButtons(), selectedNetworkIndex,
                               static_cast<int>(networks.size()), [this] { requestUpdate(); });
    buttonNavigator.onPreviousList(ButtonNavigator::getStepPreviousButtons(), selectedNetworkIndex,
                                   static_cast<int>(networks.size()), [this] { requestUpdate(); });
  }
}

std::string WifiSelectionActivity::getSignalStrengthIndicator(const int32_t rssi) const {
  // Convert RSSI to signal bars representation
  if (rssi >= -50) {
    return "||||";  // Excellent
  }
  if (rssi >= -60) {
    return " |||";  // Good
  }
  if (rssi >= -70) {
    return "  ||";  // Fair
  }
  return "   |";  // Very weak
}

void WifiSelectionActivity::render(RenderLock&&) {
  // Don't render while a child has the screen: the keyboard (we're just transitioning back from it),
  // the save-password question or the network-options question.
  if (state == WifiSelectionState::PASSWORD_ENTRY || state == WifiSelectionState::HIDDEN_SSID_ENTRY ||
      state == WifiSelectionState::SAVE_PROMPT || state == WifiSelectionState::FORGET_PROMPT) {
    return;
  }

  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  // From the top of the content area the state's hint strips leave (the list labels the side keys
  // too): opened from KOReader sync over the reader, or from the weather screen, this screen can be
  // in another orientation, where a strip lies across the logical top.
  const Rect header = UITheme::getHeaderRect(renderer, true, state == WifiSelectionState::NETWORK_LIST);

  // Draw header. Sized for the longest translation in UTF-8 bytes, not the English string:
  // Belarusian "Знойдзена сетак: %zu" is 36 bytes on its own, so a 32-byte buffer truncated it.
  char countStr[64];
  snprintf(countStr, sizeof(countStr), tr(STR_NETWORKS_FOUND), realNetworkCount);
  GUI.drawHeader(renderer, header, tr(STR_WIFI_NETWORKS), countStr);
  // A compact captive-portal page spends the sub-header's height on its code instead.
  if (state != WifiSelectionState::CAPTIVE_PORTAL || !PanelMetrics::COMPACT) {
    GUI.drawSubHeader(renderer, Rect{header.x, header.y + header.height, header.width, metrics.tabBarHeight},
                      cachedMacAddress.c_str());
  }

  switch (state) {
    case WifiSelectionState::AUTO_CONNECTING:
    case WifiSelectionState::AUTO_CYCLING:
      renderConnecting();
      break;
    case WifiSelectionState::SCANNING:
      renderConnecting();  // Reuse connecting screen with different message
      break;
    case WifiSelectionState::NETWORK_LIST:
      renderNetworkList(countStr);
      break;
    case WifiSelectionState::HIDDEN_SSID_ENTRY:
      // Transitioning to/from the SSID keyboard subactivity - nothing to draw
      break;
    case WifiSelectionState::CONNECTING:
      renderConnecting();
      break;
    case WifiSelectionState::CONNECTED:
      renderConnected();
      break;
    case WifiSelectionState::CONNECTION_FAILED:
      renderConnectionFailed();
      break;
    case WifiSelectionState::CAPTIVE_PORTAL:
      renderCaptivePortal();
      break;
  }

  renderer.displayBuffer();
}

void WifiSelectionActivity::renderNetworkList(const char* headerSubtitle) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, true);
  // Under the sub-header render() draws below the header, and above the header subtitle's line.
  const Rect body = UITheme::getBodyRect(renderer, true, true, headerSubtitle);
  const int bodyBottom = body.y + body.height;

  if (networks.empty()) {
    // No networks found or scan failed
    const auto height = renderer.getLineHeight(UI_10_FONT_ID);
    const auto top = (contentRect.y + contentRect.height - height) / 2;
    const int below = GUI.drawBodyText(renderer, body, top, tr(STR_NO_NETWORKS));
    GUI.drawBodyText(renderer, body, below + 10, tr(STR_PRESS_OK_SCAN), {.fontId = SMALL_FONT_ID});
  } else {
    const int contentTop = body.y + metrics.tabBarHeight;
    const int contentHeight = bodyBottom - contentTop - metrics.verticalSpacing * 2;
    GUI.drawList(
        renderer, Rect{contentRect.x, contentTop, contentRect.width, contentHeight}, static_cast<int>(networks.size()),
        selectedNetworkIndex,
        [this](int index) {
          const auto& network = networks[index];
          return network.isHiddenPlaceholder ? std::string(tr(STR_ADD_HIDDEN_NETWORK)) : network.ssid;
        },
        nullptr, nullptr,
        [this](int index) {
          const auto& network = networks[index];
          if (network.isHiddenPlaceholder) {
            return std::string();
          }
          return std::string(network.hasSavedPassword ? "+ " : "") + (network.isEncrypted ? "* " : "") +
                 getSignalStrengthIndicator(network.rssi);
        });
  }

  GUI.drawHelpText(renderer, Rect{contentRect.x, bodyBottom - metrics.contentSidePadding - 15, contentRect.width, 20},
                   tr(STR_NETWORK_LEGEND));

  const bool hasSavedPassword = !networks.empty() && networks[selectedNetworkIndex].hasSavedPassword;
  const char* optionsLabel = hasSavedPassword ? tr(STR_OPTIONS_BUTTON) : "";

  // Options/Retry ride logical Left/Right and the step rides logical Up/Down, so in landscape the
  // two pairs change places along with the labels — hence both hint strips, and the side gutter
  // reserved above.
  const auto hints = mappedInput.mapHints(tr(STR_BACK), tr(STR_CONNECT), optionsLabel, tr(STR_RETRY), tr(STR_DIR_UP),
                                          tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);
}

void WifiSelectionActivity::renderConnecting() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int statusWidth = renderer.getScreenWidth() - metrics.contentSidePadding * 2;
  const auto pageHeight = renderer.getScreenHeight();
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = (pageHeight - height) / 2;
  const bool autoConnect = isAutoConnectInProgress();
  const Rect body = UITheme::getBodyRect(renderer, true, false);

  if (state == WifiSelectionState::SCANNING) {
    GUI.drawBodyText(renderer, body, top, autoConnect ? tr(STR_FINDING_SAVED_WIFI) : tr(STR_SCANNING));
  } else {
    // Bottom-aligned on the line the single-line title used to sit on, so a wrapped title grows
    // upwards and never runs into the SSID below it.
    const BodyText::Style titleStyle{.fontId = UI_12_FONT_ID, .bold = true};
    const int titleBottom = top - 40 + renderer.getLineHeight(UI_12_FONT_ID);
    const auto title = GUI.fitBodyText(renderer, body, autoConnect ? tr(STR_CONNECTING_SAVED_WIFI) : tr(STR_CONNECTING),
                                       titleBottom - body.y, titleStyle);
    GUI.drawFittedText(renderer, body, titleBottom - BodyText::heightOf(renderer, title), title, titleStyle);

    // Cut to the width it is drawn in, not to a byte count: the prefix is translated, and a byte
    // count could split a multi-byte character of the SSID. Ported from crosspoint-reader PR #4079
    // (Tuan Q. Nguyen).
    const std::string ssidInfo =
        renderer.truncatedText(UI_10_FONT_ID, (std::string(tr(STR_TO_PREFIX)) + selectedSSID).c_str(), statusWidth);
    renderer.drawCenteredText(UI_10_FONT_ID, top, ssidInfo.c_str());
  }

  // Back cancels in every phase shown here (a manual connect returns to the list); while the
  // saved-network flow runs on its own, Confirm also stops it and shows the list.
  const auto labels = mappedInput.mapLabels(tr(STR_CANCEL), autoConnect ? tr(STR_SHOW_NETWORKS) : "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::renderConnected() const {
  const auto pageHeight = renderer.getScreenHeight();
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = (pageHeight - height * 4) / 2;

  renderer.drawCenteredText(UI_12_FONT_ID, top - 30, tr(STR_CONNECTED), true, EpdFontFamily::BOLD);

  // By width, as in renderConnecting().
  const auto& metrics = UITheme::getInstance().getMetrics();
  const std::string ssidInfo =
      renderer.truncatedText(UI_10_FONT_ID, (std::string(tr(STR_NETWORK_PREFIX)) + selectedSSID).c_str(),
                             renderer.getScreenWidth() - metrics.contentSidePadding * 2);
  renderer.drawCenteredText(UI_10_FONT_ID, top + 10, ssidInfo.c_str());

  const std::string ipInfo = std::string(tr(STR_IP_ADDRESS_PREFIX)) + connectedIP;
  renderer.drawCenteredText(UI_10_FONT_ID, top + 40, ipInfo.c_str());

  // Use centralized button hints
  const auto labels = mappedInput.mapLabels("", tr(STR_DONE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::renderConnectionFailed() const {
  const auto pageHeight = renderer.getScreenHeight();
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = (pageHeight - height * 2) / 2;

  const Rect body = UITheme::getBodyRect(renderer, true, false);
  const int below =
      GUI.drawBodyText(renderer, body, top - 20, tr(STR_CONNECTION_FAILED), {.fontId = UI_12_FONT_ID, .bold = true});
  GUI.drawBodyText(renderer, body, std::max(top + 20, below), connectionError.c_str());

  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), usedSavedPassword ? tr(STR_OPTIONS_BUTTON) : tr(STR_DONE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::renderCaptivePortal() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);

  const int pageWidth = renderer.getScreenWidth();
  const int maxWidth = pageWidth - metrics.contentSidePadding * 2;
  constexpr bool compact = PanelMetrics::COMPACT;
  const int sp = compact ? QrUtils::compactSpacing() : metrics.verticalSpacing;
  constexpr int QR_SIZE = 320;

  // The texts are fitted first, so that everything can be centred and the code gets the room they leave.
  const BodyText::Style titleStyle{.fontId = UI_12_FONT_ID, .bold = true};
  const BodyText::Style urlStyle{.fontId = SMALL_FONT_ID};
  constexpr int MAX_TITLE_LINES = 3;
  constexpr int MAX_HINT_LINES = 6;
  constexpr int MAX_URL_LINES = 10;
  const std::string hintText = std::string(tr(STR_CAPTIVE_PORTAL_HINT_1)) + " " + tr(STR_CAPTIVE_PORTAL_HINT_2);
  const auto title = GUI.fitBodyText(renderer, contentRect, tr(STR_CAPTIVE_PORTAL_DETECTED),
                                     MAX_TITLE_LINES * renderer.getLineHeight(UI_12_FONT_ID), titleStyle);
  const auto hint =
      GUI.fitBodyText(renderer, contentRect, hintText.c_str(), MAX_HINT_LINES * renderer.getLineHeight(UI_10_FONT_ID));
  const auto url = GUI.fitBodyText(renderer, contentRect, captivePortalUrl.c_str(),
                                   MAX_URL_LINES * renderer.getLineHeight(SMALL_FONT_ID), urlStyle);

  const int textHeight = BodyText::heightOf(renderer, title) + sp + BodyText::heightOf(renderer, hint) + sp +
                         sp  // under the QR code
                         + BodyText::heightOf(renderer, url);

  // Centred under the header and the sub-header that render() always draws above us. The code gives
  // way when the room is short -- landscape (from the weather screen, or over the reader), or a long
  // portal URL -- instead of the stack growing up over the header: centred alone, its title landed
  // on the sub-header there.
  const Rect header = UITheme::getHeaderRect(renderer);
  const int contentTop = header.y + header.height + (compact ? 0 : metrics.tabBarHeight);
  const int room = contentRect.y + contentRect.height - contentTop;
  const int qrSize = std::max(0, std::min({QR_SIZE, maxWidth, room - textHeight}));
  int y = contentTop + std::max(0, (room - textHeight - qrSize) / 2);

  y = GUI.drawFittedText(renderer, contentRect, y, title, titleStyle) + sp;
  y = GUI.drawFittedText(renderer, contentRect, y, hint) + sp;

  const int qrX = contentRect.x + (contentRect.width - qrSize) / 2;
  QrUtils::drawQrCode(renderer, Rect{qrX, y, qrSize, qrSize}, captivePortalUrl);
  y += qrSize + sp;

  GUI.drawFittedText(renderer, contentRect, y, url, urlStyle);

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_CAPTIVE_PORTAL_DONE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

// A network the reader just typed a password for: ask whether to keep it. Either answer finishes
// the selection connected; Back answers No. With the list full there is nothing to ask: Yes kept
// nothing and said nothing, and the password was asked for again the next time.
void WifiSelectionActivity::askToSavePassword() {
  if (!WIFI_STORE.hasRoomFor(selectedSSID)) {
    ToggleNotice::showMessage(tr(STR_WIFI_LIST_FULL), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
    onComplete(true);
    return;
  }
  state = WifiSelectionState::SAVE_PROMPT;
  ConfirmationActivity::Question question;
  question.title = tr(STR_CONNECTED);
  question.headline = tr(STR_SAVE_PASSWORD);
  question.message = std::string(tr(STR_NETWORK_PREFIX)) + selectedSSID;
  question.cancelLabel = StrId::STR_NO;
  question.acceptLabel = StrId::STR_YES;
  startActivityForResult(std::make_unique<ConfirmationActivity>(renderer, mappedInput, std::move(question)),
                         [this](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             RenderLock lock(*this);
                             if (!WIFI_STORE.addCredential(selectedSSID, enteredPassword)) {
                               ToggleNotice::showMessage(tr(STR_SD_CARD_ERROR), ToggleNotice::Stays::MustBeSeen,
                                                         /*afterFrame=*/true);
                             }
                           }
                           onComplete(true);
                         });
}

// A saved network's options: forget it, or only reset what was recorded about its connections.
// Every answer, Cancel included, rescans and returns to the list; Back answers Cancel.
void WifiSelectionActivity::promptNetworkOptions() {
  state = WifiSelectionState::FORGET_PROMPT;
  ConfirmationActivity::Question question;
  question.title = tr(STR_NETWORK_OPTIONS);
  question.headline = selectedSSID;
  question.message =
      std::string(tr(STR_RESET_INFO_BUTTON)) + ": " + tr(STR_RESET_INFO_DESC) + "\n" + tr(STR_FORGET_AND_REMOVE);
  question.alternateLabel = StrId::STR_RESET_INFO_BUTTON;
  question.acceptLabel = StrId::STR_FORGET_BUTTON;
  startActivityForResult(std::make_unique<ConfirmationActivity>(renderer, mappedInput, std::move(question)),
                         [this](const ActivityResult& result) { onNetworkOptionsAnswer(result); });
}

void WifiSelectionActivity::onNetworkOptionsAnswer(const ActivityResult& result) {
  if (!result.isCancelled) {
    RenderLock lock(*this);
    const auto* answer = std::get_if<ConfirmResult>(&result.data);
    if (answer && answer->alternate) {
      // Reset info: drop the recorded AP (BSSID/channel), the AP count and IP/gw/mask/DNS but keep
      // the saved password. Connects do a full scan + DHCP regardless; what changes is what
      // WifiApChoice::improve() knows: it relearns whether the network is a mesh, and which AP is
      // the one to be on.
      WIFI_STORE.clearConnectionCache(selectedSSID);
    } else {
      WIFI_STORE.removeCredential(selectedSSID);
      // Update the network list to reflect the change
      const auto network = find_if(networks.begin(), networks.end(),
                                   [this](const WifiNetworkInfo& net) { return net.ssid == selectedSSID; });
      if (network != networks.end()) {
        network->hasSavedPassword = false;
      }
    }
  }
  startWifiScan();
}

void WifiSelectionActivity::onComplete(const bool connected) {
  ActivityResult result;
  result.isCancelled = !connected;
  if (connected) {
    result.data = WifiResult{true, selectedSSID, connectedIP};
    // A clock without a chip (the X4's) loses time in every sleep with Use Clock off, and drifts in the others: each
    // join sets it. Here and not at the session's end, so the files the session writes get the right date. On a
    // network without NTP this holds the screen for a second, and without internet for up to two more.
    if (clockSync == ClockSync::AtJoin) {
      HalClock::syncNtpIfSoftwareClock(SETTINGS.ntpServer, HalClock::NtpWait::Brief);
    }
    // Online: the plugins' queued events go out (util/PluginEvents.h), a few at most, with their popups. Every join
    // ends here, File Transfer's too.
    plugin_events::drain(&renderer);
  }
  setResult(std::move(result));
  finish();
}

ListRowTap::Result WifiSelectionActivity::selectListRow(const int index) {
  // `state` is read on the loop task and may have moved on since the render that recorded the
  // band: only the list state draws these rows.
  if (state != WifiSelectionState::NETWORK_LIST) return ListRowTap::Result::Rejected;
  return ListRowTap::apply(index, static_cast<int>(networks.size()), selectedNetworkIndex);
}

bool WifiSelectionActivity::pageList(ListPageDirection /*direction*/) { return true; }
