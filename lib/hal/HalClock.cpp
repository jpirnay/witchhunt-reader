#include "HalClock.h"

#include <Arduino.h>
#include <HalCapabilities.h>
#include <HalGPIO.h>
#include <Logging.h>
#include <NetworkClient.h>
#include <Preferences.h>
#include <Rtc.h>  // SDK driver, used for every RTC but the DS3231, which is handled inline below
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>  // Needed for I2C communication with the RTC
#include <esp_private/esp_clk.h>
#include <esp_rom_sys.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <soc/rtc.h>
#include <sys/time.h>
#include <time.h>

#include <cstdlib>
#include <cstring>

#include "ClockKeep.h"
#include "HalI2cBus.h"
#include "HttpDate.h"

// ---- RTC / I2C configuration ----------------------------------------------
// Pins for ESP32-C3 (according to https://gist.github.com/CrazyCoder/1c5f846adee18e21f91e264601a6ddce)
// The DS3231's own I2C address. Read from the board profile rather than
// hardcoded, but note the guard in initExternalRTC() is rtcType() == Ds3231, so
// this is only ever used on a board that actually has one -- it is not a generic
// "the RTC" address. A BM8563 answers at 0x51 with different registers and needs
// its own driver, not this one with a different constant.
static uint8_t ds3231Address() { return BoardConfig::ACTIVE.sensors.rtcAddr; }
// static constexpr int I2C_SDA = 8;
// static constexpr int I2C_SCL = 9;
static uint8_t bin2bcd(uint8_t val) { return val + 6 * (val / 10); }
static uint8_t bcd2bin(uint8_t val) { return val - 6 * (val >> 4); }

/**
 * Convert struct tm (interpreted as UTC) to Unix epoch seconds.
 * Replaces mktime(), as mktime considers the local timezone (TZ).
 */
static time_t timegm_compat(const struct tm* tm) {
  int32_t year = tm->tm_year + 1900;
  int32_t month = tm->tm_mon;  // 0-11

  // Helper calculation: days since the beginning of the year
  static const uint16_t days_before_month[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

  // Days since 1970 (considering leap years)
  time_t days = (year - 1970) * 365 + (year - 1969) / 4;
  days += days_before_month[month];

  // Leap year correction for the current year (no extra day before March)
  if (month > 1 && (year % 4 == 0)) {
    days++;
  }
  days += tm->tm_mday - 1;

  return days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
}

// ---- The software clock (a board without a clock chip: the X4) ------------

// While the chip runs, the IDF keeps the wall clock on the crystal and nothing here corrects it. Across a reset or a
// deep sleep the clock is this anchor plus the RTC counter's ticks since (ClockKeep.h). RTC memory survives both and
// is lost with the power. Never valid where the board's clock chip answers: the chip keeps the time there.
RTC_NOINIT_ATTR static clock_keep::Snapshot clockSnapshot;

// What noteWake() read at the top of setup(), and esp_timer at that reading.
static clock_keep::Wake bootWake = {};
static int64_t bootWakeTimerUs = 0;

static bool clockApproximate = true;

// True when the clock was seeded from an NVS epoch too old to be shown to the user (see the
// stale branch in restore()). The wall clock IS set in that case -- a last-known-good time is a
// usable LOWER BOUND for certificate validity windows, cache TTLs and session timestamps, all of
// which previously got 1970 instead -- but the UI must not present it as the time of day.
// Cleared by a successful NTP sync.
static bool clockStaleRestore = false;

// Where the clock's value came from: whether TLS checks certificate dates against it (datesAuthoritativeForTls()).
static clock_authority::Source clockSource = clock_authority::Source::Unset;

// The last failed NTP sync (millis()), shared by ensureUsableForTls()'s and syncNtpIfSoftwareClock()'s backoffs, so
// one failure is not followed at once by another attempt from the next caller.
static bool ntpFailureSeen = false;
static unsigned long lastNtpFailureMs = 0;

static void noteNtpFailure() {
  ntpFailureSeen = true;
  lastNtpFailureMs = millis();
}

// How long the deep sleep that this boot woke from lasted, in seconds; 0 when it
// cannot be established. Set once per boot, reported on the System Information
// screen. Only what ran through the sleep can produce it: the hardware RTC, or
// the tick counter of a sealed sleep. The cold-boot NVS path sets the clock FROM
// the sleep-entry epoch, so it has nothing to measure.
static uint32_t lastSleepSec = 0;
// Sanity bound on the above, shared by both paths: a year. Anything larger means
// a stale NVS epoch, not a real sleep.
static constexpr int64_t MAX_PLAUSIBLE_SLEEP_S = 365LL * 24 * 3600;

static unsigned long lastPeriodicUpdateMs = 0;
static constexpr unsigned long PERIODIC_UPDATE_INTERVAL_MS = 10UL * 60UL * 1000UL;

// ---- NVS helpers ----------------------------------------------------------

// If the last NTP sync is older than this, treat a cold-boot restore as
// unsynced rather than showing a potentially very wrong time.
static constexpr int64_t STALE_THRESHOLD_S = 72 * 3600;  // 72 hours

static constexpr char NVS_NAMESPACE[] = "halclock";
static constexpr char NVS_KEY[] = "epoch";
static constexpr char NVS_SYNC_KEY[] = "lastsync";
// The rate of the deep sleeps (ppb, int32), as the NTP syncs trimmed it. A four-byte blob: Preferences'
// putInt() would link its separate int path, about 400 bytes, for one value.
static constexpr char NVS_SLEEP_RATE_KEY[] = "sleeprate";
// Left over from the temperature drift model ("driftmicro", "lasttempcc", before them "driftcoef", "lasttemp"): not
// read or written any more.
// Sleep-entry epoch, written by saveBeforeSleep() and CONSUMED (zeroed) by restore().
// Deliberately not NVS_KEY: that one is the clock's cold-boot fallback and must
// survive, whereas this must not. Consuming it is what makes the reported
// duration a sleep length rather than "time since the last sleep began" — the
// device can reboot many times between sleeps (every reflash does), and each of
// those boots would otherwise report the same ever-staler figure.
static constexpr char NVS_SLEEP_KEY[] = "sleepmark";
// The POSIX TZ rule in force, kept here as well as in the settings because the settings file is on
// the card: see applyStoredTimezone().
static constexpr char NVS_TZ_KEY[] = "tzrule";

static void nvsWrite(time_t epoch) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putLong64(NVS_KEY, (int64_t)epoch);
    prefs.end();
  }
}

// The learned sleep rate (ClockKeep.h), or the default while none is stored.
static int32_t nvsReadSleepRate() {
  int32_t rate = clock_keep::kDefaultSleepRatePpb;
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    int32_t stored = 0;
    if (prefs.isKey(NVS_SLEEP_RATE_KEY) &&
        prefs.getBytes(NVS_SLEEP_RATE_KEY, &stored, sizeof(stored)) == sizeof(stored) &&
        stored >= -clock_keep::kMaxRatePpb && stored <= clock_keep::kMaxRatePpb) {
      rate = stored;
    }
    prefs.end();
  }
  return rate;
}

