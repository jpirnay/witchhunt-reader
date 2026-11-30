#pragma once

#include <cstddef>
#include <cstdint>

// The Bluetooth LE radio's rules (src/BleRadio.cpp): when it may start, when a start is rolled back, when a running
// radio stops. Pure and constexpr, so the host tests run them on a pretend heap and a pretend clock.
//
// The shape of these rules is ported from CrossPoint Reader #3785 (Tuan Q. Nguyen, with Justin Mitchell) and #4074
// (Tuan Q. Nguyen), lib/BlePageTurner/src/RadioPolicy.h; the numbers are ours, measured on the S3 boards.
namespace BleRadioPolicy {

// Internal RAM (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT): the radio's cost is all there.
struct Heap {
  size_t freeBytes;
  size_t largestBlock;
};

// What the radio takes and what has to stay beside it.
struct Profile {
  size_t stackBytes;      // internal RAM the controller and the host take while up
  size_t minimumLargest;  // the internal block kept whole beside the radio, before and after the start
};

// S3 with NimBLE's host in PSRAM (scripts/s3_nimble_psram.h), SDK BleKeyboardHost on NimBLE-Arduino 2.5.1, measured at
// Home with CMD:STATE on 2026-11-28: begin() took 46,608 B (X4 Pro), 46,648 B (T5S3) and 46,568 B (Picco) of internal
// RAM, and up to 45,056 B of the largest block (X4 Pro). Margin: one allocator page.
inline constexpr size_t kS3StackBytes = 46648 + 4096;
// The prebuilt S3 core sends malloc and new above 4,096 B to PSRAM (sdkconfig: CONFIG_SPIRAM_USE_MALLOC=y,
// CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096), so beside the radio nothing in the reader asks internal RAM for a bigger
// block; task stacks and DMA buffers do. Six such requests stay possible, as CrossPoint keeps for its S3 profile.
inline constexpr size_t kS3InternalAllocMax = 4096;
inline constexpr size_t kS3MinimumLargest = 6 * kS3InternalAllocMax;
inline constexpr Profile kS3Profile{kS3StackBytes, kS3MinimumLargest};

// C3 (X3/X4, no PSRAM): the controller's and NimBLE's own allocations live in a pool in the secondary framebuffer
// (lib/hal/HalBlePool.h), so the general heap pays only what stays outside it: task stacks, NimBLE-Arduino's and the
// SDK's C++ objects, queues. Measured on the X3 on 2026-11-28 with the Free2 linked (E2 in
// docs/future_work/ble-keyboards.md): 59,768 B free before, about 39,700 B during, five sessions alike. Margin: one
// allocator page, as on the S3.
inline constexpr size_t kC3StackBytes = (59768 - 39700) + 4096;
// The X3's gate for the radio's restart after a build in its soak (E3): 12,000 B kept whole. With less, begin() hung
// the loop task once (44 KB free, 30 KB largest, before the pool).
inline constexpr size_t kC3MinimumLargest = 12000;
inline constexpr Profile kC3Profile{kC3StackBytes, kC3MinimumLargest};

// A radio up this long with no remote linked or linking stops: it holds the CPU at full speed and keeps the chip out of
// light sleep. The SDK's reconnect plans (armBondedReconnect) scan for 120 s after they are armed; past that nothing
// links a remote that has not been asked for again, so the radio would only spend the battery.
inline constexpr uint32_t kIdleNoLinkMs = 120u * 1000u;

enum class Verdict : uint8_t {
  Ok,
  StorageBusy,   // USB Drive has the card: the radio stays off
  HeapLow,       // too few bytes in total for the radio and the room beside it
  HeapInPieces,  // the bytes are there, but no block the reader can still use would be left
};

// Before begin(): the radio's bytes plus the block kept beside it, and that block already whole.
constexpr Verdict beforeStart(const Heap heap, const bool storageBusy, const Profile& profile = kS3Profile) {
  if (storageBusy) return Verdict::StorageBusy;
  if (heap.freeBytes < profile.stackBytes + profile.minimumLargest) return Verdict::HeapLow;
  if (heap.largestBlock < profile.minimumLargest) return Verdict::HeapInPieces;
  return Verdict::Ok;
}

// Right after begin(): the start found the bytes, so a radio that left no whole block behind split the heap. Rolled
// back (end()) when this is not Ok.
constexpr Verdict afterStart(const Heap heap, const bool storageBusy, const Profile& profile = kS3Profile) {
  if (storageBusy) return Verdict::StorageBusy;
  return heap.largestBlock >= profile.minimumLargest ? Verdict::Ok : Verdict::HeapInPieces;
}

enum class Keep : uint8_t {
  Keep,
  StopStorage,     // USB Drive took the card while the radio was up
  StopIdleNoLink,  // kIdleNoLinkMs with nothing linked
};

// Every loop pass while the radio is up. `idleMs` counts from the start or from the last moment a remote was linked.
// A linked remote is never idle: it sits quiet between two presses for as long as the page is read.
constexpr Keep whileRunning(const bool linked, const bool connecting, const uint32_t idleMs, const bool storageBusy) {
  if (storageBusy) return Keep::StopStorage;
  if (!linked && !connecting && idleMs >= kIdleNoLinkMs) return Keep::StopIdleNoLink;
  return Keep::Keep;
}

// A start refused for memory is tried again after this long, or as soon as a book opens.
inline constexpr uint32_t kRetryAfterRefusalMs = 30u * 1000u;

// A radio that stepped aside for a background Wi-Fi session (BleRadio::yieldForWifi) starts again once that session is
// over, or after this long if Wi-Fi never came up (the session was dropped before it began).
inline constexpr uint32_t kWifiYieldHoldMs = 20u * 1000u;

// The C3's pool is the secondary framebuffer, which Home and the library lend to their cover decodes: there the radio
// runs in a book and on its own screen only, as CrossPoint's C3 profile runs it in the reader.
constexpr bool wantedHere(const bool pooled, const bool inReader, const bool screenOpen) {
  return !pooled || inReader || screenOpen;
}

// A block the radio gave back (to a build, a release, the sleep screen) is taken again once it is home and the screen
// has settled (`screenSettled`: ActivityManager::busyReason(false) has nothing, so the page the build was for is on the
// panel with its gray, and no frame is queued or painting). What the reader would borrow the block for after that is
// look-ahead (the image lane, Background-B), which gets nothing while the lend stands anyway; waiting for it kept the
// remote deaf for nothing: 10.5 s from a turn into an unbuilt chapter to the link on the X3 (step 7.3), 3 s of it
// this wait alone.
//
// Or once it has been home this long, settled or not: the rule the X3 ran in its soak (E3) and in step 7.3, kept for a
// screen that never answers settled. A build holds the block (Background-C's borrow, or the render lock for a blocking
// one), so neither rule takes it in the middle of one.
inline constexpr uint32_t kPoolSettleMs = 3000;
constexpr bool poolReady(const bool pooled, const bool bufferHome, const uint32_t homeForMs, const bool screenSettled) {
  return !pooled || (bufferHome && (screenSettled || homeForMs >= kPoolSettleMs));
}

// What the loop task knows on a pass, for whether the radio is on.
struct Wish {
  bool wanted;             // switched on with a remote saved, the Bluetooth Remote screen open, or a serial start
  bool wifiOn;             // Wi-Fi is up
  bool wifiForeground;     // a screen that uses Wi-Fi is open (File Transfer, OPDS, an update, ...)
  bool wifiYield;          // the radio stepped aside for a background Wi-Fi session that is not over yet
  bool storageBusy;        // USB Drive has the card
  bool idleLatched;        // stopped for idleness, and nothing has woken it since
  bool retryDue;           // no refusal since the last start, or kRetryAfterRefusalMs since it
  bool poolReady = true;   // poolReady(): on the C3, the secondary framebuffer is home and the screen settled
  bool besideWifi = true;  // runsBesideWifi(): a radio that is up may stay up while Wi-Fi is on
};

// Whether a radio that is up stays up while Wi-Fi is on without a Wi-Fi screen: the S3s' background KOReader sync,
// beside which the remote keeps turning pages (step 4). The C3's never does. No remote is needed while Wi-Fi runs there
// (the owner, 2026-11-30), the C3 has no background session today (CROSSPOINT_KOREADER_AUTOSYNC needs PSRAM), and every
// Wi-Fi session it has takes the radio's block for itself: trimMemoryForNetworkSession() asks for it back before Wi-Fi
// comes up, and the board restarts after the session. This makes the stop the radio's own rule, not the callers'.
constexpr bool runsBesideWifi(const bool pooled) { return !pooled; }

enum class Decision : uint8_t {
  Keep,  // as it is; a running radio goes on to whileRunning()
  Start,
  StopUnwanted,  // switched off
  StopWifi,      // a Wi-Fi screen opened
};

// For a radio that is on (`on`) or off, not stopping.
//
// A Wi-Fi screen stops the radio: nobody turns pages there, and an upload ran 25-45 % slower beside a linked remote
// (X4 Pro, 2 MB over WebDAV). On the S3s a background session (the reader's KOReader sync) runs beside it, so the
// remote keeps turning pages through the sync; where the heap has no room for both, the sync's gate makes the radio
// step aside first (BleRadio::yieldForWifi). On the C3 any Wi-Fi stops it (runsBesideWifi). A radio that is off starts
// only with Wi-Fi off: a start must not take the memory a session already counted on.
constexpr Decision decide(const bool on, const Wish& w) {
  if (on) {
    if (!w.wanted) return Decision::StopUnwanted;
    if (w.wifiForeground || (w.wifiOn && !w.besideWifi)) return Decision::StopWifi;
    return Decision::Keep;
  }
  // Nor while a Wi-Fi screen is open, its Wi-Fi up or not yet: the stop above would follow on the next pass (an X4 Pro
  // went through 58 starts in 2.5 s on File Transfer's network picker).
  if (w.wanted && !w.wifiOn && !w.wifiForeground && !w.wifiYield && !w.storageBusy && !w.idleLatched && w.retryDue &&
      w.poolReady) {
    return Decision::Start;
  }
  return Decision::Keep;
}

}  // namespace BleRadioPolicy
