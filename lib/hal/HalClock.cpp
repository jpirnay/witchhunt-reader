#include "HalClock.h"

#include <Arduino.h>
#include <HalCapabilities.h>
#include <HalGPIO.h>
#include <Logging.h>
#include <Preferences.h>
#include <Rtc.h>  // SDK driver, used for every RTC but the DS3231, which is handled inline below
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>  // Needed for I2C communication with the RTC
#include <esp_private/esp_clk.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

#include <cstdlib>
#include <cstring>

#include "ClockDrift.h"
#include "FloatBits.h"
#include "HalI2cBus.h"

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

// ---- RTC-memory state (survives deep sleep, not cold boot) ----------------

// The snapshot's layout. The temperature is hundredths of a degree in an int32_t; the previous magic marks a snapshot
// from firmware that kept it as a float, which rtcValid() still reads (an update's reboot keeps RTC memory).
static constexpr uint32_t CLOCK_RTC_MAGIC = 0xC10C4B1E;
static constexpr uint32_t CLOCK_RTC_MAGIC_FLOAT_TEMP = 0xC10C4B1D;
// Set when the LP timer will KEEP RUNNING from this capture until the next restore(), so the
// elapsed-time correction in restore() is usable. That is true for every reboot (a CPU reset
// leaves the RTC domain running) and for a deep sleep that holds the clock rail up; it is false
// only for a deep sleep that powers the rail down (X3, or useClock off).
//
// Previously named ..._LP_VALID and set only from saveBeforeSleep(), which made it mean "the LP
// timer survives the upcoming SLEEP". restore() reads it as "the LP timer is usable NOW", and
// those differ for a reboot -- which is how syncNtp()'s capture(false) came to strand the clock
// on the uncorrected NVS path after every silent restart.
static constexpr uint32_t CLOCK_RTC_FLAG_LP_CONTINUOUS = 0x00000001u;

// The temperature drift model (about 2 minutes a day per degree C off the captured temperature, first-order, over the
// interval) is in ClockDrift.h, in integers: the C3 has no FPU.

RTC_NOINIT_ATTR static uint32_t rtcClockMagic;
RTC_NOINIT_ATTR static uint32_t rtcClockFlags;
RTC_NOINIT_ATTR static time_t rtcEpoch;       // last-known unix epoch
RTC_NOINIT_ATTR static uint64_t rtcLpTimeUs;  // esp_clk_rtc_time() at capture
RTC_NOINIT_ATTR static uint32_t rtcSlowCal;   // esp_clk_slowclk_cal_get() at capture
RTC_NOINIT_ATTR static int32_t rtcTempCenti;  // chip temperature at capture, 0.01 C (clock_drift::kTempUnknown)
RTC_NOINIT_ATTR static uint32_t rtcStateChecksum;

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
// cannot be established. Set once by restore(), reported on the System Information
// screen. Only the two authoritative restore paths can produce it: the DS3231 and
// the LP-timer correction both give a wall clock derived independently of the
// sleep-entry epoch, so the difference between them is real elapsed time. The
// cold-boot NVS path sets the clock FROM that same epoch, so its difference is
// zero by construction and tells us nothing.
static uint32_t lastSleepSec = 0;
// Sanity bound on the above, shared by both paths: a year. Anything larger means
// a stale NVS epoch or a corrupt snapshot, not a real sleep.
static constexpr int64_t MAX_PLAUSIBLE_SLEEP_S = 365LL * 24 * 3600;

// Drift correction scale factor (learned from NTP sync results), in millionths.
//
// Raw temp drift model uses 2 min/day/°C -> factor = 120/86400. This is a
// generic base model. The actual board may behave a bit differently. On each
// NTP sync we estimate how the local clock error compares to the model and
// update this scale factor slightly to converge toward real world behavior.
//
// clock_drift::kScaleOne means we trust 2 min/day/°C exactly. If the device is
// slower/faster than that, NTP drift calibration adjusts this factor.
static int32_t rtcDriftScaleMicro = clock_drift::kScaleOne;

static unsigned long lastPeriodicUpdateMs = 0;
static constexpr unsigned long PERIODIC_UPDATE_INTERVAL_MS = 10UL * 60UL * 1000UL;

// ---- NVS helpers ----------------------------------------------------------

// If the last NTP sync is older than this, treat a cold-boot restore as
// unsynced rather than showing a potentially very wrong time.
static constexpr int64_t STALE_THRESHOLD_S = 72 * 3600;  // 72 hours

