#include "HalPowerManager.h"

#include <AudioManager.h>
#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <HalCapabilities.h>
#include <HalDisplay.h>
#include <Logging.h>
#include <PowerManager.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
#include <esp_ipc.h>
#endif

#include <cassert>

#include "HalClock.h"
#include "HalFrontlight.h"
#include "HalGPIO.h"
#include "HalI2cBus.h"
#include "HalSpiBus.h"
#include "IdleClock.h"
#include "LightSleepGate.h"

HalPowerManager powerManager;  // Singleton instance

// The C3 flash SPIWP pad, unused in these boards' DIO flash mode and rewired as a
// power control on the Xteink C3 units (see lightSleep()).
static constexpr gpio_num_t GPIO_BATTERY_LATCH = GPIO_NUM_13;

// The clock a waiting device runs at. It may not go below IdleClock::BUS_CLOCK_FLOOR_MHZ on a PSRAM board: the
// framebuffers and every allocation over 4 KB live in PSRAM there (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096), its clock
// and the flash's follow the bus clock down, and changing them under an access can corrupt it. On the T5S3, 10 MHz
// ended in a TG1WDT_SYS_RST right after "Going to low-power mode", on four boots in a row and then now and then
// (0a0851eb).
#if defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM
static constexpr bool HAS_PSRAM = true;
#else
static constexpr bool HAS_PSRAM = false;
#endif
static constexpr int LOW_POWER_FREQ = IdleClock::lowMhz(HAS_PSRAM);

// The clock a wait may drop to now, or 0 when the CPU must stay at full speed. Read without a lock, as the Wi-Fi mode
// always was here.
static int waitTargetMhz() {
  const auto ctrl = BoardConfig::ACTIVE.displayController;
  const bool hostRunsWaveform = ctrl == BoardConfig::DisplayController::LgfxEpd ||
                                ctrl == BoardConfig::DisplayController::Squid ||
                                ctrl == BoardConfig::DisplayController::Epdiy;
  return IdleClock::waitMhz(
      HAS_PSRAM, hostRunsWaveform,
      {WiFi.getMode() != WIFI_MODE_NULL, powerManager.radioActive(), hostRunsWaveform && display.isRefreshPending()});
}

bool HalPowerManager::waitsOnBusClock() const {
  return IdleClock::keepsBusClock(radioActive() ? IdleClock::BUS_CLOCK_FLOOR_MHZ : LOW_POWER_FREQ);
}

#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
namespace {
// On a dual-core build only core 0 winds pended ticks down: IDF's xTaskResumeAll() skips the unwind on
// core 1 ("Core 0 is solely responsible for managing tick count", FreeRTOS-Kernel/tasks.c). The loop
// task runs on core 1, so xTaskCatchUpTicks() there only queues the slept ticks, and they pile up until
// a task on core 0 next resumes the scheduler. A flash operation does that: spi_flash_op_block_func()
// parks core 0 and ends in xTaskResumeAll() there, which then winds every tick slept since, one
// xTaskIncrementTick() at a time inside the kernel's critical section. After a long idle that is
// millions of ticks with interrupts off on core 0. Both Murphy restarts (2026-11-16 and 11-17) were an
// interrupt watchdog on CPU0 with CPU1 in esp_partition_read(), on the first flash read (System
// Information, Boot Diagnostics) after light-sleeping on Home.
void catchUpTicksOnCore0(void* ticks) { xTaskCatchUpTicks(*static_cast<const TickType_t*>(ticks)); }
}  // namespace
#endif

void HalPowerManager::begin() {
  if (HalCapabilities::hasI2cFuelGauge()) {
    // Boards with an I2C fuel gauge read charge over the bus rather than from an
    // ADC divider (X3 has a BQ27220 at 0x55, X4 Pro a CW2017 at 0x63, T5S3 a
    // BQ27220 at 0x55; X4 has none and uses its ADC pin).
    //
    // We do NOT start the bus here. That is HalI2cBus::ensureBusStarted()'s job:
    // the gauge is one peripheral on a shared bus, not its owner, and on a touch
    // board the SDK's InputManager has already started it. main.cpp calls the
    // owner after gpio.begin() so the touch driver gets first claim.
    //
    // The gauge PROTOCOL is no longer ours: getBatteryPercentage() dispatches
    // through BatteryMonitor on ACTIVE.batteryGauge.gaugeType, so a BQ27220
    // (X3, T5S3) and a CW2017 (X4 Pro) each get their own register map. This
    // used to be a hardcoded BQ27220 read, which is the same trap as
    // DS3231-vs-BM8563 in HalClock and failed on the X4 Pro for the same reason.
    _batteryUseI2C = true;
  } else if (HalCapabilities::hasAdcBattery()) {
    pinMode(BoardConfig::ACTIVE.batteryAdc, INPUT);
  }
  // A charger IC the firmware must set up, as the stock firmware does at boot: the BOOX Picco's SGM41562 (4.35 V charge
  // voltage for its cell, and the stock limits). The SDK returns false without a transfer on a board with no such
  // charger. Based on crosspoint-reader PR #3947 (Justin Mitchell).
  {
    const HalI2cBus::Lock i2cLock;
    if (BatteryMonitor::configureCharger()) {
      LOG_INF("PWR", "Charger configured");
    } else if (BatteryMonitor::chargerSetupOwed()) {
      LOG_ERR("PWR", "Charger did not answer: its setup is tried again later");
      _chargerTriesLeft = CHARGER_TRIES;
      _chargerTriedMs = millis();
    }
  }
  // An audio codec on a rail that stays up: the Murphy M3's ES8388 shares the one that keeps touch powered
  // (PowerConfig latch0, GPIO43). The firmware plays no sound, so the codec is powered down once here instead of
  // idling as it powered up. Touch has started the bus it sits on (gpio.begin()).
  if (BoardConfig::ACTIVE.audio.output == BoardConfig::AudioOutput::I2sEs8388) {
    const HalI2cBus::Lock i2cLock;
    if (freeink::AudioManager::parkCodec()) {
      LOG_INF("PWR", "Audio codec powered down");
    } else {
      LOG_ERR("PWR", "Audio codec did not take its power-down");
    }
  }
  normalFreq = getCpuFrequencyMhz();
  modeMutex = xSemaphoreCreateMutex();
  assert(modeMutex != nullptr);
}

bool HalPowerManager::changeClock(const int mhz) {
  if (!setCpuFrequencyMhz(mhz)) return false;
  const bool low = mhz < normalFreq;
  if (low && !clockIsLow_) {
    lowSinceMs_ = millis();
    ++clockStats_.drops;
  } else if (!low && clockIsLow_) {
    clockStats_.lowMs += millis() - lowSinceMs_;
  }
  clockIsLow_ = low;
  return true;
}

