#pragma once
// Host stand-in for lib/hal/HalCapabilities.h, for the made-up board of BoardConfig.h beside this file.
namespace HalCapabilities {
constexpr bool hasTouch() { return true; }
constexpr bool hasAdcBattery() { return false; }
constexpr bool usbPresenceFromFuelGauge() { return false; }
constexpr bool hasButtonGatedBatteryLatch() { return false; }
}  // namespace HalCapabilities