static void nvsWriteSleepRate(const int32_t ratePpb) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putBytes(NVS_SLEEP_RATE_KEY, &ratePpb, sizeof(ratePpb));
    prefs.end();
  }
}

static void nvsWriteSyncTime(time_t syncEpoch) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putLong64(NVS_SYNC_KEY, (int64_t)syncEpoch);
    prefs.end();
  }
}

static void nvsWriteSleepMark(time_t epoch) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putLong64(NVS_SLEEP_KEY, (int64_t)epoch);
    prefs.end();
  }
}

// Read the sleep marker and clear it in the same breath, so exactly one boot can
// ever claim a given sleep. Returns 0 when no sleep is pending.
static time_t nvsTakeSleepMark() {
  Preferences prefs;
  time_t epoch = 0;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    epoch = (time_t)prefs.getLong64(NVS_SLEEP_KEY, 0);
    if (epoch != 0) {
      prefs.putLong64(NVS_SLEEP_KEY, 0);  // one write per sleep cycle, not per boot
    }
    prefs.end();
  }
  return epoch;
}

static time_t nvsRead() {
  Preferences prefs;
  time_t epoch = 0;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    epoch = (time_t)prefs.getLong64(NVS_KEY, 0);
    prefs.end();
  }
  return epoch;
}

static time_t nvsReadSyncTime() {
  Preferences prefs;
  time_t syncEpoch = 0;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    syncEpoch = (time_t)prefs.getLong64(NVS_SYNC_KEY, 0);
    prefs.end();
  }
  return syncEpoch;
}

static void nvsWriteTimezone(const char* posixTz) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putString(NVS_TZ_KEY, posixTz);
    prefs.end();
  }
}

// Bring back the rule the last boot ran under, so the clock is on local time before the card can
// be written. FAT stores local time with no zone, so a file written while TZ is unset carries UTC
// for good, and the zone cannot come from the settings at that point: they are on that same card.
// Boots that have never recorded a rule keep UTC until timezones::applyToClock() runs.
static void applyStoredTimezone() {
  char rule[64] = {};  // the longest rule in the table is 30 characters
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) return;
  const bool found = prefs.isKey(NVS_TZ_KEY) && prefs.getString(NVS_TZ_KEY, rule, sizeof(rule)) > 0;
  prefs.end();
  if (!found) return;
  setenv("TZ", rule, 1);
  tzset();
}

// ---- internal helpers -----------------------------------------------------

static bool initExternalRTC();

// The SDK RTC driver. Function-local so it is constructed on first use rather than
// during static init, where the I2C bus is not up yet. Only reached when
// rtcUsesSdkDriver().
static freeink::Rtc& externalRtc() {
  static freeink::Rtc rtc;
  return rtc;
}

// Every RTC but the DS3231, which predates the driver and stays inline (the X3's
// device-validated path). By exclusion on purpose: hasHardwareRtc() is true for any type a
// profile declares and takes the software clock's sleep away, so a type left out here would leave
// that board with no clock at all across a sleep.
static bool rtcUsesSdkDriver() {
  const auto type = HalCapabilities::rtcType();
  return type != BoardConfig::RtcType::None && type != BoardConfig::RtcType::Ds3231;
}

// ---- New internal helpers for DS3231 ---------------------------------------

static bool initExternalRTC() {
  static bool initialized = false;
  static bool exists = false;
  if (initialized) return exists;
  initialized = true;

  // Two drivers. The DS3231 is probed and driven inline below. The others (T5S3's
  // PCF8563TS, X4 Pro's BM8563, Murphy's RX8010SJ) are register-incompatible with it
  // and would return garbage if driven with DS3231 offsets, so they go through the
  // SDK's Rtc lib, which already implements them.
  // Dispatching on rtcType rather than hasHardwareRtc() is what keeps those apart.
  if (rtcUsesSdkDriver()) {
    HalI2cBus::Lock i2cLock;
    exists = externalRtc().begin();
    LOG_INF("CLK", exists ? "Hardware RTC found via SDK driver." : "No hardware RTC found.");
    return exists;
  }
  if (HalCapabilities::rtcType() != BoardConfig::RtcType::Ds3231) {
    LOG_DBG("CLK", "Skipping external RTC init: board profile declares none");
    return false;
  }

  // Wire has already been initialized; no need to call Wire.begin(I2C_SDA, I2C_SCL);
  // Shares the bus with the touch controller on touch boards, which is serviced
  // from the sampler task — see HalI2cBus. No-op on non-touch boards.
  HalI2cBus::Lock i2cLock;
  Wire.beginTransmission(ds3231Address());
  if (Wire.endTransmission() == 0) {
    exists = true;
    LOG_INF("CLK", "DS3231 Hardware via I2C found.");
  } else {
    LOG_INF("CLK", "No DS3231 found.");
  }
  return exists;
}

// Write full date+time to the external RTC (DS3231: all 7 registers inline;
// the others: delegated to the SDK driver). All are operated in UTC.
static void writeExternalRTC(time_t t) {
  struct tm timeinfo;
  gmtime_r(&t, &timeinfo);  // DS3231 is usually operated in UTC

  if (rtcUsesSdkDriver()) {
    freeink::Rtc::DateTime dt;
    dt.year = static_cast<uint16_t>(timeinfo.tm_year + 1900);
    dt.month = static_cast<uint8_t>(timeinfo.tm_mon + 1);
    dt.day = static_cast<uint8_t>(timeinfo.tm_mday);
    dt.hour = static_cast<uint8_t>(timeinfo.tm_hour);
    dt.minute = static_cast<uint8_t>(timeinfo.tm_min);
    dt.second = static_cast<uint8_t>(timeinfo.tm_sec);
    dt.weekday = static_cast<uint8_t>(timeinfo.tm_wday);  // both are 0 = Sunday
    HalI2cBus::Lock i2cLock;
    externalRtc().set(dt);
    return;
  }

  HalI2cBus::Lock i2cLock;
  Wire.beginTransmission(ds3231Address());
  Wire.write(0x00);                             // Start at register 0x00 (seconds)
  Wire.write(bin2bcd(timeinfo.tm_sec));         // 0x00: Seconds
  Wire.write(bin2bcd(timeinfo.tm_min));         // 0x01: Minutes
  Wire.write(bin2bcd(timeinfo.tm_hour));        // 0x02: Hours (24h mode)
  Wire.write(bin2bcd(timeinfo.tm_wday + 1));    // 0x03: Day of week (1-7)
  Wire.write(bin2bcd(timeinfo.tm_mday));        // 0x04: Date (01-31)
  Wire.write(bin2bcd(timeinfo.tm_mon + 1));     // 0x05: Month (01-12, century bit 0 = 20xx)
  Wire.write(bin2bcd(timeinfo.tm_year - 100));  // 0x06: Year (00-99 = 2000-2099)
  Wire.endTransmission();
}

