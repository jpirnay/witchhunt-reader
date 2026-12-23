#pragma once

#include <cstdint>

// How many post-sync passes the UC8253 X3 driver is asked for before a displayBuffer() / refreshDisplay(); 0 asks
// for nothing, and the refresh runs the mode it was given.
//
// A HALF is the plain `_half`: a displayBuffer() HALF took 686-709 ms on the X3, its waveform 432-461 ms, against
// 2177-2198 ms for the full sync (`_full`, a `_normal` pass, a `_fast` settle; 2026-12-02). The user's Refresh test on
// 2026-12-01 showed the plain `_half` clears FAST residue, so the sync is spent only where it is asked for: sleep
// screens and Screen Repair (GfxRenderer::requestPanelSync()).
//
// A HALF that is the first refresh since begin() keeps one pass. The driver full-syncs that refresh anyway, and a
// non-seamless begin() requests the sync with no pass (HalDisplay::begin), which would drop the pass the boot
// splash's displayBuffer() HALF got before; a Dark Mode wake also ships its page through displayBuffer(). The
// light-mode wake starts its page with triggerDisplay(), which never comes here: its pass is the driver's own initial
// sync. Design: docs/superpowers/specs/2026-12-02-refresh-policy-design.md, 6.4.
//
// `everyHalf` (the Thorough full refresh setting) gives every such HALF the full sync and one pass, as up to 2.55. On
// one reporter's X3 (#1180) the plain `_half` left whites darkening and mottling that only the full sync cleared. On
// the owner's X3, at 20 C from a rested panel, ten plain `_half` refreshes moved the panel's measured VCOM by 6 steps
// (0.3 V) and thirty full syncs by none (2026-12-23). The reader's pages ship through the trigger paths, which never
// come here, so its cleans stay the plain `_half`, as in 2.55.
namespace HalfSettlePlan {

constexpr uint8_t halfSettlePasses(const bool isHalf, const bool firstSinceBegin, const bool everyHalf,
                                   const uint8_t requested) {
  const uint8_t own = (isHalf && (firstSinceBegin || everyHalf)) ? 1 : 0;
  return requested > own ? requested : own;
}

}  // namespace HalfSettlePlan