static constexpr char NVS_NAMESPACE[] = "halclock";
static constexpr char NVS_KEY[] = "epoch";
static constexpr char NVS_SYNC_KEY[] = "lastsync";
// The learned drift scale (millionths) and the temperature at the last NTP sync or sleep (hundredths of a degree), as
// int32. Firmware before the integer clock wrote both as floats under the *_FLOAT_KEY names: read when the integer key
// is missing, never written. Both are four-byte blobs, as the floats were: Preferences' putInt() would link its
// separate int path, about 400 bytes, for two values.
static constexpr char NVS_DRIFT_KEY[] = "driftmicro";
static constexpr char NVS_TEMP_KEY[] = "lasttempcc";
static constexpr char NVS_DRIFT_FLOAT_KEY[] = "driftcoef";
static constexpr char NVS_TEMP_FLOAT_KEY[] = "lasttemp";
// Sleep-entry epoch, written by capture() and CONSUMED (zeroed) by restore().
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

// One NVS value: the int32 under `key`, else the float older firmware stored under `floatKey` times `scale`, else
// `fallback`. A stored float that is not a number (or not one int32 holds) reads as `notANumber`.
static int32_t nvsReadFixed(Preferences& prefs, const char* key, const char* floatKey, const int32_t scale,
                            const int32_t fallback, const int32_t notANumber) {
  if (prefs.isKey(key)) {
    int32_t stored = 0;
    return prefs.getBytes(key, &stored, sizeof(stored)) == sizeof(stored) ? stored : fallback;
  }
  uint32_t bits = 0;
  if (!prefs.isKey(floatKey) || prefs.getBytes(floatKey, &bits, sizeof(bits)) != sizeof(bits)) {
    return fallback;
  }
  int32_t value = 0;
  return fixedFromFloatBits(bits, scale, value) ? value : notANumber;
}

static void nvsWriteDriftScale(const int32_t scaleMicro) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putBytes(NVS_DRIFT_KEY, &scaleMicro, sizeof(scaleMicro));
    prefs.end();
  }
}

static int32_t nvsReadDriftScale() {
  Preferences prefs;
  int32_t result = clock_drift::kScaleOne;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    result = nvsReadFixed(prefs, NVS_DRIFT_KEY, NVS_DRIFT_FLOAT_KEY, clock_drift::kScaleOne, clock_drift::kScaleOne,
                          clock_drift::kScaleOne);
    prefs.end();
  }
  // Guard against out-of-range values from corrupted NVS.
  if (result < clock_drift::kScaleMin || result > clock_drift::kScaleMax) {
    result = clock_drift::kScaleOne;
  }
  return result;
}

static void nvsWriteLastSyncTemp(const int32_t tempCenti) {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putBytes(NVS_TEMP_KEY, &tempCenti, sizeof(tempCenti));
    prefs.end();
  }
}

// clock_drift::kTempUnknown when none is stored: never was, stored as 0 (a failed read), or dropped by a sleep that
// lost the time (saveBeforeSleep()).
static int32_t nvsReadLastSyncTemp() {
  Preferences prefs;
  int32_t result = 0;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    result = nvsReadFixed(prefs, NVS_TEMP_KEY, NVS_TEMP_FLOAT_KEY, 100, 0, clock_drift::kTempUnknown);
    prefs.end();
  }
  return result != 0 ? result : clock_drift::kTempUnknown;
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
static int32_t readExternalTempCenti();

// The SDK RTC driver. Function-local so it is constructed on first use rather than
// during static init, where the I2C bus is not up yet. Only reached when
// rtcUsesSdkDriver().
static freeink::Rtc& externalRtc() {
  static freeink::Rtc rtc;
  return rtc;
}

// Every RTC but the DS3231, which predates the driver and stays inline (the X3's
// device-validated path). By exclusion on purpose: hasHardwareRtc() is true for any type a
// profile declares and takes the LP-timer fallback away, so a type left out here would leave
// that board with no clock at all across a sleep.
static bool rtcUsesSdkDriver() {
  const auto type = HalCapabilities::rtcType();
  return type != BoardConfig::RtcType::None && type != BoardConfig::RtcType::Ds3231;
}

