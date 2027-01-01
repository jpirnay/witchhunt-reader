#include "BleRadio.h"

#if FREEINK_CAP_BLE_HID_HOST
#include <Arduino.h>
#include <BleKeyboardHost.h>
#include <FileReplace.h>
#include <GfxRenderer.h>
#include <HalBlePool.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <nimble/porting/nimble/include/syscfg/syscfg.h>
#include <strings.h>

#include <optional>

#include "BleRadioPolicy.h"
#include "BleRemoteKeyFile.h"
#include "BleRemoteKeys.h"
#include "ButtonEventManager.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "activities/Activity.h"  // complete before ActivityManager.h, which holds activities by unique_ptr
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"

extern GfxRenderer renderer;  // main.cpp: the C3's pool is its secondary framebuffer
#endif

#include <cstdio>
#include <cstring>
#include <string>

extern MappedInputManager mappedInputManager;  // main.cpp

static_assert(BleRemoteKeys::kHoldMs == ButtonEventManager::LONG_PRESS_MS,
              "a remote's hold must be the hardware buttons' long press");

// A remote NimBLE has no room for makes it delete another one's keys, while the SDK goes on listing that one as paired.
static_assert(MYNEWT_VAL(BLE_STORE_MAX_BONDS) >= freeink::BleKeyboardHost::kMaxBonds &&
                  MYNEWT_VAL(BLE_STORE_MAX_CSFCS) >= freeink::BleKeyboardHost::kMaxBonds,
              "NimBLE must keep the keys of every remote the SDK lists");

namespace BleRadio {

const char* name(const StartResult result) {
  switch (result) {
    case StartResult::None:
      return "None";
    case StartResult::Started:
      return "Started";
    case StartResult::AlreadyOn:
      return "AlreadyOn";
    case StartResult::Unsupported:
      return "Unsupported";
    case StartResult::StorageBusy:
      return "StorageBusy";
    case StartResult::HeapLow:
      return "HeapLow";
    case StartResult::HeapInPieces:
      return "HeapInPieces";
    case StartResult::RolledBack:
      return "RolledBack";
    case StartResult::BeginFailed:
      return "BeginFailed";
    case StartResult::Stopping:
      return "Stopping";
    case StartResult::BufferBusy:
      return "BufferBusy";
    case StartResult::PoolFailed:
      return "PoolFailed";
  }
  return "?";
}

const char* name(const StopReason reason) {
  switch (reason) {
    case StopReason::None:
      return "None";
    case StopReason::Requested:
      return "Requested";
    case StopReason::IdleNoLink:
      return "IdleNoLink";
    case StopReason::Sleep:
      return "Sleep";
    case StopReason::ExclusiveStorage:
      return "ExclusiveStorage";
    case StopReason::RolledBack:
      return "RolledBack";
    case StopReason::Unwanted:
      return "Unwanted";
    case StopReason::WifiOn:
      return "WifiOn";
    case StopReason::Reclaimed:
      return "Reclaimed";
  }
  return "?";
}

#if FREEINK_CAP_BLE_HID_HOST
namespace {

// The name a remote sees for this reader while it pairs.
constexpr const char* kHostName = "Witch Reader";
// How long stop() waits for the SDK to leave a connect, pairing or discovery wait (BleKeyboardHost::end() caps the
// wait at 2 s). A stop that takes longer is finished by service().
constexpr uint32_t kStopWaitMs = 1000;

// All of it is the loop task's: start(), stop(), service() and status() are called from there alone.
Status state;
bool exclusiveStorage = false;  // the last service() pass's answer
uint32_t idleSinceMs = 0;       // the start, or the last pass a remote was linked
StopReason pendingStop = StopReason::None;
uint32_t stopStartedMs = 0;
BleRemoteKeys::Router router;  // routeInput()
bool routerLinked = false;     // the link state the router was last told about
bool pressesOnly = false;      // the linked remote's kind as last kept (keepRemoteKind())
// catchKeys(): the Remote Keys screen takes the linked remote's next press.
BleRemoteKeys::Catcher catcher;
bool catching = false;
bool hasCaught = false;
BleRemoteKeys::CaughtKey caught;

bool serialStart = false;  // start(): up whatever the setting says, until stop(Requested)
// yieldForWifi(): the radio stepped aside for a background Wi-Fi session, and stays off until it is over.
bool wifiYield = false;
bool yieldSawWifi = false;  // the session's Wi-Fi came up since the yield
uint32_t yieldAtMs = 0;
bool screenOpen = false;   // setScreenOpen()
bool idleLatched = false;  // stopped for idleness, and nothing has woken it since
bool refused = false;      // a start refused since the last one that stayed up
uint32_t refusedAtMs = 0;
bool wasInReader = false;  // the last pass's Scene, for its edges
bool wasWanted = false;
// The SDK's bond table holds this many remotes; -1 until it is read (with the radio off that reads NVS, so once).
int savedCount = -1;
// A search cancels the SDK's reconnect plan for the saved remotes: it is armed again when the search ends.
bool rearmAfterScan = false;
// What the SDK reported once (its take* calls consume it), kept for the screen until the next search or pairing.
char failure[48] = {};
bool hasFailure = false;
uint32_t pendingPasskey = 0;
bool hasPasskey = false;

// --- The C3's pool (lib/hal/HalBlePool.h) ---
//
// The radio's heap is the secondary framebuffer, a standing lend. Whatever needs the block back calls onReclaim() from
// its own task (the render task's section build, the loop task's sleep screen or Wi-Fi trim), and the radio stops
// there. Everything else here runs on the loop task; the two share the radio under radioMutex. Lock order for a
// blocking take: the render lock, then radioMutex. The loop task holds radioMutex for its calls and only ever tries the
// render lock under it (takePool, givePoolBack).
constexpr bool kPooled = HalBlePool::kBuilt;
SemaphoreHandle_t radioMutex = nullptr;  // created by the first guard, on the loop task, before any lend exists
uint8_t* poolBlock = nullptr;            // the lent block while the pool is attached
bool poolReturnPending = false;          // the radio stopped, but the render lock was busy: service() gives it back
uint32_t reclaimCount = 0;
bool bufferWasHome = false;  // the last pass's hasSecondaryBuffer(), for when the block came home
uint32_t bufferHomeSinceMs = 0;

class RadioGuard {
 public:
  explicit RadioGuard(const TickType_t wait = portMAX_DELAY) {
    if (!kPooled) return;
    if (radioMutex == nullptr) radioMutex = xSemaphoreCreateRecursiveMutex();
    owned_ = radioMutex != nullptr && xSemaphoreTakeRecursive(radioMutex, wait) == pdTRUE;
  }
  ~RadioGuard() {
    if (owned_) xSemaphoreGiveRecursive(radioMutex);
  }
  RadioGuard(const RadioGuard&) = delete;
  RadioGuard& operator=(const RadioGuard&) = delete;
  // Always true where there is no pool: nothing else runs the radio there.
  bool owned() const { return owned_ || !kPooled; }

