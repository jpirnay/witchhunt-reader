#pragma once

#include <Arduino.h>
#include <BatteryMonitor.h>
#include <InputManager.h>
#include <Logging.h>
#include <Wire.h>
#include <freertos/semphr.h>

#include <atomic>
#include <cassert>

#include "HalGPIO.h"

class HalPowerManager;
extern HalPowerManager powerManager;  // Singleton

class HalPowerManager {
  int normalFreq = 0;  // MHz
  bool isLowPower = false;
  int currentLowFreq_ = 0;  // MHz currently set by setPowerSaving(true); 0 when not in idle low-power mode

  // I2C fuel gauge configuration for X3 battery monitoring
  bool _batteryUseI2C = false;                   // True if using I2C fuel gauge (X3), false for ADC (X4)
  mutable int _batteryCachedPercent = 0;         // Last read battery percentage — X3: 0-100, X4: 0-1000 (scaled)
  mutable bool _batterySeeded = false;           // True once the smoothing filter has a first real sample (X4)
  mutable unsigned long _batteryLastPollMs = 0;  // Timestamp of last battery read in milliseconds
  mutable bool _chargerInputPower = false;       // The charger IC's last answer (chargerReportsInputPower boards)
  mutable unsigned long _chargerLastPollMs = 0;  // When it was asked; 0 = never
  bool _chargerInputReported = false;            // The answer wasChargerInputChanged() last reported
  // The charger IC's answer, asked at most once per BATTERY_POLL_MS. False on a board without one.
  bool chargerInputPower() const;
  void cutBatteryAtCharger(HalGPIO& gpio) const;
  bool _gaugeCapacityPending = true;        // serviceGaugeCapacityLoad() has steps left
  unsigned long _gaugeCapacityStartMs = 0;  // first serviceGaugeCapacityLoad() call; 0 = not yet
  uint8_t _chargerTriesLeft = 0;            // serviceChargerSetup(): 0 = nothing owed, or given up
  unsigned long _chargerTriedMs = 0;        // when the charger was last asked

  enum LockMode { None, NormalSpeed };
  std::atomic<LockMode> currentLockMode{None};
  // A Bluetooth LE radio is up (setRadioActive()). Read relaxed, as the Lock is: a change seen one slice late costs
  // one slice.
  std::atomic<bool> radioActive_{false};
  SemaphoreHandle_t modeMutex = nullptr;  // Protect Lock acquire/release ordering
  // Task that holds the current NormalSpeed lock (nullptr when none). Guarded by
  // modeMutex. Needed by enterWaveformWait(): the render task holds a Lock for
  // the whole render() pass, and the waveform wait happens inside it — the
  // downclock is safe when the lock holder IS the waiting task (its code only
  // resumes after exitWaveformWait() restores the clock), but not when another
  // task holds the lock and keeps running.
  TaskHandle_t lockOwnerTask_ = nullptr;
  // Locks nest. They used to be a single slot: a second concurrent Lock logged an error and was
  // handed back holding NOTHING, and the first one's release then cleared the flag while the
  // second holder was still running. Two real holders overlap constantly — the render task takes
  // one per render, the loop task takes one per build slice — so the effect was that a build
  // slice ran unprotected, and enterWaveformWait() saw no foreign lock and downclocked the chip
  // underneath it. Counted instead: the flag is set while any lock is held and cleared by the
  // last release.
  uint8_t lockCount_ = 0;
  // True while the CPU clock is dropped for an e-ink waveform wait (see
  // enterWaveformWait / exitWaveformWait). Guarded by modeMutex.
  bool waveformLowPower_ = false;
  // Full clock again although a refresh's wait goes on (a Lock taken by another task).
  void liftWaveformDrop();
  // Every change of the clock goes through here, for clockStats().
  bool changeClock(int mhz);

 public:
  // How long the clock was at the low one since boot. Reading the clock itself says little: whoever asks (a serial
  // command, a render) runs at full speed. Counts, not decisions: read and written without a lock.
  struct ClockStats {
    int normalMhz = 0;
    int lowMhz = 0;
    uint32_t drops = 0;  // changes to the low clock
    uint32_t lifts = 0;  // refresh waits cut short by a Lock on another task (liftWaveformDrop)
    uint32_t lowMs = 0;  // time at the low clock, light sleep within it included
  };