// Hundredths of a degree C, or clock_drift::kTempUnknown.
static int32_t readChipTemperatureCenti() {
  // ESP32 and ESP32-C3 use the internal ADC temperature sensor.
  //
  // Specifically Ds3231, not merely "an external RTC is present": the DS3231
  // carries a temperature register at 0x11 and the PCF8563 family carries no
  // temperature sensor at all, so widening this with the RTC gate would read a
  // nonexistent register and report noise as the device temperature.
  if (HalCapabilities::rtcType() == BoardConfig::RtcType::Ds3231 && initExternalRTC()) {
    return readExternalTempCenti();
  }
  // The IDF sensor reports a float (NaN when the read failed). Taken from its bits: the one conversion where it
  // enters, with no soft-float call.
  const float celsius = temperatureRead();
  uint32_t bits = 0;
  memcpy(&bits, &celsius, sizeof(bits));
  int32_t centi = 0;
  return fixedFromFloatBits(bits, 100, centi) ? centi : clock_drift::kTempUnknown;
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

// Read temperature (Register 0x11), in hundredths of a degree: a signed whole degree and quarters in the top two bits
// of the second byte.
static int32_t readExternalTempCenti() {
  Wire.beginTransmission(ds3231Address());
  Wire.write(0x11);
  if (Wire.endTransmission() != 0) {
    return 0;
  }

  int count = Wire.requestFrom(ds3231Address(), (uint8_t)2);
  if (count < 2) {
    return 0;
  }

  int8_t msb = Wire.read();
  uint8_t lsb = Wire.read();
  return msb * 100 + (lsb >> 6) * 25;
}

// ----

static void setSystemClock(time_t epoch) {
  struct timeval tv = {};
  tv.tv_sec = epoch;
  settimeofday(&tv, nullptr);
}

// The wall clock in microseconds, and setting it so: the LP-timer paths below keep the fraction a whole-second
// setSystemClock() drops (clock_drift, "The wall clock to the microsecond"). `epochUs` is 0 or more.
static int64_t wallClockUs() {
  struct timeval tv = {};
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * clock_drift::kUsPerSecond + tv.tv_usec;
}

static void setSystemClockUs(const int64_t epochUs) {
  struct timeval tv = {};
  tv.tv_sec = static_cast<time_t>(epochUs / clock_drift::kUsPerSecond);
  tv.tv_usec = static_cast<suseconds_t>(epochUs % clock_drift::kUsPerSecond);
  settimeofday(&tv, nullptr);
}

// The snapshot's epoch and LP time, as clock_drift::anchorAt() pairs them.
static void anchorSnapshot(const int64_t epochUs, const uint64_t lpUs) {
  const clock_drift::Anchor anchor = clock_drift::anchorAt(epochUs, lpUs);
  rtcEpoch = static_cast<time_t>(anchor.epochSec);
  rtcLpTimeUs = anchor.lpUs;
}

static uint32_t fnv1a32Append(uint32_t hash, const void* data, size_t len) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    hash ^= bytes[i];
    hash *= 16777619u;
  }
  return hash;
}

static uint32_t computeRtcStateChecksum() {
  uint32_t hash = 2166136261u;
  hash = fnv1a32Append(hash, &rtcClockFlags, sizeof(rtcClockFlags));
  hash = fnv1a32Append(hash, &rtcEpoch, sizeof(rtcEpoch));
  hash = fnv1a32Append(hash, &rtcLpTimeUs, sizeof(rtcLpTimeUs));
  hash = fnv1a32Append(hash, &rtcSlowCal, sizeof(rtcSlowCal));
  hash = fnv1a32Append(hash, &rtcTempCenti, sizeof(rtcTempCenti));
  return hash;
}

static bool rtcStateLooksSane() {
  // Broad sanity window: reject obviously invalid RTC values only.
  static constexpr time_t MIN_EPOCH = 1577836800;  // 2020-01-01 UTC
  static constexpr time_t MAX_EPOCH = 7258118400;  // 2200-01-01 UTC

  if (rtcEpoch < MIN_EPOCH || rtcEpoch > MAX_EPOCH) {
    return false;
  }
  if (rtcLpTimeUs == 0 || rtcSlowCal == 0) {
    return false;
  }
  return clock_drift::temperatureSane(rtcTempCenti);
}

// Also converts, in place, a snapshot from firmware that kept the temperature as a float.
static bool rtcValid() {
  const bool floatTemp = rtcClockMagic == CLOCK_RTC_MAGIC_FLOAT_TEMP;
  if (rtcClockMagic != CLOCK_RTC_MAGIC && !floatTemp) {
    return false;
  }

  // Backward compatibility: older firmware snapshots had no checksum. The checksum covers the temperature's four
  // bytes whatever they hold, so a float snapshot checks before its temperature is converted.
  if (rtcStateChecksum != 0 && rtcStateChecksum != computeRtcStateChecksum()) {
    return false;
  }

  if (floatTemp) {
    uint32_t bits = 0;
    memcpy(&bits, &rtcTempCenti, sizeof(bits));
    int32_t centi = 0;
    // NaN or infinity: the float check rejected those too.
    if (!fixedFromFloatBits(bits, 100, centi)) {
      return false;
    }
    const bool hadChecksum = rtcStateChecksum != 0;
    rtcTempCenti = centi;
    rtcClockMagic = CLOCK_RTC_MAGIC;
    if (hadChecksum) {
      rtcStateChecksum = computeRtcStateChecksum();
    }
  }

  return rtcStateLooksSane();
}