 private:
  bool owned_ = false;
};

void onReclaim();

// The block for the radio's heap, lent standing under the render lock (the frame buffers are the render task's), tried
// and never waited for. What a borrower does around a lend for the frame's sake comes with it: the write buffer synced,
// RED seeded and single-buffer FAST on for the X4 while the secondary is away (no-ops on the X3; Scenario 1 in
// docs/secondary-buffer-management.md).
bool takePool(StartResult& refusal) {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) {
    refusal = StartResult::BufferBusy;
    return false;
  }
  // The frame on the panel, as the screenshot and the light drawer take it: in a book the write buffer holds the
  // pre-rendered next page, and a pre-render left marked ready after a copy over it makes the next forward turn show
  // the page already on screen. The reader gives it up for the display's copy, or draws its page again.
  activityManager.ensureWriteBufferShowsPanel("Radio pool");
  renderer.syncRedRamFromFrameBuffer();
  size_t size = 0;
  uint8_t* const block = renderer.lendSecondaryBufferStanding(&size, &onReclaim);
  if (block == nullptr) {
    refusal = StartResult::BufferBusy;
    return false;
  }
  if (!HalBlePool::attach(block, size)) {
    renderer.endStandingLend();
    refusal = StartResult::PoolFailed;
    return false;
  }
  renderer.setSingleBufferFastDiff(true);
  poolBlock = block;
  return true;
}

// Who the block goes home to (givePoolBack).
enum class PoolHome : uint8_t {
  // The screen, as its previous frame again: the radio stopped by itself (a request, idleness, sleep, Wi-Fi, ...).
  Screen,
  // A reclaim's caller, which takes the block for itself next and sees to its own frames.
  Reclaimer,
};

// The pool empty and its block home, once the radio's end() has given its memory back. Under the render lock, which
// a reclaim holds already and the loop task only tries: when it is busy the return waits for the next pass.
void givePoolBack(const PoolHome home) {
  if (poolBlock == nullptr) return;
  std::optional<RenderLock> lock;
  if (!RenderLock::heldByCurrentTask()) {
    lock.emplace(RenderLock::Mode::Try);
    if (!lock->ownsLock()) {
      poolReturnPending = true;
      return;
    }
  }
  if (!HalBlePool::detach()) {
    // Something still lives in it: the block stays lent rather than become the next frame under a live allocation.
    poolReturnPending = true;
    return;
  }
  poolBlock = nullptr;
  poolReturnPending = false;
  // The display seeds the block from the write buffer as it takes it back (EInkDisplay::returnSecondaryBuffer). In a
  // book that buffer may hold the pre-rendered next page, which the reader draws there while the block is away: the
  // page on the panel goes back first, as takePool() put it there. Without it the block held the next page as the
  // screen's previous frame, and Quick Resume saved that page as the wake's frame (the sleep stops the radio first).
  if (home == PoolHome::Screen) activityManager.ensureWriteBufferShowsPanel("Radio pool back");
  renderer.setSingleBufferFastDiff(false);
  renderer.endStandingLend();
}

BleRadioPolicy::Heap internalHeap() {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  return {heap_caps_get_free_size(caps), heap_caps_get_largest_free_block(caps)};
}

StartResult refuse(const StartResult result) {
  state.lastStart = result;
  ++state.refusals;
  refused = true;
  refusedAtMs = millis();
  LOG_INF("BLE", "radio start refused (%s): internal %u/%u", name(result), static_cast<unsigned>(state.freeBefore),
          static_cast<unsigned>(state.largestBefore));
  return result;
}

// One end() attempt; waitMs 0 never waits. The controller's deinit must run at the normal clock (BleKeyboardHost::end),
// but a waveform wait may have dropped it.
bool tryEnd(const uint32_t waitMs) {
  const HalPowerManager::Lock fullSpeed;  // and none starts meanwhile: a PSRAM board lowers it beside the radio
  powerManager.ensureFullSpeed();
  return BleHid.end(waitMs);
}

// end() finished: the radio's memory is back, and the chip may slow down and light-sleep again.
void finishStop(const StopReason reason, const PoolHome home) {
  state.on = false;
  state.stopping = false;
  state.linked = false;
  state.connecting = false;
  state.lastStop = reason;
  state.lastEndMs = millis() - stopStartedMs;
  pendingStop = StopReason::None;
  router.setRemote(nullptr);
  routerLinked = false;
  rearmAfterScan = false;
  // Asleep until a book opens, a key is pressed in one, the screen opens or the remote is switched on again.
  if (reason == StopReason::IdleNoLink) idleLatched = true;
  powerManager.setRadioActive(false);
  givePoolBack(home);
  const BleRadioPolicy::Heap heap = internalHeap();
  LOG_INF("BLE", "radio off (%s) after %lu ms: internal %u/%u", name(reason),
          static_cast<unsigned long>(state.lastEndMs), static_cast<unsigned>(heap.freeBytes),
          static_cast<unsigned>(heap.largestBlock));
}

void beginStop(const StopReason reason) {
  stopStartedMs = millis();
  if (tryEnd(kStopWaitMs)) {
    finishStop(reason, PoolHome::Screen);
    return;
  }
  state.stopping = true;
  pendingStop = reason;
  LOG_INF("BLE", "radio stop (%s) waits for the SDK", name(reason));
}

// --- Taught keys on the card (BleRemoteKeyFile.h) ---

constexpr char kKeyFileTmp[] = "/.crosspoint/ble-remotes.bin.tmp";

// The key file into `data` (room for kMaxBytes). False when it is there but cannot be read whole, so a save does not
// write over the other remotes' keys; `len` 0 when there is none.
bool readKeyFile(uint8_t* data, size_t& len) {
  len = 0;
  if (!Storage.exists(BleRemoteKeyFile::kPath) && !FileReplace::recover(BleRemoteKeyFile::kPath) &&
      FileReplace::isMissing(BleRemoteKeyFile::kPath)) {
    return true;
  }
  HalFile file;
  if (!Storage.openFileForRead("BLE", BleRemoteKeyFile::kPath, file)) return false;
  const size_t size = file.size();
  if (size > BleRemoteKeyFile::kMaxBytes) {
    LOG_ERR("BLE", "%s: %u bytes, more than it holds", BleRemoteKeyFile::kPath, static_cast<unsigned>(size));
    return false;
  }
  if (file.read(data, size) != static_cast<int>(size)) return false;
  len = size;
  return true;
}

BleRemoteKeys::KeyTable loadKeys(const char* addr) {
  uint8_t data[BleRemoteKeyFile::kMaxBytes];
  size_t len = 0;
  if (!readKeyFile(data, len)) {
    LOG_ERR("BLE", "%s unreadable: the remote's built-in keys only", BleRemoteKeyFile::kPath);
    return {};
  }
  if (len > 0 && BleRemoteKeyFile::recordCount(data, len) < 0) {
    LOG_ERR("BLE", "%s is not a version %u key file: read as empty", BleRemoteKeyFile::kPath,
            static_cast<unsigned>(BleRemoteKeyFile::kVersion));
  }
  return BleRemoteKeyFile::load(data, len, addr);
}

// The whole file, which goes with its last record.
bool saveKeyFile(const uint8_t* data, const size_t len) {
  if (len == BleRemoteKeyFile::kHeaderBytes) {
    if (FileReplace::removeOwn(BleRemoteKeyFile::kPath)) return true;
    LOG_ERR("BLE", "could not remove %s", BleRemoteKeyFile::kPath);
    return false;
  }
  bool written = false;
  {
    HalFile file;
    if (Storage.openFileForWrite("BLE", kKeyFileTmp, file)) {
      written = file.write(data, len) == len;
      written = file.close() && written;
    }
  }
  if (!written || !FileReplace::replaceOwn(kKeyFileTmp, BleRemoteKeyFile::kPath)) {
    LOG_ERR("BLE", "could not save %s", BleRemoteKeyFile::kPath);
    if (Storage.exists(kKeyFileTmp)) Storage.remove(kKeyFileTmp);
    return false;
  }
  return true;
}

// One change to `addr`'s keys on the card (BleRemoteKeyFile::change()). A remote left without any loses its record.
template <typename Change>
bool changeSavedKeys(const char* addr, BleRemoteKeys::KeyTable& keys, const Change& apply) {
  uint8_t data[BleRemoteKeyFile::kMaxBytes];
  size_t len = 0;
  if (!readKeyFile(data, len)) {
    LOG_ERR("BLE", "%s unreadable: not saved", BleRemoteKeyFile::kPath);
    return false;
  }
  len = BleRemoteKeyFile::change(data, len, addr, keys, apply);
  return saveKeyFile(data, len);
}

// One change to the linked remote's keys: on the card first, then in the router.
template <typename Change>
bool changeKeys(const Change& apply) {
  char addr[BleRemoteKeyFile::kAddrBytes + 1];
  snprintf(addr, sizeof(addr), "%s", BleHid.connectedAddr());
  // The link asked last: the SDK forgets the address when it drops, on a task of its own.
  if (!state.on || !routerLinked || !BleHid.isConnected()) return false;
  BleRemoteKeys::KeyTable keys;
  if (!changeSavedKeys(addr, keys, apply)) return false;
  router.setKeys(keys);
  return true;
}

// Whether the linked remote reports presses only, on the card once the SDK's answer changes: at its second press, and
// back at the first release frame if that was a slow repeat. A save that fails waits for the next link.
void keepRemoteKind() {
  const bool now = BleHid.reportsPressesOnly();
  // Asked last: the SDK forgets the answer when the link drops, on a task of its own.
  if (now == pressesOnly || !BleHid.isConnected()) return;
  pressesOnly = now;
  if (changeKeys([now](BleRemoteKeys::KeyTable& keys) { keys.pressesOnly = now; })) {
    LOG_INF("BLE", "the remote reports %s", now ? "presses only" : "its releases");
  }
}

MappedInputManager::Button buttonFor(const BleRemoteKeys::Target target) {
  switch (target) {
    case BleRemoteKeys::Target::PageBack:
      return MappedInputManager::Button::PageBack;
    case BleRemoteKeys::Target::Confirm:
      return MappedInputManager::Button::Confirm;
    case BleRemoteKeys::Target::Back:
      return MappedInputManager::Button::Back;
    case BleRemoteKeys::Target::PageForward:
    case BleRemoteKeys::Target::None:  // the router returns no press for it
      break;
  }
  return MappedInputManager::Button::PageForward;
}

// The remote's keys as the device's mapped buttons (BleRemoteKeys.h), or, while the Remote Keys screen catches, its
// next press for that screen. The key ring is drained unread: every press also arrives as a raw edge, which carries the
// timing a hold needs. A press is injected at its release.
void routeInput(const bool linked) {
  if (linked != routerLinked) {
    router.setRemote(linked ? BleHid.connectedName() : nullptr);
    router.setKeys(linked ? loadKeys(BleHid.connectedAddr()) : BleRemoteKeys::KeyTable{});
    pressesOnly = router.keys().pressesOnly;
    if (pressesOnly) BleHid.setReportsPressesOnly();
  }
  routerLinked = linked;
  // Swap Remote Keys: for a remote whose two keys turn the wrong way (the Free2 on its Kobo/PC firmware sends Left
  // Arrow from its right key). The router turns only the built-in keys round.
  router.setSwap(SETTINGS.bleSwapKeys != 0);
  freeink::KeyEvent key;
  while (BleHid.popKey(key)) {
  }
  freeink::RawButtonEvent raw;
  while (BleHid.popRawButton(raw)) {
    const BleRemoteKeys::Edge edge{raw.code(), raw.pressed, raw.wasRest, raw.atMs, raw.keycode};
    if (catching) {
      BleRemoteKeys::CaughtKey fed;
      if (catcher.feed(edge, fed) && !hasCaught) {
        caught = fed;
        hasCaught = true;
      }
      continue;
    }
    BleRemoteKeys::Press press{};
    if (!router.feed(edge, press)) continue;
    const MappedInputManager::Button button = buttonFor(press.target);
    mappedInputManager.injectRawPress(mappedInputManager.rawIndex(button), press.hold, press.atMs);
    LOG_DBG("BLE", "remote presses button %d%s", static_cast<int>(button), press.hold ? " (hold)" : "");
  }
  if (linked) keepRemoteKind();
}

StartResult startRadio() {
  if (state.stopping) return refuse(StartResult::Stopping);
  if (state.on) return StartResult::AlreadyOn;
  // A stop whose block could not go back yet: it goes first.
  if (poolReturnPending) return StartResult::BufferBusy;
  const BleRadioPolicy::Profile& profile = kPooled ? BleRadioPolicy::kC3Profile : BleRadioPolicy::kS3Profile;
  const BleRadioPolicy::Heap before = internalHeap();
  state.freeBefore = before.freeBytes;
  state.largestBefore = before.largestBlock;
  switch (BleRadioPolicy::beforeStart(before, exclusiveStorage, profile)) {
    case BleRadioPolicy::Verdict::Ok:
      break;
    case BleRadioPolicy::Verdict::StorageBusy:
      return refuse(StartResult::StorageBusy);
    case BleRadioPolicy::Verdict::HeapLow:
      return refuse(StartResult::HeapLow);
    case BleRadioPolicy::Verdict::HeapInPieces:
      return refuse(StartResult::HeapInPieces);
  }

  // How long the block had been home when the start took it: under BleRadioPolicy::kPoolSettleMs when the settled
  // screen let it go first. For the log.
  const uint32_t blockHomeMs = kPooled && bufferWasHome ? millis() - bufferHomeSinceMs : 0;
  if (kPooled) {
    StartResult refusal = StartResult::BufferBusy;
    // Not counted as a refusal: the block comes home when what holds it is done, and the settle starts over then.
    if (!takePool(refusal)) {
      if (refusal == StartResult::PoolFailed) return refuse(refusal);
      state.lastStart = refusal;
      bufferWasHome = false;
      return refusal;
    }
  }

  // Full speed before the controller comes up, and held through begin(), which initialises it.
  const HalPowerManager::Lock fullSpeed;
  powerManager.ensureFullSpeed();
  powerManager.setRadioActive(true);
  const uint32_t beginAt = millis();
  const bool begun = BleHid.begin(kHostName);
  state.lastBeginMs = millis() - beginAt;
  const BleRadioPolicy::Heap after = internalHeap();
  state.freeAfter = after.freeBytes;
  state.largestAfter = after.largestBlock;
  if (!begun) {
    powerManager.setRadioActive(false);
    givePoolBack(PoolHome::Screen);
    return refuse(StartResult::BeginFailed);
  }
  state.on = true;
  // The controller registers its allocator table in begin(): unrouted, it took its memory from a heap that has no room
  // for it beside the reader.
  if (kPooled && !HalBlePool::osiPatched()) {
    beginStop(StopReason::RolledBack);
    return refuse(StartResult::PoolFailed);
  }
  if (BleRadioPolicy::afterStart(after, exclusiveStorage, profile) != BleRadioPolicy::Verdict::Ok) {
    beginStop(StopReason::RolledBack);
    return refuse(StartResult::RolledBack);
  }

  state.lastStart = StartResult::Started;
  ++state.starts;
  refused = false;
  idleSinceMs = millis();
  // A remote bonded before comes back by itself once it advertises: the SDK scans for it for 120 s.
  if (BleHid.pairedCount() > 0) BleHid.armBondedReconnect(freeink::PickPolicy::First, nullptr);
  LOG_INF("BLE", "radio on in %lu ms: internal %u/%u -> %u/%u, %u bonds, pool %u, block home %lu ms",
          static_cast<unsigned long>(state.lastBeginMs), static_cast<unsigned>(before.freeBytes),
          static_cast<unsigned>(before.largestBlock), static_cast<unsigned>(after.freeBytes),
          static_cast<unsigned>(after.largestBlock), static_cast<unsigned>(BleHid.pairedCount()),
          static_cast<unsigned>(HalBlePool::usedBytes()), static_cast<unsigned long>(blockHomeMs));
  return StartResult::Started;
}

// The standing lend's callback (HalDisplay::lendSecondaryBufferStanding), on the task that needs the block: the radio
// stops here and the block goes home before this returns. The render lock first, as everywhere; a section build on the
// render task holds it already.
void onReclaim() {
  std::optional<RenderLock> renderLock;
  if (!RenderLock::heldByCurrentTask()) renderLock.emplace();
  RadioGuard guard(pdMS_TO_TICKS(5000));
  if (!guard.owned()) {
    LOG_ERR("BLE", "reclaim: the radio is busy for 5 s, the block stays lent");
    return;
  }
  if (poolBlock == nullptr) return;
  ++reclaimCount;
  const uint32_t t0 = millis();
  if (state.on || state.stopping) {
    stopStartedMs = t0;
    bool ended = false;
    // BleKeyboardHost::end() waits up to 2 s for a connect, pairing or discovery to leave; four tries, as the X3 did.
    for (int i = 0; i < 4 && !ended; ++i) ended = tryEnd(1000);
    if (!ended) {
      // end() has begun the teardown and left it half done (BleKeyboardHost::end): the radio is stopping, not on, and
      // service() finishes the stop and gives the block back, as after a stop the SDK could not finish at once. A stop
      // already under way keeps its reason.
      if (!state.stopping) {
        state.stopping = true;
        pendingStop = StopReason::Reclaimed;
      }
      LOG_ERR("BLE", "reclaim: the radio did not stop in 4 s, the block stays lent until it does");
      return;
    }
    finishStop(StopReason::Reclaimed, PoolHome::Reclaimer);
  } else {
    givePoolBack(PoolHome::Reclaimer);
  }
  bufferWasHome = false;
  LOG_INF("BLE", "block reclaimed in %lu ms (%s)", static_cast<unsigned long>(millis() - t0),
          poolBlock == nullptr ? "home" : "STILL LENT");
}

uint8_t savedRemotes() {
  if (state.on) return BleHid.pairedCount();
  if (savedCount < 0) {
    freeink::PairedHidDevice first;
    BleHid.firstSavedBond(first);  // with the radio off it loads the table from NVS
    savedCount = BleHid.pairedCount();
  }
  return static_cast<uint8_t>(savedCount);
}

// The k-th remote the search found, as an index into the SDK's list: the ones that advertise HID first, then the other
// named devices; saved remotes and nameless non-HID devices left out. -1 past the last.
int foundDevice(const uint8_t k) {
  uint8_t seen = 0;
  for (int pass = 0; pass < 2; ++pass) {
    for (uint8_t i = 0; i < BleHid.deviceCount(); ++i) {
      const freeink::DiscoveredDevice& d = BleHid.device(i);
      const bool wanted = pass == 0 ? d.hid : (!d.hid && d.hasName);
      if (!wanted) continue;
      bool saved = false;
      for (uint8_t b = 0; b < BleHid.pairedCount(); ++b) saved |= std::strcmp(BleHid.paired(b).addr, d.addr) == 0;
      if (saved) continue;
      if (seen++ == k) return i;
    }
  }
  return -1;
}

void noteSdkReports() {
  if (BleHid.takeConnectFailure(failure, sizeof(failure))) {
    hasFailure = true;
    LOG_INF("BLE", "connect failed: %s", failure);
  }
  uint32_t key = 0;
  if (BleHid.takePairingPasskey(key)) {
    pendingPasskey = key;
    hasPasskey = true;
  }
}

}  // namespace

