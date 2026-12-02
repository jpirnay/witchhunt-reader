#pragma once

#include <cstdint>

// How many post-sync passes the UC8253 X3 driver is asked for before a displayBuffer() / refreshDisplay(); 0 asks
// for nothing, and the refresh runs the mode it was given.
//
// A HALF is the plain `_half` (433-462 ms). The full sync (`_full`, `_normal` passes, `_fast` settle) costs about
// 2.2 s, and the user's Refresh test on 2026-12-01 showed the plain `_half` clears FAST residue, so the sync is
// spent only where it is asked for: sleep screens and Screen Repair (GfxRenderer::requestPanelSync()). The first
// HALF after begin() keeps its one pass, because the driver runs a full sync there anyway and the wake and boot
// paint got that pass before. Design: docs/superpowers/specs/2026-12-02-refresh-policy-design.md, 6.4.
namespace HalfSettlePlan {

constexpr uint8_t halfSettlePasses(const bool isHalf, const bool firstSinceBegin, const uint8_t requested) {
  const uint8_t own = (isHalf && firstSinceBegin) ? 1 : 0;
  return requested > own ? requested : own;
}

}  // namespace HalfSettlePlan