HalPowerManager::ClockStats HalPowerManager::clockStats() const {
  ClockStats stats = clockStats_;
  stats.normalMhz = normalFreq;
  stats.lowMhz = currentLowFreq_ > 0 ? currentLowFreq_ : LOW_POWER_FREQ;
  if (clockIsLow_) stats.lowMs += millis() - lowSinceMs_;
  return stats;
}

void HalPowerManager::setPowerSaving(bool enabled) {
  if (normalFreq <= 0) {
    return;  // invalid state
  }
  // A radio that needs the full clock, or a refresh the CPU is running: force disabling power saving.
  const int target = enabled ? waitTargetMhz() : 0;

  // Under modeMutex, as Lock acquisition is. This used to read the lock state relaxed and change the
  // clock after it, on the theory that a Lock which won the race would call setPowerSaving() again.
  // It does not: a Lock calls it once, on acquisition. So a downclock decided on "no lock held" and
  // completed AFTER a Lock's restore stranded that holder at 10 MHz until the next button press --
  // a 190 ms render took 3.2 s, and the loop task waiting on it 4 s (X3, Covers view). With the
  // check and the change under the mutex, a Lock either comes first and is seen, or comes after and
  // finds isLowPower set and restores it.
  if (modeMutex == nullptr) return;
  xSemaphoreTake(modeMutex, portMAX_DELAY);
  const LockMode mode = currentLockMode.load(std::memory_order_relaxed);

  if (mode == None && target > 0) {
    if (!isLowPower || currentLowFreq_ != target) {
      LOG_DBG("PWR", "Going to low-power mode (%d MHz)", target);
      if (changeClock(target)) {
        isLowPower = true;
        currentLowFreq_ = target;
      } else {
        LOG_DBG("PWR", "Failed to set CPU frequency = %d MHz", target);
      }
    }
  } else if ((target == 0 || mode != None) && isLowPower) {
    LOG_DBG("PWR", "Restoring normal CPU frequency");
    if (changeClock(normalFreq)) {
      isLowPower = false;
      currentLowFreq_ = 0;
    } else {
      LOG_DBG("PWR", "Failed to set CPU frequency = %d MHz", normalFreq);
    }
  }
  // Otherwise, no change needed
  xSemaphoreGive(modeMutex);
}

void HalPowerManager::ensureFullSpeed() {
  if (normalFreq <= 0) {
    return;  // begin() not called yet — nothing to restore to
  }
  // Clear BOTH downclock owners before touching the frequency. The idle governor
  // (isLowPower) and the waveform hook (waveformLowPower_) track their drops separately, and
  // whichever one is live would otherwise restore or re-drop the clock behind the caller's back.
  xSemaphoreTake(modeMutex, portMAX_DELAY);
  const bool wasIdleLow = isLowPower;
  const bool wasWaveformLow = waveformLowPower_;
  isLowPower = false;
  currentLowFreq_ = 0;
  waveformLowPower_ = false;
  // The change is made under the mutex too: the render task may be lowering the clock right now.
  const int current = getCpuFrequencyMhz();
  const bool raised = current < normalFreq && changeClock(normalFreq);
  xSemaphoreGive(modeMutex);

  if (current >= normalFreq) {
    return;  // already at full speed; nothing to do beyond the flag reconciliation above
  }
  if (raised) {
    LOG_INF("PWR", "CPU %d -> %d MHz, full speed forced (idleLow=%d waveformLow=%d)", current, normalFreq,
            wasIdleLow ? 1 : 0, wasWaveformLow ? 1 : 0);
  } else {
    // Worth an error rather than a debug line: WiFi association from a 10 MHz clock does not
    // fail cleanly, it hangs, and this is the only place that would have seen it coming.
    LOG_ERR("PWR", "Failed to restore %d MHz (still %d MHz) — a radio brought up now may hang", normalFreq, current);
  }
}

void HalPowerManager::enterWaveformWait() {
  if (normalFreq <= 0) {
    return;  // begin() not called yet — nothing to restore to
  }
  const int target = waitTargetMhz();
  if (target == 0) {
    return;
  }
  xSemaphoreTake(modeMutex, portMAX_DELAY);
  // A NormalSpeed lock held by ANOTHER task means full-speed code is running
  // concurrently — don't downclock. Our own lock (the render task's per-render
  // Lock) is fine: this task is about to sleep and only resumes after
  // exitWaveformWait() restores the clock.
  //
  // More than one holder means at least one of them is not us, whoever lockOwnerTask_ names —
  // that is the build-slice case, where the loop task is laying out pages while this task waits
  // on a waveform. Treat it as foreign: never downclock on a maybe. A Lock taken later in the wait
  // lifts the drop (Lock()).
  const bool foreignLock = currentLockMode.load(std::memory_order_relaxed) != None &&
                           (lockCount_ > 1 || lockOwnerTask_ != xTaskGetCurrentTaskHandle());
  // Already at the low clock from idle power saving — leave ownership of the
  // restore with setPowerSaving(); don't double-track it here.
  if (!foreignLock && !isLowPower && changeClock(target)) {
    waveformLowPower_ = true;
    LOG_TRC("PWR", "Waveform wait: CPU down to %d MHz", target);
  }
  xSemaphoreGive(modeMutex);
}

void HalPowerManager::liftWaveformDrop() {
  if (normalFreq <= 0) return;
  xSemaphoreTake(modeMutex, portMAX_DELAY);
  if (waveformLowPower_ && changeClock(normalFreq)) {
    waveformLowPower_ = false;  // exitWaveformWait() finds nothing to restore
    ++clockStats_.lifts;
    LOG_TRC("PWR", "Waveform wait: CPU back to %d MHz for a Lock", normalFreq);
  }
  xSemaphoreGive(modeMutex);
}

void HalPowerManager::exitWaveformWait() {
  xSemaphoreTake(modeMutex, portMAX_DELAY);
  if (waveformLowPower_) {
    waveformLowPower_ = false;
    // If idle power saving engaged meanwhile (loop task), the low clock is now
    // intentional — keep it and let setPowerSaving(false) restore it later.
    if (!isLowPower) {
      changeClock(normalFreq);
      LOG_TRC("PWR", "Waveform wait: CPU restored to %d MHz", normalFreq);
    }
  }
  xSemaphoreGive(modeMutex);
}

#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
void HalPowerManager::ignoreUsbForLightSleep(const uint32_t ms) {
  usbIgnoredFromMs_ = millis();
  usbIgnoredForMs_ = ms;
}

bool HalPowerManager::ignoringUsbForLightSleep() const { return millis() - usbIgnoredFromMs_ < usbIgnoredForMs_; }
#endif