StartResult start() {
  RadioGuard guard;
  serialStart = true;
  return startRadio();
}

void stop(const StopReason reason) {
  RadioGuard guard;
  if (reason == StopReason::Requested) serialStart = false;
  if (!state.on || state.stopping) return;  // off, or service() finishes the stop under way
  beginStop(reason);
}

void service(const Scene& scene) {
  // A reclaim is stopping the radio on another task: this pass waits.
  RadioGuard guard(0);
  if (!guard.owned()) return;
  exclusiveStorage = scene.exclusiveStorage;
  if (poolReturnPending) givePoolBack(PoolHome::Screen);
  // When the block came home, for BleRadioPolicy::poolReady().
  const bool bufferHome = kPooled && renderer.hasSecondaryBuffer();
  if (bufferHome && !bufferWasHome) bufferHomeSinceMs = millis();
  bufferWasHome = bufferHome;
  if (state.stopping) {
    if (tryEnd(0)) finishStop(pendingStop, PoolHome::Screen);
    return;
  }

  // What ends a stop for idleness, the moments a remote is wanted again: a book opens, a key is pressed in one, the
  // remote is switched on, the screen is open. Opening a book or switching on also retries a start refused for memory.
  const bool enteredReader = scene.inReader && !wasInReader;
  const bool switchedOn = scene.wanted && !wasWanted;
  wasInReader = scene.inReader;
  wasWanted = scene.wanted;
  if (enteredReader || switchedOn || screenOpen || (scene.inReader && scene.localKey)) idleLatched = false;
  if (enteredReader || switchedOn) refused = false;
  // A book opening: its first section may want the block, so the start waits for the first page as after a build, and
  // not on a block that has been home since Home (BleRadioPolicy::poolReady). Started at once, the radio would stop
  // again as soon as that section is built: the build reclaims the block.
  if (enteredReader) bufferHomeSinceMs = millis();

  // A yield holds until the session's Wi-Fi has come and gone, or for kWifiYieldHoldMs if it never comes.
  if (wifiYield) {
    if (scene.wifiOn) {
      yieldSawWifi = true;
    } else if (yieldSawWifi || millis() - yieldAtMs >= BleRadioPolicy::kWifiYieldHoldMs) {
      wifiYield = false;
    }
  }

  // With no remote saved only the screen wants the radio: there is nothing to reconnect to.
  const bool wanted = serialStart || (scene.wanted && (screenOpen || savedRemotes() > 0) &&
                                      BleRadioPolicy::wantedHere(kPooled, scene.inReader, screenOpen));
  state.wifiPaused = wanted && !state.on && (scene.wifiOn || scene.wifiForeground || wifiYield);
  // The C3 takes its block back once the page it was given up for is on the panel. Asked only while a start waits on
  // it: the reader answers under a try of the render lock.
  const uint32_t homeForMs = millis() - bufferHomeSinceMs;
  const bool screenSettled = kPooled && wanted && !state.on && bufferHome &&
                             homeForMs < BleRadioPolicy::kPoolSettleMs && activityManager.busyReason(false) == nullptr;
  const BleRadioPolicy::Wish wish{wanted,
                                  scene.wifiOn,
                                  scene.wifiForeground,
                                  wifiYield,
                                  exclusiveStorage,
                                  idleLatched,
                                  !refused || millis() - refusedAtMs >= BleRadioPolicy::kRetryAfterRefusalMs,
                                  BleRadioPolicy::poolReady(kPooled, bufferHome, homeForMs, screenSettled),
                                  BleRadioPolicy::runsBesideWifi(kPooled)};
  switch (BleRadioPolicy::decide(state.on, wish)) {
    case BleRadioPolicy::Decision::Keep:
      break;
    case BleRadioPolicy::Decision::Start:
      startRadio();
      return;
    case BleRadioPolicy::Decision::StopUnwanted:
      beginStop(StopReason::Unwanted);
      return;
    case BleRadioPolicy::Decision::StopWifi:
      beginStop(StopReason::WifiOn);
      return;
  }
  if (!state.on) return;

  BleHid.poll();
  noteSdkReports();
  state.linked = BleHid.isConnected();
  routeInput(state.linked);
  state.connecting = BleHid.isConnecting();
  savedCount = BleHid.pairedCount();
  if (state.linked) hasPasskey = false;
  if (rearmAfterScan && !BleHid.isScanning()) {
    rearmAfterScan = false;
    if (!state.linked && !state.connecting && savedCount > 0) {
      BleHid.armBondedReconnect(freeink::PickPolicy::First, nullptr);
    }
  }
  const uint32_t now = millis();
  // The screen keeps a scan or a pairing from looking idle.
  if (state.linked || screenOpen) idleSinceMs = now;
  switch (BleRadioPolicy::whileRunning(state.linked, state.connecting, now - idleSinceMs, exclusiveStorage)) {
    case BleRadioPolicy::Keep::Keep:
      return;
    case BleRadioPolicy::Keep::StopStorage:
      beginStop(StopReason::ExclusiveStorage);
      return;
    case BleRadioPolicy::Keep::StopIdleNoLink:
      beginStop(StopReason::IdleNoLink);
      return;
  }
}

