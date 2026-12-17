#pragma once

#include <cstdint>

/// The order a boot reached its phases in. The enum's order is the usual one, but a phase can come at another point:
/// the wake gate is decided while the hardware starts or after it, and the USB log opens when the host has had its
/// time. A cost is the distance to the phase before it, so whoever lists costs lists the phases by their stamps.
///
/// Pure, and apart from BootDiagnostics.h for the host tests.
namespace BootDiag {

/// Writes the phases whose bit is set in `reached` to `order`, by their stamps; equal stamps keep the enum's order.
/// Returns how many there are. `order` holds `count` entries.
inline uint8_t orderPhases(const uint16_t* stampMs, const uint16_t reached, const uint8_t count, uint8_t* order) {
  uint8_t used = 0;
  for (uint8_t phase = 0; phase < count; phase++) {
    if ((reached & (1u << phase)) == 0) continue;
    uint8_t at = used++;
    for (; at > 0 && stampMs[order[at - 1]] > stampMs[phase]; at--) order[at] = order[at - 1];
    order[at] = phase;
  }
  return used;
}

}  // namespace BootDiag
