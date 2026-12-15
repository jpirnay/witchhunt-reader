#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>

#include "ClockAuthority.h"

/// Lightweight wall-clock facade.
///
/// The ESP32-C3 has no battery-backed RTC, so wall-clock time is lost on every
/// deep-sleep / power cycle.  HalClock bridges this gap using three layers:
///
///  - **LP timer** (`esp_clk_rtc_time()`) — keeps running during deep sleep
///    when `keepClockAlive` is enabled (GPIO13 stays HIGH).  Used to compute
///    elapsed time and correct the stored epoch on wake.
///  - **RTC memory** (`RTC_NOINIT_ATTR`) — survives deep sleep, lost on cold
///    boot.  Stores the epoch + LP timer value captured before sleep.
///  - **NVS** (flash key-value store) — survives power cycles.  Fallback when
///    RTC memory is unavailable (cold boot).
///
/// Usage:
///  1. On boot, call `restore()` to seed the system clock from the best
///     available source (RTC memory + LP correction > NVS).
///  2. After a successful NTP sync, call `syncNtp()`.
///  3. Before entering deep sleep, call `saveBeforeSleep()`.
///
/// `now()` returns the best-effort epoch (0 if never synced).
namespace HalClock {

/// How long an NTP sync may hold its caller where no server answers.
enum class NtpWait : uint8_t {
  Full,   // the direct query (1 s at most), then the SNTP client (5 s at most)
  Brief,  // the direct query only. A server set by name gets the client all the same: the query asks addresses only.
          // Counts as no failure, so a flow that needs the time still makes its full attempt
};

/// Perform an NTP sync (requires WiFi to be connected).  Starts SNTP,
/// waits up to 5 seconds for completion, then captures the result.
/// Returns true if the sync succeeded.  `preferredServer` behaves as in the
/// error-reporting overload below.
bool syncNtp(const char* preferredServer = nullptr);

/// Same as syncNtp(), but fills `errorBuf` with a short failure reason when
/// the sync fails.  `preferredServer`, when non-null and non-empty, is polled
/// as the primary NTP server (a user-configured host or IP); a hardcoded
/// anycast IP and pool.ntp.org are always registered as fallbacks. Passing
/// nullptr uses only the built-in servers. The HAL takes the address as an
/// argument rather than reading app settings, mirroring applyTimezone().
bool syncNtp(char* errorBuf, size_t errorBufSize, const char* preferredServer = nullptr, NtpWait wait = NtpWait::Full);

/// Apply timezone/DST rules from a POSIX TZ string, e.g. "CET-1CEST,M3.5.0,M10.5.0/3".
///
/// Takes the RULE, not a setting value. Which zone a setting names is an app-layer question and
/// the answer lives in src/util/Timezones.cpp; the HAL resolving it here is what once let a
/// reordered table in this file silently move every user to a different timezone. Call it
/// through timezones::applyToClock() rather than directly.
///
/// A null or empty string is ignored, leaving the current zone in place. A rule that changes the
/// zone is also remembered in NVS, for restore() to apply on the next boot.
void applyTimezone(const char* posixTz);

/// Call just before deep sleep.  Snapshots the current system time to RTC
/// memory and NVS so it can be restored on wake / cold boot.  Pass true when
/// the LP timer is kept alive during sleep.
void saveBeforeSleep(bool keepLpAlive);

/// Call on boot to seed the system clock from the best available stored
/// value.  When RTC memory is valid (deep-sleep wake) and the LP timer was
/// running, the restored time includes elapsed-time correction.  Falls back
/// to NVS for cold boot (stale, but better than nothing).  Also applies the
/// timezone rule the last boot ran under.
///
/// Call it before anything can write to the card: a file is dated by the clock
/// at that moment, and FAT keeps no zone to correct it with afterwards.
void restore();

/// Returns the current best-effort wall-clock epoch, or 0 if the clock was
/// never set.
time_t now();

/// True if the clock has been set at least once (NTP or restore).
bool isSynced();

/// Epoch seconds to hold a loan's due date against (lib/BookProtection): the clock, but never
/// earlier than the latest trusted time this device has seen (its floor), which NVS keeps across
/// power-off and which the NTP sync, the sleep entry and this call raise. A clock set back (an
/// upload's browser time in hotspot mode) cannot reopen an ended loan; the floor can lag while the
/// device is off. Only a clock from NTP or the hardware RTC, or saved from one, raises the floor,
/// never a hotspot client's time, and an NTP sync sets it to its own time, lowering one left in
/// the future (clock_authority, "The loan clock"). 0 when no plausible time has ever been seen: a
/// loan's date cannot be judged.
int64_t loanNow();

/// Periodic callback (called from main loop) to compensate temperature-induced
/// RTC drift while the device is awake.  Runs at a 10-minute interval.
/// Computes the drift delta since the last baseline using the temperature
/// model and nudges the system clock by only that delta (the kernel clock
/// already advanced the raw amount).  Drift state is persisted to NVS only
/// in saveBeforeSleep() to minimise flash wear.
void updatePeriodic();

/// True if the last restore was from a backup (not NTP) — i.e. the clock
/// may have drifted.  Cleared on NTP sync.
bool isApproximate();

/// True when the clock was seeded from an NVS epoch older than the staleness threshold.
///
/// The wall clock IS set in that case, deliberately: a last-known-good time is a sound LOWER
/// BOUND, and the machine uses on these RTC-less boards need one. 1970 is not a neutral fallback
/// — it makes every curated TLS root's notBefore look unreached, so the trust store fails to load
/// and https stops working entirely (see HalClock::isPlausibleForTls). Cache TTLs and session
/// timestamps degrade the same way.
///
/// What a stale epoch is NOT is a time of day, so formatTime() shows "--:--" while this is set.
/// Cleared by a successful NTP sync.
bool isStaleRestore();

/// True when the system clock sits inside the window where TLS certificate
/// date validation can succeed.
///
/// wolfSSL rejects a CA whose notBefore lies in the *future* of the device
/// clock (ASN_BEFORE_DATE_E) and one that has expired (ASN_AFTER_DATE_E), and
/// it does so when the trust store is LOADED, not just during the handshake —
/// wolfSSL_CTX_load_verify_buffer() runs with WOLFSSL_LOAD_FLAG_NONE, so
/// WOLFSSL_LOAD_FLAG_DATE_ERR_OKAY is not in play. On these RTC-less C3 boards
/// a cold boot leaves the clock at 1970 (restore() deliberately discards a
/// stale NVS epoch rather than trusting it), which puts every curated root's
/// notBefore in the future and makes the whole trust store fail to load.
///
/// An NVS-restored clock that is merely a few hours off lands inside every
/// root's validity window, so the roots load. It is not enough for a server's
/// own certificate, which may be days old: whether those dates are checked is
/// datesAuthoritativeForTls().
bool isPlausibleForTls();

/// Where the clock's value came from (restore(), syncNtp(), applyClientTime()).
clock_authority::Source source();

/// Whether TLS may check a certificate's notBefore and notAfter against this
/// clock: it came from NTP in this boot or from a hardware RTC, and is
/// plausible (clock_authority::datesAuthoritative()). On an RTC-less board
/// (the X4) a clock restored from NVS or estimated over a sleep can be days
/// behind and still plausible, and a renewed server certificate then reads as
/// not yet valid (issue #766).
bool datesAuthoritativeForTls();

/// What a TLS connect to `peer` ("host:port", for the log) passes to
/// setAllowCertificateDateErrors(): true when the clock is not authoritative,
/// which waives the certificate dates and only them (chain, signature and
/// hostname stay checked). Logs the waiver with the peer, the epoch and where
/// the clock came from, once per peer and clock source.
bool waiveCertificateDates(const char* peer);

/// One SNTP attempt when the clock is not authoritative, however plausible it
/// looks; none while an attempt failed in the last 10 minutes. Every join on the
/// WiFi screen makes one (WifiSelectionActivity::onComplete()), and the network
/// flows that join otherwise before their first TLS connect. Call it once WiFi
/// is up. TLS does not depend on it (waiveCertificateDates()); it corrects the
/// clock everything else reads. Returns whether the clock is authoritative
/// afterwards.
bool syncNtpIfSoftwareClock(const char* preferredServer = nullptr, NtpWait wait = NtpWait::Full);

/// True when an NTP sync failed in the last `withinMs` milliseconds.
bool ntpFailedWithin(uint32_t withinMs);

/// Make the clock usable for TLS: a no-op returning true when it already is,
/// otherwise one SNTP attempt against `preferredServer`. Returns whether the
/// clock ended up plausible.
///
/// CALL THIS AFTER WIFI IS UP AND BEFORE THE FIRST TLS CONNECT of any network
/// flow. Skipping it does not produce a verification warning — it produces a
/// trust store that will not load at all, which surfaces as a bare "connect
/// failed" with no verification error to classify (and therefore no
/// verified->insecure fallback either).
///
/// Failed attempts are rate-limited rather than latched, so a call made before
/// the radio was ready does not poison the rest of the session; repeated calls
/// on a healthy clock cost one time() comparison.
bool ensureUsableForTls(const char* preferredServer = nullptr);

/// Returns the epoch of the last successful NTP sync (from NVS), or 0 if
/// no sync has ever been recorded.
time_t lastSyncTime();

/// How long the deep sleep this boot woke from lasted, in seconds, or 0 when it
/// cannot be established (cold boot, or a clock that was never synced so no
/// sleep-entry epoch was captured). Only restore() paths whose wall clock comes
/// from a source that ran through the sleep — the DS3231 or the LP timer — can
/// produce a real figure; see the definition in HalClock.cpp.
uint32_t lastSleepSeconds();

/// Format the current time for display.  Returns "--:--" if the clock was
/// never synced, prefixes with "~" if approximate.
/// When use24h is false, formats as "2:05pm" / "12:30am".
/// Output is written to `buf` (must be at least 16 bytes).
void formatTime(char* buf, size_t bufSize, bool use24h);

/// Format the current time for log timestamps.  Returns "HH:MM:SS" if
/// synced, or an empty string if not.
void formatLogTime(char* buf, size_t bufSize);

/// Tear down WiFi cleanly: the SNTP client, the connection, the radio.
void wifiOff();

/// Apply a Unix timestamp (e.g., from a hotspot client upload).
/// Only updates system clock if SNTP is not active (clock not synced from network).
/// Bounds check: [2020-01-01, 2100-01-01]. Returns true on success.
bool applyClientTime(time_t timestamp);

}  // namespace HalClock