// Read time from the external RTC. Returns 0 when the time cannot be trusted --
// the callers treat 0 as "no usable RTC time", so a stopped oscillator must not
// surface as a valid timestamp. The SDK driver already reports that case by
// returning false on the chip's oscillator-stop flag.
static time_t readExternalRTC() {
  if (rtcUsesSdkDriver()) {
    freeink::Rtc::DateTime dt;
    HalI2cBus::Lock i2cLock;
    if (!externalRtc().now(dt)) return 0;

    struct tm timeinfo = {};
    timeinfo.tm_year = static_cast<int>(dt.year) - 1900;
    timeinfo.tm_mon = static_cast<int>(dt.month) - 1;
    timeinfo.tm_mday = dt.day;
    timeinfo.tm_hour = dt.hour;
    timeinfo.tm_min = dt.minute;
    timeinfo.tm_sec = dt.second;
    timeinfo.tm_isdst = 0;
    return timegm_compat(&timeinfo);
  }

  HalI2cBus::Lock i2cLock;
  Wire.beginTransmission(ds3231Address());
  Wire.write(0x00);
  if (Wire.endTransmission() != 0) return 0;

  Wire.requestFrom(ds3231Address(), (uint8_t)7);
  if (Wire.available() < 7) return 0;

  struct tm timeinfo = {};
  timeinfo.tm_sec = bcd2bin(Wire.read() & 0x7F);
  timeinfo.tm_min = bcd2bin(Wire.read());
  timeinfo.tm_hour = bcd2bin(Wire.read() & 0x3F);
  Wire.read();  // Wochentag überspringen
  timeinfo.tm_mday = bcd2bin(Wire.read());
  timeinfo.tm_mon = bcd2bin(Wire.read()) - 1;
  timeinfo.tm_year = bcd2bin(Wire.read()) + 100;
  timeinfo.tm_isdst = 0;

  return timegm_compat(&timeinfo);
}

static void setSystemClock(time_t epoch) {
  struct timeval tv = {};
  tv.tv_sec = epoch;
  settimeofday(&tv, nullptr);
}

// The wall clock in microseconds, and setting it so: setSystemClock() drops the fraction of a second. `epochUs` is 0 or
// more.
static int64_t wallClockUs() {
  struct timeval tv = {};
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * clock_keep::kUsPerSecond + tv.tv_usec;
}

static void setSystemClockUs(const int64_t epochUs) {
  struct timeval tv = {};
  tv.tv_sec = static_cast<time_t>(epochUs / clock_keep::kUsPerSecond);
  tv.tv_usec = static_cast<suseconds_t>(epochUs % clock_keep::kUsPerSecond);
  settimeofday(&tv, nullptr);
}

// Whether the reset left the RTC domain alone, and with it the tick counter.
static bool rtcDomainKept() {
  switch (esp_rom_get_reset_reason(0)) {
    case RESET_REASON_CHIP_POWER_ON:
    case RESET_REASON_SYS_RTC_WDT:
    case RESET_REASON_SYS_SUPER_WDT:
    case RESET_REASON_SYS_CLK_GLITCH:
      return false;
    default:
      return true;
  }
}

// Anchors the software clock where it stands now.
static void anchorClock(const clock_keep::Known known) {
  const int32_t ratePpb = clock_keep::snapshotValid(clockSnapshot) ? clockSnapshot.sleepRatePpb : nvsReadSleepRate();
  const int64_t wallUs = wallClockUs();
  clockSnapshot = clock_keep::anchored(clockSnapshot, wallUs, rtc_time_get(), ratePpb, known);
}

// NTP has set the clock to `ntpUs` and found it `errorUs` ahead: trims the sleep rate by what the sleeps since the last
// sync left over, and starts the next interval.
static void anchorAfterNtp(const int64_t ntpUs, const int64_t errorUs) {
  clock_keep::LearnResult learned;
  if (clock_keep::snapshotValid(clockSnapshot) && clockSnapshot.syncWallUs > 0) {
    const int64_t intervalUs = ntpUs - clockSnapshot.syncWallUs;
    const auto deepSleptUs = static_cast<int64_t>(clockSnapshot.deepSleptUs);
    learned = clock_keep::learnSleepRate(clockSnapshot.sleepRatePpb, errorUs, intervalUs, deepSleptUs);
    LOG_INF("CLK", "%lld s since the last sync, %lld s of them in %lu stretches of deep sleep: rate %ld -> %ld ppb",
            static_cast<long long>(intervalUs / clock_keep::kUsPerSecond),
            static_cast<long long>(deepSleptUs / clock_keep::kUsPerSecond),
            static_cast<unsigned long>(clockSnapshot.stretches), static_cast<long>(clockSnapshot.sleepRatePpb),
            static_cast<long>(learned.ratePpb));
  }
  anchorClock(clock_keep::Known::TimeOfDay);
  const bool trimmed = learned.verdict == clock_keep::Learned::Updated;
  clock_keep::markSynced(clockSnapshot, ntpUs, trimmed ? learned.ratePpb : clockSnapshot.sleepRatePpb);
  if (trimmed && clock_keep::rateWorthWriting(nvsReadSleepRate(), learned.ratePpb)) nvsWriteSleepRate(learned.ratePpb);
}

static void reanchorClock() {
  if (clock_keep::snapshotValid(clockSnapshot)) anchorClock(clock_keep::Known::AsBefore);
}

// Sets the clock from the snapshot, once per boot: from restore(), or from a boot that goes back to sleep before it
// (saveBeforeSleep(), takeUpBetweenStretches()). A second call does nothing and returns TimeLost.
static clock_keep::Restored continueFromSnapshot() {
  static bool done = false;
  if (done) return {};
  done = true;
  const clock_keep::Restored r = clock_keep::takeUp(clockSnapshot, bootWake);
  if (r.kind == clock_keep::Restore::TimeLost) return r;
  setSystemClockUs(r.wallUs + (esp_timer_get_time() - bootWakeTimerUs));
  return r;
}

// The clock stands on an epoch seeded from NVS after the time was lost: what it may be used for. Too old to show counts
// from the last NTP sync, so a restart of such a boot answers as the boot did.
static void setLowerBoundAuthority(const time_t epoch) {
  const time_t lastSync = nvsReadSyncTime();
  clockStaleRestore = lastSync > 0 && (epoch - lastSync) > STALE_THRESHOLD_S;
  clockSource = clockStaleRestore ? clock_authority::Source::NvsStaleRestore : clock_authority::Source::NvsRestore;
  if (!clockStaleRestore) return;
  // Previously this returned, leaving the clock at 1970. That protected the DISPLAY from
  // showing a badly drifted time, which is right -- but it threw the value away for everyone
  // else, and on these RTC-less boards the machine uses care more than the UI does. A stale
  // epoch is still a sound lower bound: it cannot make a certificate's notBefore look
  // unreached (which 1970 does, and which stops the whole TLS trust store from loading), and
  // it keeps cache TTLs and session timestamps in the right century.
  //
  // So the clock is set and only the authority dropped: clockStaleRestore suppresses the time of
  // day in the UI until an NTP sync replaces it.
  LOG_ERR("CLK",
          "NVS epoch %lld is stale (last NTP sync %lld, %lld h ago); using it as a lower bound, "
          "not for display",
          (long long)epoch, (long long)lastSync, (long long)((epoch - lastSync) / 3600));
}

// ---- public API -----------------------------------------------------------