Status status() {
  RadioGuard guard;
  Status out = state;
  out.supported = HalCapabilities::hasBleRadio();
  out.bonds = out.on ? BleHid.pairedCount() : 0;
  out.idleStopped = idleLatched;
  out.pooled = kPooled;
  out.poolUsed = HalBlePool::usedBytes();
  out.poolPeak = HalBlePool::peakBytes();
  out.poolSpills = HalBlePool::spills();
  out.reclaims = reclaimCount;
  return out;
}

bool yieldForWifi() {
  RadioGuard guard;
  if (state.stopping && tryEnd(kStopWaitMs)) finishStop(pendingStop, PoolHome::Screen);
  if (state.stopping) return false;  // an earlier stop still under way: the memory is not back yet
  if (!state.on) return true;
  wifiYield = true;
  yieldSawWifi = false;
  yieldAtMs = millis();
  LOG_INF("BLE", "stepping aside for a background Wi-Fi session");
  beginStop(StopReason::WifiOn);
  return !state.on;
}

void setScreenOpen(const bool open) {
  RadioGuard guard;
  screenOpen = open;
  if (open) idleLatched = false;
}

bool scan(const uint32_t ms) {
  RadioGuard guard;
  if (!state.on || state.stopping) return false;
  hasFailure = false;
  hasPasskey = false;
  BleHid.releaseScanResults();
  BleHid.startScan(ms);
  rearmAfterScan = true;
  return true;
}