namespace {
// The digital keys beside the power key as level wakes, or no longer (the level type goes with the wake, see below).
// All of them are active low on a pull-up; no interrupt is attached to one. An expander's interrupt line counts as
// one: it stays low from a change until the sampler reads the expander, so a key that is only held wakes nothing.
void armKeyWakes(const bool on, const int8_t expanderPin) {
  const auto& keys = BoardConfig::ACTIVE.input;
  for (const int8_t key : {keys.back, keys.confirm, keys.left, keys.right, keys.up, keys.down, expanderPin}) {
    if (key < 0) continue;
    const auto pin = static_cast<gpio_num_t>(key);
    if (on) {
      gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);
    } else {
      gpio_wakeup_disable(pin);
      gpio_set_intr_type(pin, GPIO_INTR_DISABLE);
    }
  }
}
}  // namespace

// Ported from crosspoint-reader PR #2525 (Brian Pugh / @BrianPugh); the Xteink C3
// guard on the GPIO13 hold follows PR #2998 (Justin Mitchell / @itsthisjustin).
// The xTaskCatchUpTicks() correction at the end is this fork's own addition — see
// the comment there for why our background button sampler needs it, and
// catchUpTicksOnCore0() for where it has to run on a dual-core chip.
bool HalPowerManager::lightSleep(HalGPIO& gpio) {
  const unsigned long entryMs = millis();
  if (lastSliceEndMs_ != 0) {
    lightSleepStats_.awakeMs += entryMs - lastSliceEndMs_;
  }
  lightSleepStats_.attempts++;
  lastSliceEndMs_ = entryMs;  // overwritten with the post-sleep stamp if we do sleep

  // Light sleep stops the LEDC peripheral's clock, so a lit PWM frontlight
  // visibly flickers as the idle loop enters slice after slice. Justin Mitchell
  // (@itsthisjustin) reported this against crosspoint PR #2983 ("feat: Add
  // support for x4pro & papermono devices"), where the guard reads
  // `Frontlight.present() && Frontlight.isOn()`. A dark light needs no guard, and
  // a board built with the SDK's FREEINK_FRONTLIGHT_LS (the X4 Pro and the Murphy;
  // tried first in crosspoint PR #3032 by hooligan333) keeps a lit one running.
  //
  // A frontlight board whose touch cannot wake the chip declines: a GT911 keeps
  // only its latest frame, so a tap shorter than a slice would be lost. The
  // Murphy's CHSC6x, and the GT911 of the X4 Pro and the T5S3 once it took the
  // INT mode at boot, can wake it (armTouchWake() below).
  const HalFrontlight& light = HalFrontlight::getInstance();
  if (!LightSleepGate::frontLightAllows({BoardConfig::hasPwmFrontlight(), light.isOn(), light.litThroughLightSleep(),
                                         gpio.hasTouch(), gpio.touchCanWakeChip()})) {
    lightSleepStats_.rejFrontlight++;
    return false;
  }

  // A performance Lock means a render (or similar) task is mid-flight; light sleep
  // freezes the whole chip, so it would stall that task. Read without the mutex:
  // stale in either direction is acceptable — a stale lock delays sleeping by one
  // slice, and a Lock acquired after this check freezes that task for at most one
  // slice. Only because the SPI bus is held across the slice (below): a pass frozen
  // in the middle of an SPI card transfer can fail it (#1203).
  //
  // A refresh that is still pending declines as well (LightSleepGate.h). The reader's refreshes are finished inside
  // their render pass, under the Lock; this is for the ones that are not: a popup or the busy indicator shipped
  // without waiting (PopupShip::Async), Calibre's status screen. Read without the bus lock, as the Lock is read
  // without its mutex: the panel is asked again below, once nothing can start on it any more.
  switch (LightSleepGate::panelHold(currentLockMode.load(std::memory_order_relaxed) != None, display.isRefreshPending(),
                                    display.panelNeedsChip())) {
    case LightSleepGate::PanelHold::RenderLock:
      lightSleepStats_.rejLock++;
      return false;
    case LightSleepGate::PanelHold::RefreshPending:
      lightSleepStats_.rejRefresh++;
      return false;
    case LightSleepGate::PanelHold::PanelOn:
      lightSleepStats_.rejPanel++;
      return false;
    case LightSleepGate::PanelHold::None:
      break;
  }
  // Light sleep drops a WiFi association and kills an enumerated USB-CDC link.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    lightSleepStats_.rejWifi++;
    return false;
  }
  if (radioActive()) {
    lightSleepStats_.rejRadio++;
    return false;
  }
  bool usbHoldsChipAwake = gpio.isUsbConnectedCached();
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
  if (ignoringUsbForLightSleep()) usbHoldsChipAwake = false;
#endif
  if (usbHoldsChipAwake) {
    lightSleepStats_.rejUsb++;
    return false;
  }
  // A raw button-state change is still inside the debounce window: committing it
  // needs a second matching sample, so the caller should poll again quickly rather
  // than halt the chip — a tap shorter than the slice would otherwise land in a
  // single sample and be dropped, and every press would commit a slice late.
  if (gpio.isDebouncePending()) {
    lightSleepStats_.rejDebounce++;
    return false;
  }

  // The sampler polls the touch controller from its own task: with the bus held the chip does not halt in the middle of
  // a transfer, and what the last poll found is whole.
  const HalI2cBus::Lock busLock;
  if (gpio.isTouchInProgress()) {
    lightSleepStats_.rejTouch++;
    return false;
  }

  // The same for the SPI bus the panel shares with an SPI SD card: every SD operation and every panel entry point
  // takes it (HalSpiBus.h), so holding it here means none is halted in the middle, and one that starts during the
  // slice waits for it to end. A render pass that took its Lock after the check above used to be frozen mid-read: an
  // X4 on battery failed the page read right after an automatic turn, and the reader's recovery turned Auto Turn off
  // (#1203). Holding the bus ended that; the reporter then ran 120 turns without a stop. Why the halt broke the read
  // on that X4 is not settled. The C3 floats every pad while the chip sleeps (CONFIG_ESP_SLEEP_GPIO_RESET_WORKAROUND),
  // card select and clock included, yet an X3 failed no read in 1,497 slices of 50 ms taken in the middle of a card
  // operation. Only halts longer than 300 ms failed there, because SdFat's timeouts read millis(), which counts the
  // sleep (bench runs, PR #1251). Storage on the SDMMC boards does not take this bus, and at these slice lengths it
  // does not need to: the IDF driver's software timeouts are 1 s and longer, and a Murphy failed no read in 437 slices
  // of 250 ms taken in the middle of one. 111 slices of 1000 ms failed 2 reads.
  // Tried, not waited for: a transfer in flight declines the slice, and this task never waits on the SPI bus while
  // holding the I2C one.
  const HalSpiBus::TryLock spiBus;
  if (!spiBus) {
    lightSleepStats_.rejBus++;
    return false;
  }
  // Asked again with the bus held, which every panel entry point takes: a pass that began after the check above can
  // have started a refresh and given the bus back while its waveform runs. A panel the chip scans itself would keep one
  // row driven for the whole slice.
  if (display.panelNeedsChip()) {
    lightSleepStats_.rejPanel++;
    return false;
  }

  // Timer wake keeps the poll cadence bounded: the front/side buttons are ADC
  // resistor-ladder inputs whose pressed levels sit mid-rail, invisible to a
  // digital GPIO wake, so they can only be sampled awake. The power button (a
  // true GPIO) is ALSO armed, as a level wake at its pressed level, so a tap
  // shorter than one slice still gets the chip awake in time to sample it. That
  // wake is only an early poll — the sampler's debounce still decides whether a
  // real press happened, so a misread around the sleep transition costs one
  // extra wake, never a phantom press. Idle cost is zero: the pin only holds its
  // pressed level while a finger is on it.
  //
  // Where the keys are digital and the touch line holds, all of them are armed and the slice is long.
  const bool everyInputWakes = gpio.everyInputWakesChip();
  uint32_t sliceMs = everyInputWakes ? LIGHT_SLEEP_LONG_SLICE_MS : LIGHT_SLEEP_SLICE_MS;
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
  if (sliceForTestMs_ != 0) sliceMs = sliceForTestMs_;