  // Idle light-sleep instrumentation, all written from the loop task only. Plain
  // members rather than RTC memory: light sleep retains RAM, so they survive every
  // slice, and a deep sleep ends the session they describe anyway. `awakeMs` is
  // wall time between consecutive lightSleep() calls, so sleptMs/(sleptMs+awakeMs)
  // is the idle duty cycle — the closest proxy for average current without a meter.
  struct LightSleepStats {
    uint32_t attempts = 0;       // calls to lightSleep()
    uint32_t slept = 0;          // calls that actually halted the chip
    uint32_t sleptMs = 0;        // total time halted
    uint32_t awakeMs = 0;        // total time between slices
    uint32_t wakeTimer = 0;      // woke on the slice timer (the normal case)
    uint32_t wakeGpio = 0;       // woke early on a key or a touch
    uint32_t rejLock = 0;        // declined: a render Lock was held
    uint32_t rejWifi = 0;        // declined: WiFi up
    uint32_t rejUsb = 0;         // declined: host attached
    uint32_t rejFrontlight = 0;  // declined: a PWM frontlight is lit and would flicker, or touch cannot wake the chip
    uint32_t rejTouch = 0;       // declined: a touch report is waiting, or a finger is on the panel
    uint32_t rejDebounce = 0;    // declined: button change mid-debounce
    uint32_t rejRadio = 0;       // declined: a Bluetooth LE radio is up (setRadioActive)
    uint32_t rejIdf = 0;         // esp_light_sleep_start() returned non-OK
    // declined: a display refresh was started and not yet finished (HalDisplay::isRefreshPending)
    uint32_t rejRefresh = 0;
    uint32_t rejBus = 0;    // declined: an SD or panel transfer held the SPI bus
    uint32_t rejPanel = 0;  // declined: the panel still needs the chip between refreshes (HalDisplay::panelNeedsChip)
  };

  // The last steps of startDeepSleep(), reported to an optional observer. That
  // function does not return, so the only way anything downstream can learn how far it
  // got is to be told on the way past.
  enum class SleepStep : uint8_t {
    RailsConfigured,  // GPIO13 / rail teardown done, wake pin pulled up
    AwaitingRelease,  // about to block on the power-button release
    ReleaseDone,      // release seen, or the wait gave up (see `timedOut`)
    WakeArmed,        // wake source armed; esp_deep_sleep_start() is the next statement
  };
  // Plain function pointer, not std::function: the latter costs ~2-4 KB of binary per
  // signature and heap-allocates its closure, and this is called on the sleep path where
  // the heap may already be why we are sleeping. Owned by the app layer so the HAL takes
  // no dependency on the diagnostics module.
  //
  // `storageLive` says whether the SD rail is still powered at this point in the teardown,
  // which only the HAL knows: the battery-latch branch leaves the card alone, while the
  // rail-teardown branch has already cut it via powerDownRailsForSleep(). An observer that
  // wants to persist something from inside the sleep path has to be told, or it writes
  // into a card that is no longer there.
  using SleepStepHook = void (*)(SleepStep step, unsigned long waitedMs, bool timedOut, bool storageLive);
  void setSleepStepHook(SleepStepHook hook) { sleepStepHook_ = hook; }

 private:
  LightSleepStats lightSleepStats_;
  ClockStats clockStats_;
  uint32_t lowSinceMs_ = 0;
  bool clockIsLow_ = false;
  SleepStepHook sleepStepHook_ = nullptr;
  unsigned long lastSliceEndMs_ = 0;
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
  unsigned long usbIgnoredFromMs_ = 0;
  uint32_t usbIgnoredForMs_ = 0;  // 0: USB keeps the chip awake, as always outside the bench
  uint32_t sliceForTestMs_ = 0;
#endif

 public:
  // Two-stage idle backoff. Renders re-raise the clock via Lock regardless, so the
  // full-speed window only needs to cover rapid consecutive input (avoids clock
  // thrash); polling stays at 100 Hz until light sleep takes over the cadence.
  static constexpr unsigned long IDLE_DOWNCLOCK_MS = 500;     // full speed -> the low clock (IdleClock::lowMhz)
  static constexpr unsigned long IDLE_LIGHT_SLEEP_MS = 1000;  // 100 Hz polling -> light sleep

  static constexpr unsigned long BATTERY_POLL_MS = 1500;  // ms
  static constexpr uint8_t CHARGER_TRIES = 5;             // serviceChargerSetup(), after the one at boot
  static constexpr unsigned long CHARGER_FIRST_WAIT_MS = 10000;
  static constexpr unsigned long LIGHT_SLEEP_SLICE_MS = 50;  // ms: how late a key that only a poll sees may be seen
  // Where every input wakes the chip by itself (HalGPIO::everyInputWakesChip()), the slice only paces what the loop
  // does on time: the clock's minute, the sleep timeout, the automatic page turn, and seeing a host plugged in
  // meanwhile (the X4 Pro saw one within two slices, 6 of 6, 2026-12-16). Keep it well under 1 s: on the SDMMC boards
  // a slice can halt a card read, and the IDF driver's shortest timeout for one is 1 s (lightSleep(), at the SPI bus
  // lock).
  static constexpr unsigned long LIGHT_SLEEP_LONG_SLICE_MS = 250;  // ms