/// Compute temperature-corrected elapsed microseconds from LP timer delta.
/// Uses the trapezoidal rule (average of start + end temperature) as a
/// first-order approximation of the temperature integral over the interval
/// (clock_drift::ratePpb()). False when either temperature is unknown: there is
/// no correction to make, as the float model's NaN had none.
static bool computeCorrectedElapsedUs(uint64_t lpNow, int32_t tempNowCenti, uint64_t& correctedUs) {
  // A plain difference, deliberately not rescaled for a calibration change. esp_clk_rtc_time() is
  // not ticks x current calibration: IDF converts each stretch of ticks with the calibration in
  // force at the time and keeps the running total in RTC memory, and esp_clk_slowclk_cal_set()
  // folds the old stretch in first, so the value stays monotonic across a boot's recalibration.
  //
  // This used to multiply the whole stored total by calNow / rtcSlowCal, re-weighting everything
  // since power-on by one boot's calibration wobble. On a Murphy, one restart 8 s after an NTP sync
  // overshot lpNow by 1071 s: the subtraction wrapped to raw=18446744072638.230s, restore() threw
  // the correction away and the clock stepped back to the capture epoch. Where it did not wrap, the
  // error went into the clock unnoticed, in either direction: that Murphy also ended up 7 min fast.
  //
  // Both callers have already established lpNow > rtcLpTimeUs, so this cannot wrap.
  const uint64_t elapsedUs = lpNow - rtcLpTimeUs;

  // ESP32 RC oscillator has a positive temperature coefficient: it runs faster
  // when hotter, causing the LP timer to over-count. To recover true elapsed
  // time we must REDUCE the raw LP-derived time when the device is warmer
  // than at capture (and INCREASE it when cooler): the rate is positive when
  // it cooled down.
  if (rtcTempCenti == clock_drift::kTempUnknown || tempNowCenti == clock_drift::kTempUnknown) {
    LOG_DBG("CLK", "Drift calc: temperature unknown (start %ld, now %ld), raw=%lluus", static_cast<long>(rtcTempCenti),
            static_cast<long>(tempNowCenti), static_cast<unsigned long long>(elapsedUs));
    return false;
  }
  const int32_t ppb = clock_drift::ratePpb(rtcTempCenti, tempNowCenti, rtcDriftScaleMicro);
  correctedUs = clock_drift::correctedUs(elapsedUs, ppb);

  LOG_DBG("CLK", "Drift calc: startT=%ld nowT=%ld (0.01C) rate=%ldppb raw=%lluus corr=%lluus",
          static_cast<long>(rtcTempCenti), static_cast<long>(tempNowCenti), static_cast<long>(ppb),
          static_cast<unsigned long long>(elapsedUs), static_cast<unsigned long long>(correctedUs));
  return true;
}

/// Capture current time + LP timer into RTC memory, and epoch into NVS.
/// `lpContinuous`: will the LP timer keep running until the next restore()? See the flag.
static void capture(bool lpContinuous) {
  const int64_t nowUs = wallClockUs();
  anchorSnapshot(nowUs, esp_clk_rtc_time());
  rtcSlowCal = esp_clk_slowclk_cal_get();
  rtcTempCenti = readChipTemperatureCenti();
  rtcClockMagic = CLOCK_RTC_MAGIC;
  rtcClockFlags = lpContinuous ? CLOCK_RTC_FLAG_LP_CONTINUOUS : 0;
  rtcStateChecksum = computeRtcStateChecksum();
  nvsWrite(rtcEpoch);
  nvsWriteSleepMark(rtcEpoch);
}

// ---- public API -----------------------------------------------------------