#endif
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(sliceMs) * 1000ULL);
  if (everyInputWakes) {
    armKeyWakes(true, gpio.expanderKeyWakePin());
    esp_sleep_enable_gpio_wakeup();
  }
  const int8_t powerPin = BoardConfig::ACTIVE.input.power;
  if (powerPin >= 0) {
    gpio_wakeup_enable(static_cast<gpio_num_t>(powerPin),
                       BoardConfig::ACTIVE.input.powerActiveHigh ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
  }
  // A touch's data-ready line: the first report of a tap wakes the chip. The Murphy's edge interrupt only
  // fires while the chip is awake, so without this wake a test build (2026-11-17) missed about
  // every second tap. The X4 Pro's line stays at its level until the sampler has read the report.
  const bool touchArmed = gpio.armTouchWake();
  if (touchArmed) {
    esp_sleep_enable_gpio_wakeup();
  }

  // GPIO13 is rewired as a power control on the Xteink C3 boards: the X4
  // battery-latch MOSFET gate, and the X3 SD-rail enable (BoardConfig's
  // XTEINK_X3 sd.powerEnable). Both are active-high and both must stay HIGH
  // while the device runs. The IDF flash-leakage workaround
  // (CONFIG_ESP_SLEEP_FLASH_LEAKAGE_WORKAROUND) pulls the DIO-unused SPIWP pad
  // low on light-sleep entry, which would power an X4 off outright and cut the
  // X3's card out from under an open file. Drive the pad HIGH and pad-hold it:
  // the hold latches the level through the sleep-time pull. It stays enabled
  // while the chip runs. Each slice below releases it only for the few
  // instructions that drive the pad HIGH again and re-hold it, and in that window
  // the pad is in its running setup, a GPIO output already HIGH: the IDF applies
  // a pad's sleep settings by hardware sleep-select while asleep and restores the
  // running ones on wake (esp_hw_support/sleep_gpio.c), and nothing re-muxes
  // GPIO13. Nothing downstream is blocked by the hold: both deep-sleep paths
  // release it first (startDeepSleep()'s own gpio_hold_dis on X4,
  // holdRailOff()'s inside powerDownRailsForSleep() on X3).
  // Level is set BEFORE direction so the pad never glitches low on the way to
  // output mode. Non-Xteink boards are left alone — GPIO13 is an ordinary signal
  // there (SPI MOSI on the LilyGo T5S3, display CS on the X4 Pro).
  if (gpio.isXteinkDevice()) {
    // gpio_hold_dis() first: a hold left over from an earlier slice (or from a previous
    // sleep cycle) makes gpio_set_level() a silent no-op, so without this the pin would
    // keep whatever level it was latched at — the exact failure mode documented at
    // startDeepSleep()'s own gpio_hold_dis below. Re-holding immediately after is free.
    gpio_hold_dis(GPIO_BATTERY_LATCH);
    gpio_set_level(GPIO_BATTERY_LATCH, 1);
    gpio_set_direction(GPIO_BATTERY_LATCH, GPIO_MODE_OUTPUT);
    gpio_hold_en(GPIO_BATTERY_LATCH);
  }

  const unsigned long sleepStart = millis();
  const esp_err_t err = esp_light_sleep_start();
  const unsigned long sleptMs = millis() - sleepStart;

  // Disarm immediately: an armed timer wake persists across sleep calls and would
  // carry over into startDeepSleep(), waking the device on USB power after one
  // slice. gpio_wakeup_disable() clears only the wake-enable bit — the pin's LEVEL
  // interrupt type survives it, and a leftover level type is live ammunition for
  // any later-installed GPIO ISR service (an asserted level with no per-pin
  // handler re-enters the shared ISR forever). Clear the type explicitly.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  if (everyInputWakes) armKeyWakes(false, gpio.expanderKeyWakePin());
  if (powerPin >= 0) {
    gpio_wakeup_disable(static_cast<gpio_num_t>(powerPin));
    gpio_set_intr_type(static_cast<gpio_num_t>(powerPin), GPIO_INTR_DISABLE);
  }
  if (touchArmed) {
    gpio.touchWakeDone(err == ESP_OK && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO);
  }

  if (err != ESP_OK) {
    // e.g. ESP_ERR_SLEEP_REJECT — we did not actually sleep
    lightSleepStats_.rejIdf++;
    LOG_DBG("PWR", "Light sleep rejected: %d", static_cast<int>(err));
    return false;
  }

  lightSleepStats_.slept++;
  lightSleepStats_.sleptMs += sleptMs;
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
  if (!ignoringUsbForLightSleep()) gpio.noteLightSleep();  // CMD:LSLEEP reconnects by itself
#else
  gpio.noteLightSleep();
#endif
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) {
    lightSleepStats_.wakeGpio++;  // a key pressed or the panel touched mid-slice
  } else {
    lightSleepStats_.wakeTimer++;
  }
  // Restart the awake stopwatch from here, so awakeMs counts only time the chip
  // was actually running between slices, not the slices themselves.
  lastSliceEndMs_ = millis();

  // esp_light_sleep_start() corrects esp_timer (so millis() stays wall-clock
  // honest) but NOT the FreeRTOS tick, which simply stops for the duration
  // (sleep_modes.c only calls esp_timer_private_set/esp_set_time_from_rtc).
  // Uncorrected, every tick-paced waiter stretches by the slice: the 10 ms
  // button sampler task would only get one pass per ~10 slices, turning idle
  // input latency into half a second, and any delay() elsewhere would run long.
  // Step the tick forward by the measured sleep so blocked tasks come due on
  // wall-clock time. Tasks whose deadline passed are released here, which is why
  // this is xTaskCatchUpTicks() and not vTaskStepTick().
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
  // Wound on core 0, a slice's worth (~50 to 250 ticks) at a time; see catchUpTicksOnCore0().
  TickType_t sleptTicks = pdMS_TO_TICKS(sleptMs);
  if (xPortGetCoreID() == 0) {
    xTaskCatchUpTicks(sleptTicks);
  } else {
    esp_ipc_call_blocking(0, &catchUpTicksOnCore0, &sleptTicks);
  }