// ---- The loan clock (loanNow()) ----
// The latest plausible time the device has seen, kept in NVS where crosspoint-reader's TrustedTime
// keeps its floor (lib/TrustedTime, PR #3114, Justin Mitchell), so a device that ran it keeps its
// floor here. The same idea in our clock; not a port. Which clocks may move it: clock_authority, "The loan clock".
// Loop task only: the reader's open, the NTP sync, the sleep entry, a hotspot client's time.
static constexpr const char* LOAN_FLOOR_NAMESPACE = "cptime";
static constexpr const char* LOAN_FLOOR_KEY = "floor";
// Set (to the epoch) when a hotspot client's or a web server's time sets the clock, cleared by the next NTP sync: until
// then the hardware RTC and every epoch saved at a sleep descend from that time, and none of them raises the floor.
static constexpr char NVS_CLIENT_TIME_KEY[] = "clienttime";
// A move of less than this is not written: NVS wear.
static constexpr int64_t LOAN_FLOOR_WRITE_STEP = 60;
static int64_t loanFloor = 0;
static int64_t loanFloorStored = 0;  // what NVS holds
static bool clientTimeSinceNtp = false;
static bool loanStateRead = false;

static void readLoanState() {
  if (loanStateRead) return;
  loanStateRead = true;
  Preferences prefs;
  if (prefs.begin(LOAN_FLOOR_NAMESPACE, true)) {
    loanFloor = loanFloorStored = prefs.getLong64(LOAN_FLOOR_KEY, 0);
    prefs.end();
  }
  if (prefs.begin(NVS_NAMESPACE, true)) {
    clientTimeSinceNtp = prefs.getLong64(NVS_CLIENT_TIME_KEY, 0) != 0;
    prefs.end();
  }
}

// Written when it moved a step from what NVS holds, either way: a floor only ever compared with the last value in RAM
// was never written by calls less than a step apart.
static void setLoanFloor(const int64_t floor) {
  loanFloor = floor;
  const int64_t moved = floor > loanFloorStored ? floor - loanFloorStored : loanFloorStored - floor;
  if (moved < LOAN_FLOOR_WRITE_STEP) return;
  Preferences prefs;
  if (prefs.begin(LOAN_FLOOR_NAMESPACE, false)) {
    prefs.putLong64(LOAN_FLOOR_KEY, floor);
    prefs.end();
    loanFloorStored = floor;
  }
}

static void writeClientTimeMark(const int64_t epoch) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putLong64(NVS_CLIENT_TIME_KEY, epoch);
    prefs.end();
  }
}

// Raises the floor to the clock when the clock may raise it (clock_authority::raisedLoanFloor()).
static void raiseLoanFloor() {
  readLoanState();
  setLoanFloor(clock_authority::raisedLoanFloor(loanFloor, clockSource, static_cast<int64_t>(time(nullptr)),
                                                clientTimeSinceNtp));
}

// NTP has just set the clock to `ntpNow`: the floor follows it either way, and the clock is no client's any more.
static void loanFloorFromNtp(const time_t ntpNow) {
  readLoanState();
  if (clientTimeSinceNtp) {
    clientTimeSinceNtp = false;
    writeClientTimeMark(0);
  }
  const int64_t floor = clock_authority::loanFloorAfterNtp(loanFloor, static_cast<int64_t>(ntpNow));
  if (floor < loanFloor) {
    LOG_INF("CLK", "Loan floor %lld was ahead of NTP; set back to %lld", static_cast<long long>(loanFloor),
            static_cast<long long>(floor));
  }
  setLoanFloor(floor);
}

// A hotspot client or a web server has set the clock to `epoch` (past 2020, never 0): nothing that descends from it may
// raise the floor until NTP is back.
static void loanFloorAfterClientTime(const time_t epoch) {
  readLoanState();
  if (clientTimeSinceNtp) return;
  clientTimeSinceNtp = true;
  writeClientTimeMark(static_cast<int64_t>(epoch));
}