void stopScan() {
  RadioGuard guard;
  if (state.on && BleHid.isScanning()) BleHid.stopScan();
}

bool scanning() {
  RadioGuard guard;
  return state.on && BleHid.isScanning();
}

uint8_t foundCount() {
  RadioGuard guard;
  if (!state.on) return 0;
  uint8_t count = 0;
  while (foundDevice(count) >= 0) ++count;
  return count;
}

Peer found(const uint8_t index) {
  RadioGuard guard;
  const int i = state.on ? foundDevice(index) : -1;
  if (i < 0) return {};
  const freeink::DiscoveredDevice& d = BleHid.device(static_cast<uint8_t>(i));
  return {d.addr, d.hasName ? d.name : ""};
}

bool pair(const char* addr) {
  RadioGuard guard;
  if (!state.on || state.stopping || addr == nullptr || addr[0] == '\0') return false;
  hasFailure = false;
  hasPasskey = false;
  rearmAfterScan = false;
  LOG_INF("BLE", "pairing %s", addr);
  return BleHid.connect(addr);
}

uint8_t savedRemoteCount() {
  RadioGuard guard;
  return savedRemotes();
}

Peer savedRemote(const uint8_t index) {
  RadioGuard guard;
  if (index >= savedRemotes()) return {};
  const freeink::PairedHidDevice& d = BleHid.paired(index);
  return {d.addr, d.name};
}