#else
  xTaskCatchUpTicks(pdMS_TO_TICKS(sleptMs));
#endif
  return true;
}

namespace {
// GPIO13 on the X4: HIGH keeps the chip powered through the sleep, LOW cuts it off.
void holdBatteryLatchForSleep(const bool keepPowered) {
  const auto latch = static_cast<gpio_num_t>(BoardConfig::ACTIVE.power.latch0);
  // Release any GPIO hold from a previous sleep cycle (keepPowered leaves GPIO13 held after wake).
  // Without this, gpio_set_level() below silently fails and GPIO13 is stuck in its prior state,
  // causing the device to enter a sleep/wake loop that requires a hardware reset to escape.
  gpio_hold_dis(latch);
  gpio_deep_sleep_hold_dis();
  gpio_set_direction(latch, GPIO_MODE_OUTPUT);
  gpio_set_level(latch, keepPowered ? 1 : 0);
  freeink::PowerManager::isolatePadsForSleep();
  gpio_deep_sleep_hold_en();
  gpio_hold_en(latch);
}

void armPowerKeyForDeepSleep() {
  // The wake source itself is chip-family specific, so this branches on SoC
  // capability rather than on a board or device name: the C3 has no RTC IO mux
  // and uses the dedicated deep-sleep GPIO path, while the S3 wakes from EXT1
  // over its RTC GPIOs (the X4 Pro power key is GPIO3, which is RTC-capable).
  // The level follows the key's polarity: LOW on every board but the EEGO A4, whose key
  // idles LOW behind a pull-down and drives HIGH when pressed. Armed on LOW there, it
  // would wake the instant it slept.
  constexpr uint64_t powerPinMask = 1ULL << InputManager::POWER_BUTTON_PIN;
#if SOC_PM_SUPPORT_EXT1_WAKEUP
  esp_sleep_enable_ext1_wakeup_io(powerPinMask,
                                  HalGPIO::powerPinActiveHigh() ? ESP_EXT1_WAKEUP_ANY_HIGH : ESP_EXT1_WAKEUP_ANY_LOW);
#elif SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
  esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
      powerPinMask, HalGPIO::powerPinActiveHigh() ? ESP_GPIO_WAKEUP_GPIO_HIGH : ESP_GPIO_WAKEUP_GPIO_LOW);
#else
#error "No deep-sleep wake source available for this target — add one before enabling this board."
#endif
}

// The last step into deep sleep. With `stretches` the software clock has its timer wake (sleepOnAfterClockTimer()); the
// clock counts from the seal until the wake.
void sleepWithClock(const bool stretches) {
  if (const uint32_t seconds = stretches ? HalClock::sleepStretchSeconds() : 0; seconds != 0) {
    esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(seconds) * 1000000ULL);
  }
  HalClock::sealForDeepSleep();
  esp_deep_sleep_start();
}
}  // namespace

bool HalPowerManager::powerOffCutsBatteryNow() const {
  if (!HalCapabilities::powerOffCutsBattery() || isExternalPowerPresent()) return false;
  if (!HalCapabilities::chargerCutsBattery()) return true;
  // Some Picco units carry another charger than the profile names, and that one is not told to do it.
  const HalI2cBus::Lock i2cLock;
  return BatteryMonitor::hasShipMode();
}

// Opens the charger's battery switch. Returns only when the board still has power. From crosspoint-aurora (jetaudio),
// tryShipMode() in its HalPowerManager.cpp.
void HalPowerManager::cutBatteryAtCharger(HalGPIO& gpio) const {
  if (!HalCapabilities::chargerCutsBattery()) return;
  if (isExternalPowerPresent()) {
    // The chip would run on from the cable, and the battery would stop charging.
    LOG_INF("PWR", "Power comes in: deep sleep instead of a power-off");
    return;
  }
  // Not with a key down: where the key is the charger's own too, the press would count toward its switch-on, and the
  // supply dips instead of going. The chip then rides through into a sleep or comes up half reset (Aurora, T5S3).
  gpio.waitForStablePowerRelease();
  bool cut = false;
  {
    const HalI2cBus::Lock i2cLock;
    cut = BatteryMonitor::enterShipMode();
  }
  // The BQ25896 cuts at once, the SGM41562 a second after the command (its EN_SHIP_DGL, datasheet of January 2022).
  if (cut) delay(1500);
  LOG_ERR("PWR", "The charger %s: deep sleep instead of a power-off", cut ? "kept the battery on" : "refused");
}