namespace HalClock {

void applyTimezone(const char* posixTz) {
  if (posixTz == nullptr || posixTz[0] == '\0') return;
  // The usual case at boot, restore() having got here first: one flash write per change of zone,
  // not one per boot.
  const char* current = getenv("TZ");
  if (current != nullptr && strcmp(current, posixTz) == 0) return;
  setenv("TZ", posixTz, 1);
  tzset();
  nvsWriteTimezone(posixTz);
  LOG_DBG("CLK", "Timezone applied: %s", posixTz);
}

static const char* sntpStatusName(sntp_sync_status_t status) {
  switch (status) {
    case SNTP_SYNC_STATUS_RESET:
      return "reset";
    case SNTP_SYNC_STATUS_IN_PROGRESS:
      return "in progress";
    case SNTP_SYNC_STATUS_COMPLETED:
      return "completed";
    default:
      return "unknown";
  }
}

// ---- direct SNTP query ----------------------------------------------------
//
// esp_sntp_init() sends nothing when it is called. IDF ships
// CONFIG_LWIP_SNTP_STARTUP_DELAY=y with CONFIG_LWIP_SNTP_MAXIMUM_STARTUP_DELAY=5000, so
// sntp_init() arms sys_timeout(LWIP_RAND() % 5000, sntp_request) and the FIRST packet leaves
// after a uniformly random 0-5000 ms. The delay exists so a fleet of devices does not stampede a
// public pool at power-on; on a sync the user is sitting and watching it is 2.5 s of dead air on
// average (measured 3.41 s in a KOReader sync trace, against an exchange that takes tens of ms),
// and it is compiled into the prebuilt SDK libs where sdkconfig cannot reach it.
//
// A client SNTP request is a single 48-byte datagram, so asking directly costs a few lines and
// skips both the startup delay and lwip's serial 3-s-per-server timeout: every target is asked at
// once and the first valid answer wins. This is a fast path only -- syncNtp() falls back to the
// full esp_sntp client whenever it returns false, so hostname servers, DNS, and the polling
// behaviour all still exist untouched behind it.
namespace {

constexpr uint16_t NTP_PORT = 123;
constexpr size_t NTP_PACKET_SIZE = 48;
// Seconds between the NTP epoch (1900-01-01) and the Unix epoch (1970-01-01).
constexpr uint32_t NTP_TO_UNIX_OFFSET = 2208988800UL;
// A malformed or spoofed reply that sets the clock is worse than no sync at all -- it would also
// silently break TLS certificate validity checks -- so anything outside a plausible window is
// dropped rather than trusted.
constexpr time_t NTP_MIN_PLAUSIBLE_EPOCH = 1735689600;  // 2025-01-01
constexpr time_t NTP_MAX_PLAUSIBLE_EPOCH = 2524608000;  // 2050-01-01
// Generous: a gateway answers in single-digit ms and a public server in tens. Exceeding this
// means the fast path is not going to work here, and the fallback wants the remaining budget.
constexpr uint32_t QUICK_SNTP_TIMEOUT_MS = 1000;

bool isUnsetAddress(const IPAddress& addr) { return static_cast<uint32_t>(addr) == 0; }

bool quickSntpQuery(const IPAddress* targets, size_t targetCount, int64_t& outEpochUs, IPAddress& outSource) {
  WiFiUDP udp;
  if (udp.begin(0) == 0) {
    LOG_DBG("CLK", "Quick SNTP: could not open a UDP socket");
    return false;
  }

  uint8_t packet[NTP_PACKET_SIZE] = {};
  packet[0] = 0x1B;  // LI=0 (no warning), VN=3, Mode=3 (client)

  size_t sent = 0;
  for (size_t i = 0; i < targetCount; ++i) {
    if (isUnsetAddress(targets[i])) continue;
    if (udp.beginPacket(targets[i], NTP_PORT) != 1) continue;
    udp.write(packet, NTP_PACKET_SIZE);
    if (udp.endPacket() == 1) sent++;
  }
  if (sent == 0) {
    udp.stop();
    return false;
  }

  const uint32_t deadline = millis() + QUICK_SNTP_TIMEOUT_MS;
  while (static_cast<int32_t>(millis() - deadline) < 0) {
    const int size = udp.parsePacket();
    if (size <= 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }

    uint8_t reply[NTP_PACKET_SIZE] = {};
    const int received = (size >= static_cast<int>(NTP_PACKET_SIZE)) ? udp.read(reply, NTP_PACKET_SIZE) : 0;
    // Whatever that datagram was, none of it may be left behind: parsePacket() refuses to fetch
    // the next one while the receive buffer still holds anything, and with several servers asked
    // at once the good answer is often the one queued behind the bad. A runt datagram we never
    // read, or the tail of an authenticated reply (48 bytes of SNTP plus a key id and digest),
    // would otherwise wedge this loop until the deadline.
    udp.flush();
    if (received < static_cast<int>(NTP_PACKET_SIZE)) {
      continue;
    }

    const uint8_t leapIndicator = reply[0] >> 6;
    const uint8_t mode = reply[0] & 0x07;
    const uint8_t stratum = reply[1];
    // LI=3 is the server declaring its own clock unsynchronised; mode 4 is a server reply and 5
    // a broadcast; stratum 0 is a kiss-o'-death packet and 16+ means unsynchronised. Any of those
    // is an answer that arrived but must not be believed.
    if (leapIndicator == 3 || (mode != 4 && mode != 5) || stratum == 0 || stratum > 15) {
      continue;
    }

    // Transmit timestamp, seconds part: bytes 40..43, big endian.
    const uint32_t ntpSeconds = (static_cast<uint32_t>(reply[40]) << 24) | (static_cast<uint32_t>(reply[41]) << 16) |
                                (static_cast<uint32_t>(reply[42]) << 8) | static_cast<uint32_t>(reply[43]);
    if (ntpSeconds <= NTP_TO_UNIX_OFFSET) continue;

    const time_t epoch = static_cast<time_t>(ntpSeconds - NTP_TO_UNIX_OFFSET);
    if (epoch < NTP_MIN_PLAUSIBLE_EPOCH || epoch > NTP_MAX_PLAUSIBLE_EPOCH) {
      LOG_DBG("CLK", "Quick SNTP: rejecting implausible epoch %lld from %s", (long long)epoch,
              udp.remoteIP().toString().c_str());
      continue;
    }

    // And its fraction, bytes 44..47: setting the second alone put the clock up to a second behind.
    const uint32_t ntpFraction = (static_cast<uint32_t>(reply[44]) << 24) | (static_cast<uint32_t>(reply[45]) << 16) |
                                 (static_cast<uint32_t>(reply[46]) << 8) | static_cast<uint32_t>(reply[47]);
    outEpochUs = static_cast<int64_t>(epoch) * clock_keep::kUsPerSecond + clock_keep::ntpFractionUs(ntpFraction);
    outSource = udp.remoteIP();
    udp.stop();
    return true;
  }

  udp.stop();
  return false;
}

// ---- the time from a web server -------------------------------------------
//
// Some networks let web traffic out and nothing on UDP port 123. A board without a clock chip then never got the time
// there. Every web answer carries it, in whole seconds, and an address made for connectivity checks gives it without
// content and without TLS, which would want the time first.

// The answer to a HEAD request for http://<host>/generate_204, asked at `ip`, or by name when that is null.
bool httpDateQuery(const IPAddress* ip, const char* host, int64_t& outEpochUs) {
  constexpr uint16_t HTTP_PORT = 80;
  constexpr uint32_t HTTP_DATE_TIMEOUT_MS = 1000;
  const uint32_t start = millis();
  NetworkClient client;
  const int connected =
      ip ? client.connect(*ip, HTTP_PORT, HTTP_DATE_TIMEOUT_MS) : client.connect(host, HTTP_PORT, HTTP_DATE_TIMEOUT_MS);
  if (!connected) {
    LOG_DBG("CLK", "HTTP date: no connection to %s after %lu ms", host, millis() - start);
    return false;
  }

  char request[128];
  const int length = snprintf(request, sizeof(request),
                              "HEAD /generate_204 HTTP/1.1\r\nHost: %s\r\nCache-Control: no-cache\r\n"
                              "Connection: close\r\n\r\n",
                              host);
  if (length <= 0 || length >= static_cast<int>(sizeof(request)) ||
      client.write(reinterpret_cast<const uint8_t*>(request), length) != static_cast<size_t>(length)) {
    client.stop();
    return false;
  }

  http_date::HeadReader head;
  const uint32_t asked = millis();
  bool more = true;
  while (more && millis() - asked < HTTP_DATE_TIMEOUT_MS) {
    uint8_t chunk[64];
    const int size = client.available() > 0 ? client.read(chunk, sizeof(chunk)) : 0;
    if (size <= 0) {
      if (!client.connected()) break;
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    for (int i = 0; i < size && more; ++i) more = head.feed(static_cast<char>(chunk[i]));
  }
  client.stop();

  const int64_t epoch = head.epoch();
  if (epoch < NTP_MIN_PLAUSIBLE_EPOCH || epoch > NTP_MAX_PLAUSIBLE_EPOCH) {
    LOG_DBG("CLK", "HTTP date: no usable answer from %s after %lu ms (epoch %lld)", host, millis() - start,
            static_cast<long long>(epoch));
    return false;
  }
  // The server cut the fraction off: half a second is the least wrong guess.
  outEpochUs = epoch * clock_keep::kUsPerSecond + clock_keep::kUsPerSecond / 2;
  LOG_INF("CLK", "HTTP date: %s answered in %lu ms", host, millis() - start);
  return true;
}

// The clock stands on a time nobody vouches for, from a hotspot client or a web server: the RTC and NVS take it, the
// loan floor and the drift learner do not.
void keepUnvouchedTime(const time_t epoch, const clock_authority::Source source) {
  clockApproximate = false;
  clockStaleRestore = false;
  clockSource = source;
  // It reaches the RTC and the NVS epoch below, with whatever year it has, but never the loan floor.
  loanFloorAfterClientTime(epoch);

  if (initExternalRTC()) {
    writeExternalRTC(epoch);
    LOG_DBG("CLK", "Persisted the time to the hardware RTC");
  } else {
    anchorClock(clock_keep::Known::TimeOfDay);
  }

  nvsWrite(epoch);
  nvsWriteSyncTime(epoch);
}

// NTP has failed: sets the clock from a web server, unless it is one that is better left alone.
bool syncHttpDate(const NtpWait wait) {
  if (!clock_authority::httpDateMaySet(clockSource, time(nullptr))) return false;
  // Cloudflare's resolver address serves its connectivity check too, and needs no name lookup, which blocks for
  // seconds on a network without internet. Same company as the built-in NTP address, so nobody new is asked.
  const IPAddress cloudflare(1, 1, 1, 1);
  int64_t epochUs = 0;
  bool found = httpDateQuery(&cloudflare, "cp.cloudflare.com", epochUs);
  // Networks that force their own name server block that address. This is the join screen's captive portal probe.
  if (!found && wait == NtpWait::Full) found = httpDateQuery(nullptr, "connectivitycheck.gstatic.com", epochUs);
  if (!found) return false;

  const int64_t errorUs = wallClockUs() - epochUs;
  setSystemClockUs(epochUs);
  const auto epoch = static_cast<time_t>(epochUs / clock_keep::kUsPerSecond);
  keepUnvouchedTime(epoch, clock_authority::Source::HttpDate);
  LOG_INF("CLK", "Clock set from a web server's date, epoch %lld; it was %lld ms off", static_cast<long long>(epoch),
          static_cast<long long>(errorUs / 1000));
  return true;
}

}  // namespace

bool syncNtp(char* errorBuf, size_t errorBufSize, const char* preferredServer, const NtpWait wait) {
  if (errorBuf && errorBufSize > 0) {
    errorBuf[0] = '\0';
  }

  if (WiFi.status() != WL_CONNECTED) {
    if (errorBuf && errorBufSize > 0) {
      snprintf(errorBuf, errorBufSize, "WiFi disconnected");
    }
    LOG_ERR("CLK", "NTP sync failed: WiFi disconnected");
    noteNtpFailure();
    return false;
  }

  const unsigned long syncStartMs = millis();
  LOG_DBG("CLK", "NTP sync start: dns=%s gw=%s rssi=%ld ip=%s", WiFi.dnsIP().toString().c_str(),
          WiFi.gatewayIP().toString().c_str(), static_cast<long>(WiFi.RSSI()), WiFi.localIP().toString().c_str());

  // The clock before the sync. esp_timer carries it to the moment it was set, whichever way that happens below.
  const int64_t localUs = wallClockUs();
  const int64_t localTimerUs = esp_timer_get_time();

  const bool havePreferred = (preferredServer != nullptr) && (preferredServer[0] != '\0');

  // Ask directly first; see the quickSntpQuery() comment for why the SDK's own client cannot be
  // asked to hurry. Everything below this block is unchanged and still runs whenever it fails.
  bool synced = false;
  {
    IPAddress quickTargets[2];
    size_t quickCount = 0;
    if (havePreferred) {
      // A configured server is a deliberate choice, so the fast path either uses that server or
      // steps aside entirely -- it must never quietly sync from somewhere the user did not pick.
      // Only an IP literal qualifies: resolving a hostname is the one part of this that can block
      // unpredictably, and the full client below already does it properly.
      IPAddress preferredIp;
      if (preferredIp.fromString(preferredServer)) {
        quickTargets[quickCount++] = preferredIp;
      }
    } else {
      // No configured server. The gateway is one hop away and most home routers answer NTP; the
      // Cloudflare anycast address needs no DNS. Both are asked at once and the first valid
      // answer wins, so a router that does not serve time costs nothing.
      const IPAddress gateway = WiFi.gatewayIP();
      if (!isUnsetAddress(gateway)) {
        quickTargets[quickCount++] = gateway;
      }
      quickTargets[quickCount++] = IPAddress(162, 159, 200, 1);
    }

    int64_t quickEpochUs = 0;
    IPAddress quickSource;
    if (quickCount > 0 && quickSntpQuery(quickTargets, quickCount, quickEpochUs, quickSource)) {
      setSystemClockUs(quickEpochUs);
      LOG_INF("CLK", "Quick SNTP: %s answered in %lu ms", quickSource.toString().c_str(), millis() - syncStartMs);
      synced = true;
    } else if (wait == NtpWait::Brief && quickCount > 0) {
      LOG_INF("CLK", "Quick SNTP: no usable answer after %lu ms", millis() - syncStartMs);
      // A server of the user's own is a choice: only the full attempt, which asks the built-in ones too, goes past it.
      return !havePreferred && syncHttpDate(wait);
    } else {
      LOG_DBG("CLK", "Quick SNTP: no usable answer after %lu ms; falling back to the SNTP client",
              millis() - syncStartMs);
    }
  }

  if (!synced) {
    if (esp_sntp_enabled()) {
      esp_sntp_stop();
    }

    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    // Register servers in priority order. A user-configured server (host or IP),
    // when set, is polled first. The hardcoded anycast IP (Cloudflare
    // time.cloudflare.com) needs no DNS lookup, so it always sits ahead of the
    // pool hostname -- this avoids a full timeout when the local resolver is slow
    // to answer right after DHCP. SNTP polls all registered servers, so a working
    // answer from any of them completes the sync.
    uint8_t idx = 0;
    if (havePreferred) {
      esp_sntp_setservername(idx++, preferredServer);
      LOG_DBG("CLK", "NTP preferred server: %s", preferredServer);
    }
    esp_sntp_setservername(idx++, "162.159.200.1");
    esp_sntp_setservername(idx++, "pool.ntp.org");
    esp_sntp_init();

    int retry = 0;
    constexpr int maxRetries = 50;  // 5 seconds
    while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED && retry < maxRetries) {
      vTaskDelay(100 / portTICK_PERIOD_MS);
      retry++;
    }

    if (retry >= maxRetries) {
      const char* statusName = sntpStatusName(sntp_get_sync_status());
      LOG_ERR("CLK", "NTP sync timeout after %lu ms (%s, dns=%s)", millis() - syncStartMs, statusName,
              WiFi.dnsIP().toString().c_str());
      // Stop SNTP on the failure path so a later applyClientTime() (which
      // refuses while SNTP is enabled) isn't blocked by a dangling instance.
      esp_sntp_stop();
      // Noted whatever the web server says: NTP itself is not asked again for a while.
      noteNtpFailure();
      if (syncHttpDate(wait)) return true;
      if (errorBuf && errorBufSize > 0) {
        snprintf(errorBuf, errorBufSize, "NTP timeout (%s)", statusName);
      }
      return false;
    }
  }