bool forget(const char* addr) {
  RadioGuard guard;
  if (!state.on || state.stopping || addr == nullptr) return false;
  // Before the bond goes: forgetting the linked remote may end the link, and with it the address.
  if (routerLinked && strcasecmp(addr, BleHid.connectedAddr()) == 0) router.setKeys({});
  BleRemoteKeys::KeyTable none;
  changeSavedKeys(addr, none, [](BleRemoteKeys::KeyTable& keys) { keys = {}; });
  BleHid.forget(addr);
  savedCount = BleHid.pairedCount();
  LOG_INF("BLE", "forgot %s, %d saved", addr, savedCount);
  return true;
}

Peer linked() {
  RadioGuard guard;
  if (!state.on || !BleHid.isConnected()) return {};
  return {BleHid.connectedAddr(), BleHid.connectedName()};
}

bool lastFailure(char* out, const size_t outLen) {
  if (!hasFailure || out == nullptr || outLen == 0) return false;
  snprintf(out, outLen, "%s", failure);
  return true;
}

bool passkey(uint32_t& out) {
  if (!hasPasskey) return false;
  out = pendingPasskey;
  return true;
}

void catchKeys(const bool on) {
  RadioGuard guard;
  catching = on;
  catcher.reset();
  hasCaught = false;
  router.forgetPress();
}