// ---- The loan clock (loanNow()) ----
// The latest plausible time the device has seen, kept in NVS where crosspoint-reader's TrustedTime
// keeps its floor (lib/TrustedTime, PR #3114, Justin Mitchell), so a device that ran it keeps its
// floor here. The same idea in our clock; not a port. Which clocks may move it: clock_authority, "The loan clock".
// Loop task only: the reader's open, the NTP sync, the sleep entry, a hotspot client's time.
static constexpr const char* LOAN_FLOOR_NAMESPACE = "cptime";
static constexpr const char* LOAN_FLOOR_KEY = "floor";
// Set (to the client's epoch) when applyClientTime() sets the clock, cleared by the next NTP sync: until then the
// hardware RTC and every epoch saved at a sleep descend from the client's time, and none of them raises the floor.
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

// A hotspot client has set the clock to `epoch` (past 2020, never 0): nothing that descends from it may raise the floor
// until NTP is back.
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
    outEpochUs = static_cast<int64_t>(epoch) * clock_drift::kUsPerSecond + clock_drift::ntpFractionUs(ntpFraction);
    outSource = udp.remoteIP();
    udp.stop();
    return true;
  }

  udp.stop();
  return false;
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

  time_t preSyncTime = time(nullptr);
  time_t prevSyncTime = nvsReadSyncTime();
  const int32_t prevSyncTempCenti = nvsReadLastSyncTemp();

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
      return false;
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
      if (errorBuf && errorBufSize > 0) {
        snprintf(errorBuf, errorBufSize, "NTP timeout (%s)", statusName);
      }
      LOG_ERR("CLK", "NTP sync timeout after %lu ms (%s, dns=%s)", millis() - syncStartMs, statusName,
              WiFi.dnsIP().toString().c_str());
      // Stop SNTP on the failure path so a later applyClientTime() (which
      // refuses while SNTP is enabled) isn't blocked by a dangling instance.
      esp_sntp_stop();
      noteNtpFailure();
      return false;
    }
  }

  // NTP sync yields authoritative time.
  clockApproximate = false;
  clockStaleRestore = false;
  clockSource = clock_authority::Source::Ntp;
  ntpFailureSeen = false;
  // true, not false: nothing is going to sleep here. What follows a sync is either a reboot --
  // across which the RTC domain and the LP timer keep running, so restore() can and should apply
  // the elapsed correction -- or a deep sleep, which re-captures through saveBeforeSleep() with
  // the real rail state and supersedes this.
  //
  // With false, every silentRestart() after a sync (and there is one after every KOReader sync,
  // web-server exit, font download, OTA and heap recovery) fell through to the uncorrected NVS
  // path and set the clock back to this instant, discarding everything since. Device evidence:
  // never once "Restored from RTC + LP timer" across dozens of boots, always "Restored from NVS
  // ... (no elapsed correction)", with the clock visibly stepping backwards over the reboot
  // (13:06:52 -> 13:05:21). The losses compound per reboot and surfaced as a 45%-slow clock
  // (NTP drift: interval=2689s error=-1217.000s), which in turn drove the drift scale to its 0.1
  // floor -- the drift learner was measuring reboot count, not temperature.
  capture(true);
  // The hardware RTC is written here and in applyClientTime(), where a new time arrives, and
  // nowhere else. capture() used to write it at every sleep as well, but on those boards the system
  // clock came from the chip in the first place, so that only fed its own rounding back into it:
  // restore() floors the chip's reading to a second, time() floors again, and writing the seconds
  // register restarts the chip's sub-second count. It cost about a second per sleep (1.3 s on an
  // X3, 1.4 s on a Murphy; that X3 sat 57 s behind), where a DS3231 left alone loses about a minute
  // a year.
  if (initExternalRTC()) {
    writeExternalRTC(rtcEpoch);
  }
  nvsWriteSyncTime(rtcEpoch);
  loanFloorFromNtp(rtcEpoch);

  const int32_t currentTempCenti = rtcTempCenti;
  if (currentTempCenti != 0) {
    nvsWriteLastSyncTemp(currentTempCenti);
  }

  if (prevSyncTime > 0 && preSyncTime > 0 && rtcEpoch > prevSyncTime) {
    const int64_t interval = static_cast<int64_t>(rtcEpoch - prevSyncTime);
    // error = how far the local clock was off before NTP corrected it.
    // Negative means local clock was behind (NTP jumped us forward).
    // Positive means local clock was ahead (NTP pulled us back).
    const int64_t error = static_cast<int64_t>(preSyncTime - rtcEpoch);
    if (interval >= 60) {
      // Adaptive model calibration:
      // - Observed drift is derived from the difference between local clock
      //   reading just before NTP and the true time reported by NTP, scaled
      //   to a per-day rate over the interval since the previous sync.
      // - The baseline model expects 120 sec/day per °C.
      // - Measure temp delta since last sync (from stored NVS temp).
      // - If large enough, compute an empirical scale to apply to the model
      //   so future drift corrections are better aligned with actual hardware.
      // - The scale is persisted to NVS via saveBeforeSleep().
      rtcDriftScaleMicro =
          clock_drift::learnedScale(rtcDriftScaleMicro, interval, error, prevSyncTempCenti, currentTempCenti);

      LOG_DBG("CLK", "NTP drift: interval=%llds error=%llds scale=%ld/1000000 T=%ld->%ld (0.01C)",
              static_cast<long long>(interval), static_cast<long long>(error), static_cast<long>(rtcDriftScaleMicro),
              static_cast<long>(prevSyncTempCenti), static_cast<long>(currentTempCenti));
    }
  }

  clockApproximate = false;
  LOG_INF("CLK", "NTP synced, epoch %lld", (long long)rtcEpoch);
  return true;
}