  // NTP sync yields authoritative time.
  clockApproximate = false;
  clockStaleRestore = false;
  clockSource = clock_authority::Source::Ntp;
  ntpFailureSeen = false;
  const int64_t ntpUs = wallClockUs();
  const int64_t errorUs = localUs + (esp_timer_get_time() - localTimerUs) - ntpUs;  // local minus NTP
  const auto ntpNow = static_cast<time_t>(ntpUs / clock_keep::kUsPerSecond);
  // The hardware RTC is written here and in applyClientTime(), where a new time arrives, and
  // nowhere else. It used to be written at every sleep as well, but on those boards the system
  // clock came from the chip in the first place, so that only fed its own rounding back into it:
  // restore() floors the chip's reading to a second, time() floors again, and writing the seconds
  // register restarts the chip's sub-second count. It cost about a second per sleep (1.3 s on an
  // X3, 1.4 s on a Murphy; that X3 sat 57 s behind), where a DS3231 left alone loses about a minute
  // a year.
  if (initExternalRTC()) {
    writeExternalRTC(ntpNow);
  } else {
    anchorAfterNtp(ntpUs, errorUs);
  }
  nvsWrite(ntpNow);
  nvsWriteSyncTime(ntpNow);
  loanFloorFromNtp(ntpNow);