  void begin();

  // Control CPU frequency for power saving
  void setPowerSaving(bool enabled);

  // The wait clock leaves the bus clock alone (IdleClock::keepsBusClock), so USB, touch and a Bluetooth LE radio go on
  // as at full speed: the loop may stay at it for as long as light sleep declines. Always true on PSRAM boards (80 MHz)
  // and on non-PSRAM boards while a Bluetooth LE radio is active (80 MHz instead of 10 MHz).
  bool waitsOnBusClock() const;

  ClockStats clockStats() const;

  // Force the CPU back to its normal frequency, whichever downclock lowered it: the idle governor's,
  // or a refresh's waveform wait (enterWaveformWait()) still running on the render task. Two kinds of
  // caller need that guarantee: bringing the radio up, and a serial command, whose reply the USB
  // link can drop unseen at 10 MHz (SerialTestApi::handleLine()).
  //
  // Before the radio: CALL THIS IMMEDIATELY BEFORE WiFi.mode()/WiFi.begin()/softAP(). WiFi does
  // not work below 80 MHz on this SoC — the same fact enterWaveformWait() relies on when it
  // refuses to downclock while WiFi is up — and the C3s' low clock is 10 MHz. Bringing the radio up
  // from there wedges PHY init.
  //
  // setPowerSaving(false) is NOT a substitute. It only acts when its own isLowPower flag is
  // set, and it forces enabled=false only once WiFi.getMode() is already non-null — i.e. it
  // protects a radio that is already up, and nothing raised the clock on the way in. It is also
  // blind to a clock dropped by enterWaveformWait(), which tracks its own waveformLowPower_
  // flag; that combination leaves the CPU at 10 MHz with isLowPower false, so every later
  // setPowerSaving(false) is a silent no-op. This clears both flags and restores the frequency
  // unconditionally.
  void ensureFullSpeed();

  // A Bluetooth LE radio is up (src/BleRadio.cpp, the one caller): while it is, lightSleep() declines, and the clock is
  // lowered to 80 MHz (IdleClock::BUS_CLOCK_FLOOR_MHZ) on every board — keeping the 80 MHz APB clock the controller
  // needs while still stepping down from 160 MHz on C3 and 240 MHz on S3. Light sleep without a configured low-power
  // clock stops the controller.
  // Set it true before begin(), after ensureFullSpeed(), and false only once the radio's end() finished.
  void setRadioActive(bool active) { radioActive_.store(active, std::memory_order_relaxed); }
  bool radioActive() const { return radioActive_.load(std::memory_order_relaxed); }

  // Waveform-wait power hooks, installed on the display driver by HalDisplay:
  // drop the CPU clock while the render task sleeps on the e-ink BUSY-ISR
  // semaphore (nothing can run during the waveform — background work gates on
  // isRefreshPending()/the render lock), restore it before the post-waveform
  // SPI work. enterWaveformWait() is a no-op when WiFi is active, a
  // NormalSpeed lock is held by ANOTHER task, or the CPU is already in idle
  // low-power mode. The render task's own per-render Lock does not block it:
  // that holder is the waiting task itself and only resumes after the clock
  // is restored. Runs on the render task; tolerant of the loop task's
  // concurrent setPowerSaving() calls (same relaxed model as setPowerSaving).
  void enterWaveformWait();
  void exitWaveformWait();

  // Light-sleep the CPU for one slice (timer wake; buttons are polled on wake), LIGHT_SLEEP_SLICE_MS, or
  // LIGHT_SLEEP_LONG_SLICE_MS where no input needs the poll. Returns false WITHOUT
  // sleeping when unsafe: a performance Lock is held (render in flight), WiFi or a
  // Bluetooth LE radio is active, USB is connected (light sleep kills the CDC link), a PWM frontlight would
  // flicker or its board's touch could not wake the chip (LightSleepGate::frontLightAllows()), a touch is under
  // way, or a button change is mid-debounce. The caller must fall back to delay() in that case. Call from
  // the main loop only — light sleep halts the whole chip, including the button
  // sampler task.
  bool lightSleep(HalGPIO& gpio);

#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
  // CMD:LSLEEP (bench only): for `ms` from now a USB host does not keep the chip awake, so a board on its cable
  // shows what it does on battery. The device answers the host in no slice.
  void ignoreUsbForLightSleep(uint32_t ms);
  bool ignoringUsbForLightSleep() const;
  void setLightSleepSlice(uint32_t ms) { sliceForTestMs_ = ms; }  // 0: the board's own
#endif

