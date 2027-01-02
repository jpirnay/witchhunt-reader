#pragma once

// The CPU clock of a device that waits (HalPowerManager): which clock, and when it may be lowered to it. The decisions
// alone, apart from the HAL, so the host can test them.
namespace IdleClock {

// The bus (APB) clock stays at 80 MHz for every CPU clock from here up and drops with the CPU's below it. The radios
// need it at 80, and so do an S3's flash and PSRAM timings.
constexpr int BUS_CLOCK_FLOOR_MHZ = 80;

// A PSRAM board waits at the lowest clock that leaves the bus clock alone: 240, 160 and 80 MHz are dividers of one PLL.
// On the T5S3, 10 MHz ended in a watchdog reset; 20,000 switches among those three on a Murphy, with the other core
// checking PSRAM, went without an error (2026-12-23). A board without PSRAM (the C3s) goes down to 10.
constexpr int lowMhz(const bool hasPsram) { return hasPsram ? BUS_CLOCK_FLOOR_MHZ : 10; }

constexpr bool keepsBusClock(const int mhz) { return mhz >= BUS_CLOCK_FLOOR_MHZ; }

// What is under way when somebody wants the clock lowered.
struct Now {
  bool wifi;            // Wi-Fi is up
  bool bleRadio;        // a Bluetooth LE radio is up
  bool refreshPending;  // a display refresh was started and nothing has finished it yet
};

// `hostRunsWaveform`: the CPU computes the panel's drive lines while a refresh runs (the T5S3's LovyanGFX task), so a
// refresh is work there and not a wait.
//
// Wi-Fi keeps the full clock on every board: whoever has it up is transferring or shaking hands, partly on tasks that
// hold no Lock (the KOReader sync worker). A Bluetooth remote stays linked for as long as someone reads, and needs the
// 80 MHz APB bus clock only: PSRAM boards wait at 80 MHz anyway, and non-PSRAM boards (C3) drop from 160 to 80 MHz
// instead of staying at full speed.
constexpr int waitMhz(const bool hasPsram, const bool hostRunsWaveform, const Now& now) {
  if (now.wifi) return 0;
  if (hostRunsWaveform && now.refreshPending) return 0;
  if (now.bleRadio) return BUS_CLOCK_FLOOR_MHZ;
  return lowMhz(hasPsram);
}

constexpr bool mayLower(const int mhz, const bool hostRunsWaveform, const Now& now) {
  if (now.wifi) return false;
  if (now.bleRadio && !keepsBusClock(mhz)) return false;
  return !(hostRunsWaveform && now.refreshPending);
}

}  // namespace IdleClock