  LOG_INF("CLK", "NTP synced, epoch %lld; the clock was %lld ms off", static_cast<long long>(ntpNow),
          static_cast<long long>(errorUs / 1000));
  return true;
}

bool syncNtp(const char* preferredServer) { return syncNtp(nullptr, 0, preferredServer); }

void noteWake() {
  bootWake.ticksNow = rtc_time_get();
  bootWakeTimerUs = esp_timer_get_time();
  bootWake.slowCal = esp_clk_slowclk_cal_get();
  bootWake.rtcDomainKept = rtcDomainKept();
}

void takeUpBetweenStretches() { continueFromSnapshot(); }

uint32_t sleepStretchSeconds() { return clock_keep::snapshotValid(clockSnapshot) ? clock_keep::kSleepStretchS : 0; }

void saveBeforeSleep() {
  // A boot that refuses the press and goes back to sleep never ran restore().
  continueFromSnapshot();
  raiseLoanFloor();
  if (!isSynced()) {
    return;
  }
  const time_t epoch = time(nullptr);
  nvsWrite(epoch);
  nvsWriteSleepMark(epoch);
  LOG_DBG("CLK", "Saved epoch %lld before sleep", (long long)epoch);
}

void sealForDeepSleep() {
  if (!clock_keep::snapshotValid(clockSnapshot)) return;  // a clock chip keeps the time, or it was never set
  const int64_t wallUs = wallClockUs();
  clock_keep::seal(clockSnapshot, wallUs, rtc_time_get());
  // The caller's next step never returns and reads no variable of this file, so link-time optimisation may take the
  // stores for dead.
  asm volatile("" ::: "memory");
}

void restore() {
  applyStoredTimezone();

  // Claim any pending sleep marker up front, exactly once per boot. Only the
  // branches below whose wall clock came from a source that ran THROUGH the
  // sleep can turn it into a duration; the rest just consume it so a later boot
  // cannot report a stale one.
  const time_t sleepEntryEpoch = nvsTakeSleepMark();

  // PRIORITY 1: the hardware RTC
  if (initExternalRTC()) {
    time_t rtcTime = readExternalRTC();
    if (rtcTime > 1577836800) {  // Check if time is after 2020 (plausible timestamp)
      // The DS3231 ran through the sleep, so the difference against the marker
      // saveBeforeSleep() persisted on the way in is the sleep duration. The marker is
      // zero on any boot that did not follow a sleep (a reflash, a reset), which
      // is what keeps this from reporting time-since-last-sleep instead.
      const int64_t slept = static_cast<int64_t>(rtcTime - sleepEntryEpoch);
      if (sleepEntryEpoch > 0 && slept > 0 && slept < MAX_PLAUSIBLE_SLEEP_S) {
        lastSleepSec = static_cast<uint32_t>(slept);
      }
      setSystemClock(rtcTime);
      clockSnapshot.magic = 0;
      clockApproximate = false;
      clockSource = clock_authority::Source::HardwareRtc;
      LOG_INF("CLK", "Got time from hardware RTC. Last deep sleep %us", lastSleepSec);
      return;
    }
  }

  // A restart goes through here as well: anchored at the last moment, it costs microseconds. Without a free slot (the
  // IDF has five) it falls back to the anchor updatePeriodic() keeps.
  esp_register_shutdown_handler(reanchorClock);

  clockApproximate = true;
  const clock_keep::Restored r = continueFromSnapshot();
  if (r.kind != clock_keep::Restore::TimeLost) {
    const uint64_t sleptUs = clock_keep::takeThisSleepUs(clockSnapshot);
    const uint64_t sleptSec = sleptUs / clock_keep::kUsPerSecond;
    if (sleptSec < static_cast<uint64_t>(MAX_PLAUSIBLE_SLEEP_S)) lastSleepSec = static_cast<uint32_t>(sleptSec);
    const time_t epoch = time(nullptr);
    if (clock_keep::timeOfDayKnown(clockSnapshot)) {
      clockSource = clock_authority::Source::SleepEstimate;
    } else {
      setLowerBoundAuthority(epoch);
    }
    const bool slept = r.kind == clock_keep::Restore::DeepSleep;
    LOG_INF("CLK", "Clock went on over a %s of %llu ms, epoch %lld", slept ? "deep sleep" : "reset",
            static_cast<unsigned long long>((slept ? sleptUs : r.elapsedUs) / 1000), static_cast<long long>(epoch));
    return;
  }

  const time_t epoch = nvsRead();
  if (epoch <= 0) return;
  // No snapshot but the counter ran on: the first boot after an update from a build that kept its own. The IDF carried
  // its clock over that restart, so it stands, if it is one that can follow the stored epoch.
  const time_t running = time(nullptr);
  constexpr auto kMaxRunSec = static_cast<time_t>(clock_keep::kMaxRestoreUs / clock_keep::kUsPerSecond);
  if (bootWake.rtcDomainKept && running >= epoch && running - epoch < kMaxRunSec) {
    anchorClock(clock_keep::Known::TimeOfDay);
    clockSource = clock_authority::Source::SleepEstimate;
    LOG_INF("CLK", "No snapshot; the running clock stands, epoch %lld", static_cast<long long>(running));
    return;
  }
  // The time is lost: a power-on, or a sleep with the rail cut. The last epoch written is a lower bound.
  setSystemClock(epoch);
  anchorClock(clock_keep::Known::LowerBound);
  setLowerBoundAuthority(epoch);
  LOG_INF("CLK", "Restored from NVS, epoch %lld (no elapsed correction)", static_cast<long long>(epoch));
}

time_t now() {
  if (!isSynced()) {
    return 0;
  }
  return time(nullptr);
}

void updatePeriodic() {
  // DS3231 (if present) has priority, synchronize the system time
  // every 10 minutes directly against the RTC, instead of calculating.
  if (initExternalRTC()) {
    unsigned long nowMs = millis();
    if (nowMs - lastPeriodicUpdateMs >= PERIODIC_UPDATE_INTERVAL_MS) {
      time_t rtcTime = readExternalRTC();
      if (rtcTime > 1577836800) {  // Check if time is after 2020 (plausible timestamp)
        lastPeriodicUpdateMs = nowMs;
        setSystemClock(rtcTime);
        LOG_DBG("CLK", "Systemtime has been taken from the hardware RTC");
      }
    }
    return;
  }

  const unsigned long nowMs = millis();
  if (nowMs - lastPeriodicUpdateMs < PERIODIC_UPDATE_INTERVAL_MS) {
    return;
  }
  lastPeriodicUpdateMs = nowMs;
  // A crash restarts from here: no more than an interval goes through the RC oscillator.
  reanchorClock();
}

int64_t loanNow() {
  raiseLoanFloor();
  return clock_authority::loanTime(loanFloor, static_cast<int64_t>(time(nullptr)));
}

bool isSynced() {
  // Deliberately false for a stale restore even though the clock IS set. Every caller of this is
  // asking "may I present or record this as the time?", and a lower bound is not that. Keeping
  // the answer no preserves the previous behaviour exactly at all of them -- status bars, reading
  // stats timestamps -- while time() itself now returns something
  // usable for the machine checks that read it directly (isPlausibleForTls, cache TTLs).
  return time(nullptr) > 1577836800 && !clockStaleRestore;  // > 2020-01-01
}

bool isApproximate() { return clockApproximate; }

bool isPlausibleForTls() {
  // Lower bound: comfortably after the newest curated root's notBefore, so any clock at or
  // past it satisfies every one of them. Upper bound: the curated set's latest notAfter is
  // 2038, so cap below that — a wildly-wrong FUTURE clock breaks notAfter just as effectively
  // as 1970 breaks notBefore, and must also be treated as "needs SNTP".
  return clock_authority::plausibleForTls(time(nullptr));
}

clock_authority::Source source() { return clockSource; }

bool datesAuthoritativeForTls() { return clock_authority::datesAuthoritative(clockSource, time(nullptr)); }

bool waiveCertificateDates(const char* peer) {
  if (datesAuthoritativeForTls()) return false;
  // One line per peer and clock source: a download in ranges connects once per range.
  static uint32_t lastLogged = 0;
  uint32_t key = 2166136261u ^ static_cast<uint8_t>(clockSource);
  for (const char* c = peer ? peer : ""; *c; ++c) {
    key = (key ^ static_cast<uint8_t>(*c)) * 16777619u;
  }
  if (key != lastLogged) {
    lastLogged = key;
    LOG_INF("CLK", "TLS %s: certificate dates not checked (chain and name are): the clock, epoch %lld, is %s",
            peer ? peer : "?", static_cast<long long>(time(nullptr)), clock_authority::describe(clockSource));
  }
  return true;
}

bool ntpFailedWithin(const uint32_t withinMs) { return ntpFailureSeen && millis() - lastNtpFailureMs < withinMs; }

bool syncNtpIfSoftwareClock(const char* preferredServer, const NtpWait wait) {
  if (!clock_authority::softwareClockNtpDue(clockSource, time(nullptr),
                                            ntpFailedWithin(clock_authority::kRetryAfterFailureMs))) {
    return datesAuthoritativeForTls();
  }
  LOG_INF("CLK", "The clock is %s (epoch %lld): running SNTP", clock_authority::describe(clockSource),
          static_cast<long long>(time(nullptr)));
  syncNtp(nullptr, 0, preferredServer, wait);
  return datesAuthoritativeForTls();
}

bool ensureUsableForTls(const char* preferredServer) {
  if (isPlausibleForTls()) {
    // Deliberately no SNTP round-trip here even when the clock is only "approximate": the
    // cert-date check passes anywhere inside the roots' validity window, so an NVS-restored
    // clock that is hours out still verifies. Syncing anyway would cost ~5 s (and an
    // intermittent timeout) on every cold start that already had a good-enough time, and would
    // churn the heap right before the handshake's peak allocations.
    return true;
  }

  // Rate-limit FAILED attempts instead of latching "attempted" forever. A one-shot latch means
  // a single call made before the radio was ready disables the sync for the rest of the
  // session, and every later TLS connect then fails to load its trust store with no way back.
  // Any failed sync counts, syncNtpIfSoftwareClock()'s included, so the two do not run the
  // timeout back to back.
  constexpr uint32_t RETRY_MIN_INTERVAL_MS = 30000;
  if (ntpFailedWithin(RETRY_MIN_INTERVAL_MS)) {
    return false;
  }

  LOG_INF("CLK", "Clock unset/implausible for TLS (epoch %lld); running SNTP before the handshake",
          static_cast<long long>(time(nullptr)));
  char err[64] = {0};
  if (!syncNtp(err, sizeof(err), preferredServer)) {
    LOG_ERR("CLK", "SNTP failed (%s) — the TLS trust store will not load until the clock is set", err);
    return false;
  }
  LOG_INF("CLK", "SNTP complete; epoch now %lld", static_cast<long long>(time(nullptr)));
  return isPlausibleForTls();
}

time_t lastSyncTime() { return nvsReadSyncTime(); }

uint32_t lastSleepSeconds() { return lastSleepSec; }

bool isTimeOfDayKnown() { return isSynced() && clock_authority::keptTimeThroughSleep(clockSource); }

void formatTime(char* buf, size_t bufSize, bool use24h) {
  if (!isTimeOfDayKnown()) {
    snprintf(buf, bufSize, "--:--");
    return;
  }

  time_t t = time(nullptr);
  struct tm timeinfo;
  localtime_r(&t, &timeinfo);

  const char* prefix = isApproximate() ? "~" : "";

  if (use24h) {
    snprintf(buf, bufSize, "%s%02d:%02d", prefix, timeinfo.tm_hour, timeinfo.tm_min);
  } else {
    int hour = timeinfo.tm_hour % 12;
    if (hour == 0) hour = 12;
    const char* ampm = timeinfo.tm_hour < 12 ? "AM" : "PM";
    snprintf(buf, bufSize, "%s%d:%02d%s", prefix, hour, timeinfo.tm_min, ampm);
  }
}

bool isStaleRestore() { return clockStaleRestore; }

void formatLogTime(char* buf, size_t bufSize) {
  if (!isSynced()) {
    buf[0] = '\0';
    return;
  }

  time_t t = time(nullptr);
  struct tm timeinfo;
  localtime_r(&t, &timeinfo);
  snprintf(buf, bufSize, "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
}

void wifiOff() {
  if (esp_sntp_enabled()) {
    esp_sntp_stop();
  }
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);
}

bool applyClientTime(time_t timestamp) {
  // Validate bounds: [2020-01-01, 2100-01-01]
  static constexpr time_t MIN_TIMESTAMP = 1577836800;  // 2020-01-01 UTC
  static constexpr time_t MAX_TIMESTAMP = 4102444800;  // 2100-01-01 UTC

  if (timestamp < MIN_TIMESTAMP || timestamp > MAX_TIMESTAMP) {
    LOG_ERR("CLK", "Client time %lld out of bounds [%lld, %lld]", (long long)timestamp, (long long)MIN_TIMESTAMP,
            (long long)MAX_TIMESTAMP);
    return false;
  }

  // Only apply when SNTP is not active (clock not synced from network).
  // NTP-synced time has priority and should never be overwritten by a client.
  if (esp_sntp_enabled()) {
    LOG_INF("CLK", "SNTP is active; not applying client time");
    return false;
  }

  // If we're in STA mode (connected to WiFi as a regular station), don't apply
  // client time: the join asked NTP (WifiSelectionActivity::onComplete()).
  if (WiFi.getMode() == WIFI_STA) {
    LOG_INF("CLK", "In STA mode; not applying client time");
    return false;
  }

  setSystemClock(timestamp);
  LOG_INF("CLK", "Applied client time: %lld", (long long)timestamp);
  // Any machine on the hotspot sends this, with whatever year its own clock has.
  keepUnvouchedTime(timestamp, clock_authority::Source::Client);
  return true;
}

}  // namespace HalClock