void HalPowerManager::startDeepSleep(HalGPIO& gpio, const bool keepClockAlive, const bool cutBattery) const {
  LOG_DBG("PWR", "startDeepSleep: isPressed=%d, rawPin=%d, keepClock=%d, cutBattery=%d",
          gpio.isPressed(HalGPIO::BTN_POWER), HalGPIO::powerPinPressed(), keepClockAlive, cutBattery);

  // First of all, while the I2C bus and the rails it needs are up. Everything that is saved is saved by now, and the
  // panel and the card are at rest.
  if (cutBattery) cutBatteryAtCharger(gpio);

  // The last use of the I2C bus: it ends here on a board whose touch controller is parked.
  gpio.parkTouchForSleep();

#ifdef ENABLE_SERIAL_LOG
  // Tear down HWCDC so the host sees a clean disconnect and the peripheral
  // doesn't hold power domains that interfere with USB-powered GPIO wake.
  // logSerial is the raw HWCDC reference; Serial is the MySerialImpl proxy
  // (which doesn't expose end()).
  logSerial.end();
#endif
  // Perform all hardware preparation immediately (while the button may still be held)
  // so the user gets instant visual feedback (display already off). Only block for
  // button release at the very end, right before entering sleep.
  // GPIO13 on X4 is the battery latch MOSFET.
  // When keepClockAlive is false (default): GPIO13 goes LOW, the MCU is
  // completely powered off during sleep (including the LP timer / RTC memory).
  // When keepClockAlive is true: GPIO13 stays HIGH, the MCU remains powered
  // at ~3-4 mA so the LP timer keeps running and RTC memory is preserved.
  // This allows HalClock to accurately compute elapsed sleep time on wake.
  //
  // X3 does NOT share this meaning: there GPIO13 is the SD rail's power enable
  // (active-high), declared as sd.powerEnable in the XTEINK_X3 board profiles.
  // X3 keeps time on a battery-backed DS3231 (I2C 0x68), so it never needs the
  // LP timer held alive across sleep — main.cpp forces keepLpAlive=false on X3
  // for exactly that reason. So on X3 we hand the pin to the SDK's rail teardown
  // (which cuts the card's power and latches it off) instead of treating it as a
  // latch; SDCardManager::begin() releases that hold and re-powers on the next
  // boot. Doing both would make us a second, independent writer of the pin.
  //
  // Non-Xteink boards share neither meaning and take the rail-teardown path too:
  // GPIO13 is an ordinary signal there — SPI MOSI on the LilyGo T5S3
  // (BoardT5S3Pins.h), display chip select on the X4 Pro — so driving it as an
  // output and pad-holding it would clobber a live bus.
  // Those boards also ignore keepClockAlive: nothing cuts MCU power there, so
  // the LP timer and RTC memory survive deep sleep either way.
  // Ported from crosspoint-reader PR #2998 ("fix: Guard GPIO13 power control for
  // Xteink C3 boards only", Justin Mitchell / @itsthisjustin). His fix guards
  // lightSleep()/onEinkBusyWaitSlice(), which this fork does not have; here the
  // same predicate guards the one place we touch GPIO13.
  //
  // Which boards take the latch branch is the profile's call (PowerConfig::latch0GatesBattery,
  // set on the X4 alone), not a board-name test: the X4 Pro's latch0 keeps a rail up instead and
  // is held by the loop further down.
  const bool gpio13IsBatteryLatch = HalCapabilities::hasButtonGatedBatteryLatch();
  if (gpio13IsBatteryLatch) {
    holdBatteryLatchForSleep(keepClockAlive);
  } else {
    // Same release, for the boards that reach GPIO13 through the SDK's rail teardown
    // instead of the latch branch above. It matters on X3: lightSleep() re-holds GPIO13
    // HIGH on every idle slice for ALL Xteink C3 boards (isXteinkDevice()), but only the
    // X4 branch above released it — so powerDownRailsForSleep() could not drive the X3's
    // SD rail enable LOW and the card stayed powered through deep sleep, draining the
    // battery. Guarded to Xteink C3 for the same reason the branch above is: elsewhere
    // GPIO13 is an ordinary bus signal (SPI MOSI on the T5S3, display CS on the X4 Pro)
    // that nothing has held and that we must not touch.
    if (gpio.isXteinkDevice()) {
      gpio_hold_dis(GPIO_NUM_13);
    }
    gpio_deep_sleep_hold_dis();

    // Hold every configured power-latch pin HIGH through deep sleep. These are keep-alive
    // enables — the X4 Pro's master peripheral rail on GPIO1 — and a pad without an armed
    // hold does not keep its level through deep sleep. holdPowerRails() asserts the latches
    // at boot but arms no sleep hold, so the X4 Pro's latch drops the moment external power
    // leaves and the next power-button press cold-boots (~8-15 s) instead of fast-waking
    // (~1-2 s).
    //
    // Ported from crosspoint-reader PR #3215 ("fix(x4pro): hold power-latch pins HIGH
    // through deep sleep", Antoine Aflalo / @Belphemur), filed against upstream issue #2863.
    //
    // ORDER OF OPERATIONS, and it is not optional: holding the rail up means the panel keeps
    // its VCC through sleep, so the panel MUST actually be parked or its charge pump stays
    // biased and draws mA — the exact regression #3215 exposed. The driver-side half is
    // freeink-sdk 7f541f3, which makes deepSleep() always emit POF before DSLP instead of
    // gating it on an _isScreenOn flag that an AA pass desynchronises. Both halves are in
    // this tree as of the SDK bump to 1be4233; do NOT bring this loop forward past that.
    //
    // The loop is unreachable on the C3 anyway (gpio13IsBatteryLatch takes the branch above
    // on X4, and on X3 latch0 is unassigned), but skip GPIO13 explicitly rather than rely on
    // that: it IS power.latch0 on the C3 Xteink boards, where LOW is a deliberate battery
    // power-off and driving it HIGH here would be the opposite of what the caller asked for.
    for (const int8_t latchPin : {BoardConfig::ACTIVE.power.latch0, BoardConfig::ACTIVE.power.latch1}) {
      if (latchPin < 0 || static_cast<gpio_num_t>(latchPin) == GPIO_BATTERY_LATCH) continue;
      const auto latch = static_cast<gpio_num_t>(latchPin);
      // Release any surviving pad hold first: a held pad silently ignores the drive below,
      // the same trap the GPIO13 branch above documents.
      gpio_hold_dis(latch);
      gpio_set_level(latch, 1);
      gpio_set_direction(latch, GPIO_MODE_OUTPUT);
      gpio_hold_en(latch);
    }

    freeink::PowerManager::powerDownRailsForSleep();
    freeink::PowerManager::isolatePadsForSleep();
    gpio_deep_sleep_hold_en();
  }
  HalGPIO::configurePowerPin();
  if (sleepStepHook_) sleepStepHook_(SleepStep::RailsConfigured, 0, false, gpio13IsBatteryLatch);

  // Now wait for the power button to be fully released before arming the wakeup
  // trigger and entering sleep — prevents immediate re-wake from a held button.
  // Bounded (see waitForStablePowerRelease): a pin stuck LOW used to freeze the device
  // here with the sleep screen displayed and no watchdog covering this task.
  if (sleepStepHook_) sleepStepHook_(SleepStep::AwaitingRelease, 0, false, gpio13IsBatteryLatch);
  const unsigned long releaseWaitMs = gpio.waitForStablePowerRelease();
  const bool releaseTimedOut = releaseWaitMs >= HalGPIO::POWER_RELEASE_TIMEOUT_MS;
  if (sleepStepHook_) sleepStepHook_(SleepStep::ReleaseDone, releaseWaitMs, releaseTimedOut, gpio13IsBatteryLatch);

  // Arm the wakeup trigger *after* the button is released
  // Note: when keepClockAlive is false, this is only useful for waking up on USB power. On battery, the MCU will be
  // completely powered off, so the power button is hard-wired to briefly provide power to the MCU, waking it up
  // regardless of the wakeup source configuration.
  // When keepClockAlive is true, this is the actual wakeup mechanism since the MCU stays powered.
  armPowerKeyForDeepSleep();
  if (sleepStepHook_) sleepStepHook_(SleepStep::WakeArmed, releaseWaitMs, releaseTimedOut, gpio13IsBatteryLatch);
  sleepWithClock(gpio13IsBatteryLatch && keepClockAlive);
}