bool syncNtp(const char* preferredServer) { return syncNtp(nullptr, 0, preferredServer); }

void saveBeforeSleep(bool keepLpAlive) {
  raiseLoanFloor();
  if (!isSynced()) {
    return;
  }
  capture(keepLpAlive);
  // Persist learned drift scale and last temperature to NVS so they survive
  // cold boot. We only write here (not periodically) to minimise flash wear.
  nvsWriteDriftScale(rtcDriftScaleMicro);
  // Without the LP timer the time asleep is lost, and the next NTP sync finds the clock that far behind: hours that the
  // learner would take for temperature drift, pinning the scale to a limit. No temperature leaves it nothing to learn,
  // and none is stored again before that sync has set the clock right and stored its own.
  if (!keepLpAlive) {
    nvsWriteLastSyncTemp(clock_drift::kTempUnknown);
  } else if (nvsReadLastSyncTemp() != clock_drift::kTempUnknown) {
    nvsWriteLastSyncTemp(rtcTempCenti);
  }
  LOG_DBG("CLK", "Saved epoch %lld before sleep (driftScale=%ld/1000000)", (long long)rtcEpoch,
          static_cast<long>(rtcDriftScaleMicro));
}

void restore() {
  applyStoredTimezone();

  // Claim any pending sleep marker up front, exactly once per boot. Only the
  // branches below whose wall clock came from a source that ran THROUGH the
  // sleep can turn it into a duration; the rest just consume it so a later boot
  // cannot report a stale one.
  const time_t sleepEntryEpoch = nvsTakeSleepMark();

  // PRIORITY 1: DS3231 (Hardware-RTC)
  if (initExternalRTC()) {
    time_t rtcTime = readExternalRTC();
    if (rtcTime > 1577836800) {  // Check if time is after 2020 (plausible timestamp)
      // The DS3231 ran through the sleep, so the difference against the marker
      // capture() persisted on the way in is the sleep duration. The marker is
      // zero on any boot that did not follow a sleep (a reflash, a reset), which
      // is what keeps this from reporting time-since-last-sleep instead.
      const int64_t slept = static_cast<int64_t>(rtcTime - sleepEntryEpoch);
      if (sleepEntryEpoch > 0 && slept > 0 && slept < MAX_PLAUSIBLE_SLEEP_S) {
        lastSleepSec = static_cast<uint32_t>(slept);
      }
      setSystemClock(rtcTime);
      rtcEpoch = rtcTime;
      clockApproximate = false;
      clockSource = clock_authority::Source::HardwareRtc;
      LOG_INF("CLK", "Got time from hardware RTC. Last deep sleep %us", lastSleepSec);
      return;
    }
  }

  rtcDriftScaleMicro = nvsReadDriftScale();
  const bool lpValid = (rtcClockFlags & CLOCK_RTC_FLAG_LP_CONTINUOUS) != 0;
  if (rtcValid() && lpValid) {
    // RTC memory survived — we woke from deep sleep.
    //
    // We restore the wall clock by computing elapsed real time from the
    // LP timer delta and applying both frequency calibration and temperature
    // drift correction.
    //
    // Steps:
    // 1) Read current LP timer and slow-clock calibration.
    // 2) Compute raw elapsed LP ticks, on the same calibration basis used
    //    when capture() was called.
    // 3) Keep it in microseconds.
    // 4) Apply temperature drift correction based on measured RTC memory
    //    capture temperature and current chip temp.
    // 5) Set system time to rtcEpoch + corrected elapsed microseconds: the
    //    snapshot's epoch is the second that began at its LP time
    //    (anchorSnapshot()), so nothing is floored on the way.
    //
    // This is an approximation: we use the average of start/end measured
    // temperature as a simple integral proxy. More advanced models could
    // sample temperature continuously, but this is a good tradeoff for low
    // cost and better accuracy vs no temperature compensation.
    uint64_t lpNow = esp_clk_rtc_time();
    int64_t estimatedUs = static_cast<int64_t>(rtcEpoch) * clock_drift::kUsPerSecond;
    if (lpNow > rtcLpTimeUs) {
      const int32_t tempNowCenti = readChipTemperatureCenti();
      uint64_t correctedUs = 0;
      // Reject obviously bad values from a corrupted RTC snapshot.
      // 157680000 s = 5 years.
      constexpr uint64_t MAX_CORRECTED_US = 157680000ULL * 1000000ULL;
      if (computeCorrectedElapsedUs(lpNow, tempNowCenti, correctedUs) && correctedUs <= MAX_CORRECTED_US) {
        estimatedUs += static_cast<int64_t>(correctedUs);
        // The LP timer ran through the sleep, so this correction IS its duration.
        if (correctedUs < static_cast<uint64_t>(MAX_PLAUSIBLE_SLEEP_S) * 1000000ULL) {
          lastSleepSec = static_cast<uint32_t>(correctedUs / 1000000);
        }
      } else {
        LOG_ERR("CLK", "Discarding implausible LP elapsed time: %lluus (temperature %ld/100 C)",
                static_cast<unsigned long long>(correctedUs), static_cast<long>(tempNowCenti));
      }
    } else if (lpNow < rtcLpTimeUs) {
      LOG_ERR("CLK", "LP timer regressed (now=%llu < saved=%llu), using baseline epoch",
              static_cast<unsigned long long>(lpNow), static_cast<unsigned long long>(rtcLpTimeUs));
    }

    // The estimate is the wall clock at lpNow; the temperature read since took a few milliseconds of its own.
    setSystemClockUs(estimatedUs + static_cast<int64_t>(esp_clk_rtc_time() - lpNow));
    // Re-baseline LP timer and temperature for next interval.
    anchorSnapshot(estimatedUs, lpNow);
    rtcSlowCal = esp_clk_slowclk_cal_get();
    rtcTempCenti = readChipTemperatureCenti();
    rtcStateChecksum = computeRtcStateChecksum();
    clockApproximate = true;
    clockSource = clock_authority::Source::SleepEstimate;
    LOG_INF("CLK", "Restored from RTC + LP timer, epoch %lld", static_cast<long long>(rtcEpoch));
    return;
  }

  // Cold boot — try NVS.  No elapsed correction possible.
  time_t epoch = nvsRead();
  if (epoch > 0) {
    time_t lastSync = nvsReadSyncTime();
    const bool stale = (lastSync > 0 && (epoch - lastSync) > STALE_THRESHOLD_S);
    if (stale) {
      // Previously this returned, leaving the clock at 1970. That protected the DISPLAY from
      // showing a badly drifted time, which is right -- but it threw the value away for everyone
      // else, and on these RTC-less boards the machine uses care more than the UI does. A stale
      // epoch is still a sound lower bound: it cannot make a certificate's notBefore look
      // unreached (which 1970 does, and which stops the whole TLS trust store from loading), and
      // it keeps cache TTLs and session timestamps in the right century.
      //
      // So set the clock and drop only the authority: clockStaleRestore suppresses the time of
      // day in the UI until an NTP sync replaces it.
      clockStaleRestore = true;
      LOG_ERR("CLK",
              "NVS epoch %lld is stale (last NTP sync %lld, %lld h ago); using it as a lower bound, "
              "not for display",
              (long long)epoch, (long long)lastSync, (long long)((epoch - lastSync) / 3600));
    }
    setSystemClock(epoch);
    rtcEpoch = epoch;
    rtcLpTimeUs = esp_clk_rtc_time();
    rtcSlowCal = esp_clk_slowclk_cal_get();
    rtcTempCenti = nvsReadLastSyncTemp();
    if (rtcTempCenti == clock_drift::kTempUnknown) {
      rtcTempCenti = readChipTemperatureCenti();
    }
    rtcClockMagic = CLOCK_RTC_MAGIC;
    rtcClockFlags = 0;
    rtcStateChecksum = computeRtcStateChecksum();
    clockApproximate = true;
    clockSource = stale ? clock_authority::Source::NvsStaleRestore : clock_authority::Source::NvsRestore;
    LOG_INF("CLK", "Restored from NVS, epoch %lld (no elapsed correction)", (long long)epoch);
  }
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

  if (!isSynced()) {
    return;
  }
  unsigned long nowMs = millis();
  if (nowMs - lastPeriodicUpdateMs < PERIODIC_UPDATE_INTERVAL_MS) {
    return;
  }
  lastPeriodicUpdateMs = nowMs;

  // Compute temperature-corrected elapsed time since last baseline and apply
  // only the drift delta (correction - raw) to the system clock. The kernel
  // clock already advanced by the raw amount, so we must not re-add it.
  uint64_t lpNow = esp_clk_rtc_time();
  if (lpNow <= rtcLpTimeUs) {
    return;
  }
  // The wall clock at lpNow, read with it: the snapshot pairs the two.
  int64_t wallAtLpUs = wallClockUs();

  const int32_t tempNowCenti = readChipTemperatureCenti();
  uint64_t correctedUs = 0;
  const bool corrected = computeCorrectedElapsedUs(lpNow, tempNowCenti, correctedUs);

  // Raw elapsed time (what the kernel clock already counted).
  const uint64_t rawElapsedUs = lpNow - rtcLpTimeUs;

  if (corrected) {
    // The drift delta is the difference between what really elapsed
    // (temperature-corrected) and what the kernel counted (raw). Both are under
    // clock_drift::kMaxElapsedUs, so the difference fits.
    const int64_t driftDeltaUs = static_cast<int64_t>(correctedUs) - static_cast<int64_t>(rawElapsedUs);

    // All of it, to the microsecond: the baseline moves on below, so what is not applied now is lost. The clock used
    // to be set in whole seconds, from the truncated seconds of the delta: one under a second applied nothing, and the
    // set stepped the clock back by its fraction (half a second on average) and still dropped the drift.
    if (driftDeltaUs != 0) {
      // Onto the clock as it reads now: the temperature read since lpNow took milliseconds.
      setSystemClockUs(wallClockUs() + driftDeltaUs);
      wallAtLpUs += driftDeltaUs;
      if (driftDeltaUs > 50000 || driftDeltaUs < -50000) {
        LOG_DBG("CLK", "Periodic drift nudge: raw=%lluus corr=%lluus delta=%lldus scale=%ld/1000000",
                static_cast<unsigned long long>(rawElapsedUs), static_cast<unsigned long long>(correctedUs),
                static_cast<long long>(driftDeltaUs), static_cast<long>(rtcDriftScaleMicro));
      }
    }
  }

  // Re-baseline the snapshot for the next interval: the LP timer, its calibration and the temperature, and the wall
  // clock they belong to. The epoch moves with them even when there is no nudge, or a restore() from this snapshot
  // would add the time since now to the epoch of the previous baseline.
  anchorSnapshot(wallAtLpUs, lpNow);
  rtcSlowCal = esp_clk_slowclk_cal_get();
  rtcTempCenti = tempNowCenti;

  // Sealed as capture() seals it. A silent restart restores from this snapshot, and rtcValid() refuses one whose fields
  // changed after their checksum: every restart more than one interval after a sync took the uncorrected NVS path and
  // stepped the clock back to the last capture.
  rtcStateChecksum = computeRtcStateChecksum();
}