bool takeCaughtKey(BleRemoteKeys::CaughtKey& out) {
  RadioGuard guard;
  if (!hasCaught) return false;
  out = caught;
  hasCaught = false;
  return true;
}

BleRemoteKeys::KeyTable taughtKeys() {
  RadioGuard guard;
  if (!state.on || !routerLinked) return {};
  BleRemoteKeys::KeyTable keys = router.keys();
  keys.pressesOnly = pressesOnly;
  return keys;
}

bool teachKey(const BleRemoteKeys::Slot slot, const BleRemoteKeys::CaughtKey& key) {
  RadioGuard guard;
  if (key.code == 0) return false;
  if (!changeKeys([slot, &key](BleRemoteKeys::KeyTable& keys) { keys.learn(slot, key.code, key.keycode); })) {
    return false;
  }
  LOG_INF("BLE", "taught %06lx (key %02x) to slot %u", static_cast<unsigned long>(key.code),
          static_cast<unsigned>(key.keycode), static_cast<unsigned>(slot));
  return true;
}

bool clearKey(const BleRemoteKeys::Slot slot) {
  RadioGuard guard;
  return changeKeys([slot](BleRemoteKeys::KeyTable& keys) { keys.clear(slot); });
}

bool clearKeys() {
  RadioGuard guard;
  return changeKeys([](BleRemoteKeys::KeyTable& keys) {
    for (BleRemoteKeys::LearnedKey& key : keys.slots) key = {};
  });
}
#endif

}  // namespace BleRadio