void HalPowerManager::sleepOnAfterClockTimer() {
  // Nothing else arms a timer for deep sleep.
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP || esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) return;
  HalClock::takeUpBetweenStretches();
  holdBatteryLatchForSleep(true);
  HalGPIO::configurePowerPin();
  // A key that is down by now wakes the chip again at once, with the key as the cause.
  armPowerKeyForDeepSleep();
  sleepWithClock(true);
}

namespace {
// One monitor for both backends, built from the WHOLE battery config rather
// than half of it: the default constructor takes the ADC pin, the divider
// multiplier AND the charge-status pin (with its per-board polarity) from
// BoardConfig::ACTIVE. The previous `BatteryMonitor(ACTIVE.batteryAdc)` passed
// the pin and defaulted the rest, which happens to be identical on X3/X4
// (divider 2.0, no charge-status pin) but silently drops both on any board
// that differs -- the X4 Pro's active-high STAT line on GPIO21 among them.
const BatteryMonitor& batteryMonitor() {
  static const BatteryMonitor battery;
  return battery;
}
}  // namespace

bool HalPowerManager::isExternalPowerPresent() const { return gpio.isUsbConnectedCached() || chargerInputPower(); }

bool HalPowerManager::wasChargerInputChanged() {
  const bool now = chargerInputPower();
  if (now == _chargerInputReported) {
    return false;
  }
  _chargerInputReported = now;
  return true;
}

bool HalPowerManager::chargerInputPower() const {
  if (!HalCapabilities::chargerReportsInputPower()) {
    return false;
  }
  const unsigned long now = millis();
  if (_chargerLastPollMs == 0 || (now - _chargerLastPollMs) >= BATTERY_POLL_MS) {
    _chargerLastPollMs = now;
    bool known = false;
    bool present = false;
    {
      HalI2cBus::Lock i2cLock;
      present = batteryMonitor().isExternalPowerPresent(&known);
    }
    // A failed read keeps the last answer rather than flickering the bolt.
    if (known && present != _chargerInputPower) {
      _chargerInputPower = present;
      LOG_INF("PWR", "Charger input power: %s", present ? "present" : "gone");
    }
  }
  return _chargerInputPower;
}

uint16_t HalPowerManager::getBatteryPercentage() const {
  // Guard against an X3 board mistakenly taking the ADC path: BAT_GPIO0 is
  // reused as X3_I2C_SCL on X3, so reading it as ADC would collide with the
  // fuel-gauge bus. _batteryUseI2C must match the detected device type.
  assert(_batteryUseI2C == HalCapabilities::hasI2cFuelGauge());

  const BatteryMonitor& battery = batteryMonitor();

  // One poll per BATTERY_POLL_MS on either backend. The status bar asks several times for one frame, to measure the
  // text and again to draw it, and on the ADC path each call stepped the smoothing filter: the two answers could differ
  // and the percentage ran ahead of the battery. From CrossInk 902e6573 (Julia Nguyen).
  const unsigned long now = millis();
  if (_batteryLastPollMs != 0 && (now - _batteryLastPollMs) < BATTERY_POLL_MS) {
    return _batteryUseI2C ? _batteryCachedPercent : _batteryCachedPercent / 10;
  }
  _batteryLastPollMs = now;

  if (_batteryUseI2C) {
    // Ask the SDK monitor, which dispatches on the profile's GaugeType, instead
    // of reading BQ27220 registers by hand.
    //
    // The hand-rolled read was StateOfCharge() at 0x55 -- correct for the X3 and
    // the T5S3, both of which carry a BQ27220, and wrong for the X4 Pro, whose
    // gauge is a CW2017 at 0x63 with an entirely different register map. Nothing
    // answers at 0x55 there, so every poll failed and the reported percentage was
    // whatever the cache last held. Device-confirmed: two
    // `i2cWriteReadNonStop ... ESP_ERR_INVALID_STATE` lines per Home render, one
    // BATTERY_POLL_MS apart. (The error surfaces on the read rather than the
    // address phase because endTransmission(false) defers the transfer under the
    // ESP-IDF i2c_master driver.)
    //
    // The SDK already had the answer: BatteryMonitor carries the CW2017 driver,
    // including the 80-byte BATINFO profile upload the part needs before it will
    // report anything but 0%, and picks the backend from
    // ACTIVE.batteryGauge.gaugeType. Its init is self-throttled to one attempt
    // per second and returns false rather than blocking, so this stays cheap on
    // the loop task.
    //
    // The bus lock is ours to take: BatteryMonitor talks to Wire directly, and on
    // a touch board the GT911 is serviced from the sampler task on the same pins.
    // Same arrangement as HalStorage::usbDriveExternalPower().
    uint16_t soc = 0;
    bool read = false;
    {
      HalI2cBus::Lock i2cLock;
      read = battery.readPercentageChecked(soc);
    }
    // On a failed read keep the last known value, to avoid UI jitter.
    if (read) {
      _batteryCachedPercent = soc > 100 ? 100 : soc;
    }
    return _batteryCachedPercent;
  }
  // ADC path. Only reached when hasI2cFuelGauge() was false, so hasAdcBattery()
  // holds and batteryAdc is a real pin -- the same gate that decides whether
  // gpio.begin() configures it as an input.
  //
  // NOTE _batteryCachedPercent means different things in the two branches: a
  // plain percent above, and percent x10 below. Safe only because a board takes
  // one branch for its whole life.

  // Smooth the battery % with a 1/10-weight IIR. The cache stores the value
  // scaled ×10 so integer math keeps enough precision. Seed explicitly on the
  // first real sample; using 0 as a sentinel caused a second seed whenever a
  // later reading momentarily returned 0, producing visible jumps.
  const uint16_t sample = battery.readPercentage();
  if (!_batterySeeded) {
    _batteryCachedPercent = 10 * sample;
    _batterySeeded = true;
  } else {
    _batteryCachedPercent = (_batteryCachedPercent * 9 + sample * 10) / 10;
  }
  return _batteryCachedPercent / 10;
}

