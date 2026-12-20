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
// TEST BUILD for #1180, not for merge: every HALF through displayBuffer() / refreshDisplay() gets the full sync and one
// pass again, as up to 2.55 (`4e01d742e` made it the plain `_half`). The reporter's X3 was clean on 2.55 and mottles
// from 2.56 on. The reader's pages ship through the trigger paths, which never arm this, so its cleans stay `_half`, as
// they were in 2.55.
namespace HalfSettlePlan {

constexpr uint8_t halfSettlePasses(const bool isHalf, const bool firstSinceBegin, const uint8_t requested) {
  (void)firstSinceBegin;
  const uint8_t own = isHalf ? 1 : 0;
  return requested > own ? requested : own;
}

}  // namespace HalfSettlePlan
