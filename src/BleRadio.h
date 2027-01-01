#pragma once

#include <HalCapabilities.h>

#include <cstddef>
#include <cstdint>

#include "BleRemoteKeyTable.h"

// The one owner of the Bluetooth LE radio: the only code that starts, polls and stops the SDK's BleKeyboardHost
// (BleHid). Loop task, no task of its own; the rules it follows are BleRadioPolicy.h. On the C3 the radio's heap is a
// pool in the secondary framebuffer, held as a standing lend (HalDisplay::lendSecondaryBufferStanding), and whatever
// needs the block back stops the radio from its own task (the render task's section build, say) through the lend's
// callback; a mutex keeps that stop and the loop task's calls apart.
//
// It is up while the user has the remote switched on (SETTINGS.bleRemote) and a remote saved, or the Bluetooth Remote
// screen is open (BleRadioPolicy::decide). It stays up through the reader's background Wi-Fi (its KOReader sync) where
// the heap has room, steps aside for it where not, and waits while a Wi-Fi screen is open or USB Drive has the card. It
// stops before deep sleep, and after BleRadioPolicy::kIdleNoLinkMs with no remote linked, until a book opens, a key is
// pressed in one, or the screen opens.
//
// While the radio is up the chip stays out of light sleep, and the CPU clock waits at 80 MHz on every board — keeping
// the 80 MHz APB clock the controller needs (HalPowerManager::setRadioActive) while still stepping down from full speed
// on both C3 and S3.
//
// On the C3 (lib/hal/HalBlePool.h) it is up in a book and on the Bluetooth Remote screen only (Home lends the same
// block to its cover decodes), and once something has taken the block back it starts again when the block is home and
// the screen has settled, the page on the panel (BleRadioPolicy::poolReady). It never runs beside Wi-Fi there
// (BleRadioPolicy::runsBesideWifi): Wi-Fi up stops it, and nothing starts it until Wi-Fi is off.
//
// Builds without a BLE host linked (HalCapabilities::hasBleRadio() false: the release envs) get the inline stubs below,
// so callers need no #if and those builds link no Bluetooth code; they do not compile src/BleRadio.cpp at all ([base]
// build_src_filter in platformio.ini says why).
namespace BleRadio {

enum class StartResult : uint8_t {
  None,  // no start asked since boot
  Started,
  AlreadyOn,
  Unsupported,   // this build links no BLE host
  StorageBusy,   // USB Drive has the card
  HeapLow,       // BleRadioPolicy::beforeStart
  HeapInPieces,  // BleRadioPolicy::beforeStart
  RolledBack,    // came up, then BleRadioPolicy::afterStart took it down again
  BeginFailed,   // BleHid.begin() refused
  Stopping,      // an earlier stop has not finished
  BufferBusy,    // the C3: the secondary framebuffer, the radio's pool, is lent to something else
  PoolFailed,    // the C3: no pool in the block, or the controller's allocations were not routed to it
};

enum class StopReason : uint8_t {
  None,  // never stopped since boot
  Requested,
  IdleNoLink,
  Sleep,
  ExclusiveStorage,
  RolledBack,
  Unwanted,   // the user switched the remote off
  WifiOn,     // Wi-Fi came up; the radio starts again once it is gone
  Reclaimed,  // the C3: something needed the secondary framebuffer back (a section build, a release, sleep)
};

// What the loop task knows on a pass (main.cpp builds it).
struct Scene {
  bool wanted = false;            // the user switched the remote on (SETTINGS.bleRemote)
  bool exclusiveStorage = false;  // USB Drive holds the card (ActivityManager::requiresExclusiveStorageLoop())
  bool wifiOn = false;            // Wi-Fi is up
  bool wifiForeground = false;    // a screen that uses Wi-Fi is open (ActivityManager::wifiActivityOnStack())
  bool inReader = false;          // a book is open (ActivityManager::isReaderActivity())
  bool localKey = false;          // one of the device's own keys went up this pass
};

// A remote: found by a search, saved (bonded), or linked. Valid until the next call into BleRadio.
struct Peer {
  const char* addr = "";
  const char* name = "";
};

struct Status {
  bool supported = false;
  bool on = false;        // begin() succeeded and no stop has finished since
  bool stopping = false;  // a stop that end() has not finished yet
  bool linked = false;
  bool connecting = false;
  uint8_t bonds = 0;
  uint32_t starts = 0;    // radios that stayed up
  uint32_t refusals = 0;  // starts refused or rolled back
  StartResult lastStart = StartResult::None;
  StopReason lastStop = StopReason::None;
  bool idleStopped = false;  // stopped for idleness, until a book opens, a key is pressed in one, or the screen opens
  bool wifiPaused = false;   // wanted, and off for Wi-Fi: a Wi-Fi screen, or a background session it stepped aside for
  // Internal RAM around the last start that reached begin(): before it and right after it.
  size_t freeBefore = 0;
  size_t largestBefore = 0;
  size_t freeAfter = 0;
  size_t largestAfter = 0;
  uint32_t lastBeginMs = 0;  // how long the last begin() took
  uint32_t lastEndMs = 0;    // how long the last finished stop took
  // The C3's pool (lib/hal/HalBlePool.h): whether this build has it, what is allocated in it now and at most since the
  // radio last started, the allocations it could not take, and how often the block was asked back since boot.
  bool pooled = false;
  size_t poolUsed = 0;
  size_t poolPeak = 0;
  uint32_t poolSpills = 0;
  uint32_t reclaims = 0;
};

const char* name(StartResult result);
const char* name(StopReason reason);

// The last start was refused or rolled back for want of memory.
constexpr bool refusedForMemory(const Status& s) {
  return s.lastStart == StartResult::HeapLow || s.lastStart == StartResult::HeapInPieces ||
         s.lastStart == StartResult::RolledBack;
}

#if FREEINK_CAP_BLE_HID_HOST
// The serial test API's start: the radio stays up whatever the setting says (until stop(), the idle time, USB Drive
// or sleep). Everything else asks through the setting, which service() follows.
StartResult start();
// Stops the radio, waiting at most about a second for the SDK to leave a connect or pairing wait; a stop that took
// longer is finished by service(). A radio that is off is left alone. Ends a serial start.
void stop(StopReason reason);
// Every loop pass: starts a wanted radio (BleRadioPolicy::decide), stops one nobody wants, polls the SDK.
void service(const Scene& scene);
Status status();

// A background Wi-Fi session (the reader's KOReader sync) is about to start and the heap with the radio up has no room
// for it: the radio stops now, waiting at most about a second, and stays off until that session is over
// (BleRadioPolicy::kWifiYieldHoldMs if Wi-Fi never comes up). True when the radio is off on return. Loop task only.
bool yieldForWifi();

// The Bluetooth Remote screen (src/activities/settings/BleRemoteActivity). Loop task only.
// While it is open the radio does not stop for idleness, starts with no remote saved yet, and a stop for idleness ends.
void setScreenOpen(bool open);
// A search for remotes, `ms` long; false while the radio is off.
bool scan(uint32_t ms);
void stopScan();
bool scanning();
// What the search found: remotes that advertise the HID service first, then the other named devices; saved ones out.
uint8_t foundCount();
Peer found(uint8_t index);
// Pairs with a found remote (Just Works); it becomes a saved one once it links.
bool pair(const char* addr);
// The remotes saved (bonded) on this device, whether the radio is on or off.
uint8_t savedRemoteCount();
Peer savedRemote(uint8_t index);
// Forgets a saved remote and the keys taught to it; false while the radio is off (the SDK deletes the bond through the
// stack).
bool forget(const char* addr);
Peer linked();
// The last connect failure (the SDK's words) or passkey to type, kept until the next search or pairing.
bool lastFailure(char* out, size_t outLen);
bool passkey(uint32_t& out);

// The Remote Keys screen: the keys taught to the linked remote (BleRemoteKeyTable.h), kept on the card by its address
// (BleRemoteKeyFile.h). Loop task only.
// While catching, the linked remote's presses are kept for takeCaughtKey() instead of pressing buttons.
void catchKeys(bool on);
bool takeCaughtKey(BleRemoteKeys::CaughtKey& out);
// The linked remote's taught keys; empty with no remote linked.
BleRemoteKeys::KeyTable taughtKeys();
// Teaches a key to the linked remote's slot, or clears one slot or all of them; saved on the card at once. False with
// no remote linked or when the card refused, and then nothing changed.
bool teachKey(BleRemoteKeys::Slot slot, const BleRemoteKeys::CaughtKey& key);
bool clearKey(BleRemoteKeys::Slot slot);
bool clearKeys();
#else
inline StartResult start() { return StartResult::Unsupported; }
inline void stop(StopReason) {}
inline void service(const Scene&) {}
inline bool yieldForWifi() { return true; }
inline Status status() {
  Status out;
  out.supported = HalCapabilities::hasBleRadio();
  return out;
}
inline void setScreenOpen(bool) {}
inline bool scan(uint32_t) { return false; }
inline void stopScan() {}
inline bool scanning() { return false; }
inline uint8_t foundCount() { return 0; }
inline Peer found(uint8_t) { return {}; }
inline bool pair(const char*) { return false; }
inline uint8_t savedRemoteCount() { return 0; }
inline Peer savedRemote(uint8_t) { return {}; }
inline bool forget(const char*) { return false; }
inline Peer linked() { return {}; }
inline bool lastFailure(char*, size_t) { return false; }
inline bool passkey(uint32_t&) { return false; }
inline void catchKeys(bool) {}
inline bool takeCaughtKey(BleRemoteKeys::CaughtKey&) { return false; }
inline BleRemoteKeys::KeyTable taughtKeys() { return {}; }
inline bool teachKey(BleRemoteKeys::Slot, const BleRemoteKeys::CaughtKey&) { return false; }
inline bool clearKey(BleRemoteKeys::Slot) { return false; }
inline bool clearKeys() { return false; }
#endif

}  // namespace BleRadio