HalPowerManager::BatteryReading HalPowerManager::readBattery() const {
  BatteryReading reading;
  BatteryMonitor::Status status;
  {
    const HalI2cBus::Lock i2cLock;
    status = batteryMonitor().readStatus();
  }
  reading.percentKnown = status.percentageKnown;
  reading.percent = status.percentageKnown ? status.percentage : 0;
  reading.millivolts = status.millivoltsKnown ? status.millivolts : 0;
  reading.charging = isExternalPowerPresent() || (status.chargingKnown && status.charging) ||
                     (status.externalPowerKnown && status.externalPower);
  return reading;
}

bool HalPowerManager::readGaugeCapacity(GaugeCapacity& out) const {
  if (!_batteryUseI2C) return false;
  // Through the SDK, which reads on the profile's own controller: X3GPIO's helper always uses Wire, and a gauge
  // can sit on Wire1 (Sticky).
  const HalI2cBus::Lock i2cLock;
  return BatteryMonitor::readCapacity(out);
}

void HalPowerManager::serviceChargerSetup() {
  if (_chargerTriesLeft == 0) return;
  // 10, 20, 40, 80 and 160 s after the try before: with a dead charger each is four failed transfers on the bus that
  // touch shares.
  const unsigned long waitMs = CHARGER_FIRST_WAIT_MS << (CHARGER_TRIES - _chargerTriesLeft);
  if (millis() - _chargerTriedMs < waitMs) return;
  bool configured = false;
  bool owed = false;
  {
    const HalI2cBus::Lock i2cLock;
    configured = BatteryMonitor::configureCharger();
    owed = BatteryMonitor::chargerSetupOwed();
  }
  _chargerTriedMs = millis();
  _chargerTriesLeft = owed ? _chargerTriesLeft - 1 : 0;
  if (!owed) {
    LOG_INF("PWR", "Charger answers now%s", configured ? ": configured" : ", nothing to set up");
  } else if (_chargerTriesLeft == 0) {
    LOG_ERR("PWR", "Charger still does not answer: not asked again before the next boot");
  }
}

namespace {
// The before/after log lines below. The load itself, and the decision whether one is needed, belong to the SDK.
void logGaugeCapacity(const HalPowerManager& power, const char* when, const uint16_t profileMah) {
  HalPowerManager::GaugeCapacity capacity;
  if (power.readGaugeCapacity(capacity)) {
    LOG_INF("PWR", "BQ27220 %s: remaining %u mAh, full-charge %u mAh, design %u mAh (profile %u mAh)", when,
            capacity.remainingMah, capacity.fullChargeMah, capacity.designMah, profileMah);
  } else {
    LOG_INF("PWR", "BQ27220 %s: capacity read failed", when);
  }
}
}  // namespace

void HalPowerManager::serviceGaugeCapacityLoad() {
  if (!_gaugeCapacityPending) return;

  // Ported from crosspoint-reader PR #3730 ("fix: load the X3 battery capacity into
  // its BQ27220 fuel gauge", Tuan Q. Nguyen / @martinqnguyen), which drives the SDK
  // sequence from Free-Ink/freeink-sdk#132 by the same author. The gauge keeps Design
  // Capacity in RAM: one that lost power comes back at TI's 3000 mAh default and then
  // learns a full-charge capacity for a cell four times the X3's real 650 mAh. The
  // SDK owns the protocol and decides whether anything needs writing; this drives it.
  //
  // Differs from upstream in the lock. They step under a try-RenderLock because their
  // themes read the gauge while drawing. Every gauge access here already goes through
  // HalI2cBus (getBatteryPercentage(), the X3's Current() read in HalGPIO), so that is
  // the lock to hold, and for the whole step: one step can be a block select and its
  // data read 10 ms apart.
  //
  // A deep sleep taken inside the ~8 s window can leave the gauge in CONFIG UPDATE;
  // the SDK's first step on the next boot closes a load left open, with a reinit.
  const auto& gauge = BoardConfig::ACTIVE.batteryGauge;
  if (!_batteryUseI2C || gauge.gaugeType != BoardConfig::GaugeType::Bq27220 || gauge.designCapacityMah == 0) {
    _gaugeCapacityPending = false;
    return;
  }

  const unsigned long now = millis();
  const bool firstCall = _gaugeCapacityStartMs == 0;
  if (firstCall) {
    _gaugeCapacityStartMs = now;
    logGaugeCapacity(*this, "at boot", gauge.designCapacityMah);
  }
  {
    HalI2cBus::Lock i2cLock;
    _gaugeCapacityPending = BatteryMonitor::loadDesignCapacity();
  }
  if (_gaugeCapacityPending) return;

  if (firstCall) {
    LOG_INF("PWR", "BQ27220 capacity: nothing to load");
  } else {
    LOG_INF("PWR", "BQ27220 capacity load finished after %lu ms", now - _gaugeCapacityStartMs);
    logGaugeCapacity(*this, "after load", gauge.designCapacityMah);
  }
}

HalPowerManager::Lock::Lock() {
  xSemaphoreTake(powerManager.modeMutex, portMAX_DELAY);
  // Counted, not exclusive: every Lock holds. See lockCount_ for what the old single-slot version
  // silently did to the second holder.
  if (powerManager.lockCount_ < UINT8_MAX) {
    powerManager.lockCount_++;
    valid = true;
  } else {
    LOG_ERR("PWR", "Lock count overflow; this lock holds nothing");  // cannot happen; not silent if it does
    valid = false;
  }
  if (valid && powerManager.lockCount_ == 1) {
    // First holder owns the flag and is the task enterWaveformWait() compares against.
    powerManager.currentLockMode.store(NormalSpeed, std::memory_order_relaxed);
    powerManager.lockOwnerTask_ = xTaskGetCurrentTaskHandle();
  }
  xSemaphoreGive(powerManager.modeMutex);
  if (valid) {
    // Immediately restore normal CPU frequency if currently in low-power mode. Unconditional, not
    // just for the first holder: a nested lock wants full speed as much as the outer one does.
    powerManager.setPowerSaving(false);
    // A refresh's wait on another task may have lowered it too, which setPowerSaving() does not see: the holder's work
    // would run at the low clock until that wait ends. The PSRAM boards build chapters through a refresh
    // (HalCapabilities::decodesThroughRefresh()); on every board the library loads covers and reads books between
    // presses, whether a refresh is running or not. The waiting task itself never gets here: it is asleep.
    powerManager.liftWaveformDrop();
  }
}

HalPowerManager::Lock::~Lock() {
  xSemaphoreTake(powerManager.modeMutex, portMAX_DELAY);
  if (valid && powerManager.lockCount_ > 0 && --powerManager.lockCount_ == 0) {
    powerManager.currentLockMode.store(None, std::memory_order_relaxed);
    powerManager.lockOwnerTask_ = nullptr;
  }
  xSemaphoreGive(powerManager.modeMutex);
}
