#pragma once

#include <cstdint>

// What keeps the idle loop from halting the chip (HalPowerManager::lightSleep()): the decisions alone, apart from the
// HAL, so the host can test them.
namespace LightSleepGate {

// A board with a PWM front light, at the moment the loop wants to sleep.
struct FrontLight {
  bool pwm;              // the chip drives the light itself (an LED driver on the I2C bus shines on by itself)
  bool lit;              // it is on now
  bool litThroughSleep;  // its clock and pads survive light sleep (HalFrontlight::litThroughLightSleep())
  bool hasTouch;         // a touch panel is the board's input
  bool touchWakes;       // and its data-ready line can wake the chip (HalGPIO::touchCanWakeChip())
};

// Light sleep stops a PWM whose clock it stops, so a lit light would flicker slice by slice; and a controller that is
// polled for its latest frame loses a tap shorter than a slice unless the tap itself wakes the chip.
constexpr bool frontLightAllows(const FrontLight& light) {
  if (!light.pwm) return true;
  if (light.lit && !light.litThroughSleep) return false;
  return !light.hasTouch || light.touchWakes;
}

enum class PanelHold : uint8_t {
  None,
  RenderLock,      // a HalPowerManager::Lock is held: a render pass, or work of its kind, is under way
  RefreshPending,  // a display driver started a refresh that nothing has finished yet (HalDisplay::isRefreshPending)
  PanelOn,         // the chip itself scans the panel, which may still have its voltages (HalDisplay::panelNeedsChip)
};

// A refresh that is pending has its waveform on the panel, or its finish still to come: the wait for BUSY, the power
// off, the gray a single push still owes. Halted under it, the chip loses a BUSY edge a finish waits for by interrupt
// (EpdBus::waitRefreshComplete(), which then sits out a 30 s timeout), and a panel that asked to be powered off stays
// powered for as long as the device idles.
//
// A panel without a controller of its own (the T5S3's) also needs the chip between refreshes: for the half second of
// frames at 0 V after one, and to switch its supply off when that has been kept up for the next. A halt in the middle
// of a frame would leave one row driven for as long as it lasts.
//
// A Lock outranks both: a pass that holds one finishes its own refresh, and LightSleepStats::rejLock keeps its meaning.
constexpr PanelHold panelHold(const bool lockHeld, const bool refreshPending, const bool panelNeedsChip) {
  if (lockHeld) return PanelHold::RenderLock;
  if (refreshPending) return PanelHold::RefreshPending;
  if (panelNeedsChip) return PanelHold::PanelOn;
  return PanelHold::None;
}

}  // namespace LightSleepGate