  // Idle light-sleep counters since boot, for the System Information screen. That
  // screen is the only practical way to read them: the CDC guard means light sleep
  // is off for as long as a serial monitor is attached, so a serial log of these
  // would only ever print zeroes.
  const LightSleepStats& lightSleepStats() const { return lightSleepStats_; }

  // Setup wake up GPIO and enter deep sleep.
  // When keepClockAlive is true, GPIO13 stays HIGH so the LP timer keeps
  // running during sleep (~3-4 mA extra).  This allows HalClock to compute
  // elapsed sleep time and restore the wall clock accurately on wake.
  // cutBattery: Power Off. Where a charger IC can take the battery away it does, and this ends there; otherwise, and
  // with power coming in, the sleep goes on as any other.
  void startDeepSleep(HalGPIO& gpio, bool keepClockAlive = false, bool cutBattery = false) const;
  // Whether a Power Off now would end in the board without power: not while a cable feeds it, and not with a charger
  // that has no switch for it.
  bool powerOffCutsBatteryNow() const;

  // Second thing in setup(), after HalClock::noteWake(): a boot made by the software clock's timer (startDeepSleep()
  // arms it) takes the clock up and goes straight back to sleep, with the screen as it is. Returns on every other boot.
  static void sleepOnAfterClockTimer();

  // Get battery percentage (range 0-100)
  uint16_t getBatteryPercentage() const;

  // The battery as the board reads it now, for the low battery watch: with what it could not read said so, where
  // getBatteryPercentage() answers with the last value it had. A few I2C transfers on a board with a gauge, so not on
  // every pass of the loop. Loop task.
  struct BatteryReading {
    bool percentKnown = false;
    uint16_t percent = 0;
    uint16_t millivolts = 0;  // 0: not known
    bool charging = false;    // or power comes in without charging it
  };
  BatteryReading readBattery() const;

  // Power is coming in: what the charging bolt and "Charging" show. A USB host link or cable always counts, as the
  // loop last sampled it (HalGPIO::isUsbConnectedCached()): the status bar asks on every draw, from the render task,
  // and on the X3 a fresh isUsbConnected() is a fuel-gauge I2C read. The sample is the same verdict whose change
  // (wasUsbStateChanged()) triggers the battery icon's redraw, so the icon shows the edge it was redrawn for. A wall
  // charger enumerates nothing, so a board whose charger IC reports its input
  // (HalCapabilities::chargerReportsInputPower()) asks the charger too, at most once per BATTERY_POLL_MS under the
  // I2C lock. isUsbConnected() keeps its own meaning, a fresh reading of link or cable, for the serial-log and wake
  // decisions that hang on it.
  bool isExternalPowerPresent() const;

  // Loop task: true once each time the charger IC's answer changes, so the battery icon redraws when a wall charger
  // is plugged in or out, as HalGPIO::wasUsbStateChanged() does it for a USB host. Asks only the charger (never
  // isUsbConnected(), an I2C read per call on the X3); false on a board without one.
  bool wasChargerInputChanged();

  // Loads the board profile's cell capacity into a BQ27220 that has lost it (X3:
  // 650 mAh against TI's 3000 mAh power-on default). One short step per call over
  // ~8 s; call once per loop pass from the loop task. A no-op after the first call
  // on every board whose profile sets no design capacity.
  void serviceGaugeCapacityLoad();

  // Asks again for a charger setup that begin() could not finish because the charger did not answer (BOOX Picco: one
  // with an AW32001 does not charge until then). A few times, further and further apart, then not until the next boot.
  // Call once per loop pass from the loop task; nothing to do on every other board.
  void serviceChargerSetup();

  // The BQ27220's remaining, full-charge and design capacity in mAh. The percentage is remaining over full charge;
  // design shows whether serviceGaugeCapacityLoad() has taken. false, with `out` unchanged, on a board without a
  // BQ27220 or when a read fails.
  using GaugeCapacity = BatteryMonitor::GaugeCapacity;
  bool readGaugeCapacity(GaugeCapacity& out) const;

  // RAII helper class to manage power saving locks
  // Usage: create an instance of Lock in a scope to disable power saving, for example when running a task that needs
  // full performance. When the Lock instance is destroyed (goes out of scope), power saving will be re-enabled.
  class Lock {
    friend class HalPowerManager;
    bool valid = false;

   public:
    explicit Lock();
    ~Lock();

    // Non-copyable and non-movable
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    Lock(Lock&&) = delete;
    Lock& operator=(Lock&&) = delete;
  };
};