int64_t loanNow() {
  raiseLoanFloor();
  return clock_authority::loanTime(loanFloor, static_cast<int64_t>(time(nullptr)));
}

bool isSynced() {
  // Deliberately false for a stale restore even though the clock IS set. Every caller of this is
  // asking "may I present or record this as the time?", and a lower bound is not that. Keeping
  // the answer no preserves the previous behaviour exactly at all of them -- status bars, reading
  // stats timestamps, updatePeriodic()'s drift nudge -- while time() itself now returns something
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

void formatTime(char* buf, size_t bufSize, bool use24h) {
  if (!isSynced()) {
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
  clockApproximate = false;
  clockSource = clock_authority::Source::Client;
  rtcEpoch = timestamp;
  LOG_INF("CLK", "Applied client time: %lld", (long long)timestamp);
  // Any machine on the hotspot sends this, with whatever year its own clock has: it reaches the RTC and the NVS epoch
  // below, but never the loan floor.
  loanFloorAfterClientTime(timestamp);

  // Persist to RTC if available (X3 only)
  if (initExternalRTC()) {
    writeExternalRTC(timestamp);
    LOG_DBG("CLK", "Persisted client time to the hardware RTC");
  }

  // Also persist to NVS
  nvsWrite(timestamp);
  nvsWriteSyncTime(timestamp);

  return true;
}

}  // namespace HalClock
