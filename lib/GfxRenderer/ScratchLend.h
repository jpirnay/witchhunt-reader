#pragma once

#include <BuildArena.h>

#include <cstddef>
#include <cstdint>
#include <optional>

#include "GfxRenderer.h"

// The secondary framebuffer lent as a bump arena for a scope, saying what the host keeps meanwhile, so that the display
// keeps track of the frame on the glass through the lend (HalDisplay::lendScratch, Witch Reader #1067). arena() is
// nullptr when there is nothing to lend: no secondary, or it is lent already. The block never enters the heap, so
// giving it back cannot fail. It goes back with the scope, or at giveBack(), seeded from the framebuffer as it is then:
// the lend ends before a frame drawn meanwhile is displayed, never after.
//  - Keeps::PageStaysOnGlass: the frame on the glass stays there, and nothing draws into the framebuffer while the
//    block is out. Where the secondary holds that frame, the display lends the older one and keeps the frame on the
//    glass as the framebuffer: no copy, and getFrameBuffer() moves. The return then seeds the secondary with the frame
//    on the glass and says so (WriteBufferHolds::DisplayedFrame), so the display knows it again: the next FAST diffs
//    against it, the gray pass's cleanup restores it, the one-pass mask takes it, and an overlay drawn over it starts
//    from it. Where the secondary no longer holds it (a lend has come back since), the lend is FrameBeingDrawn's and
//    the word changes nothing.
//  - Keeps::FrameBeingDrawn: the framebuffer holds a frame being drawn or staged (a pre-rendered page), and keeps it.
// Either way the display writes the frame on the glass into the controller's previous-frame plane first where a FAST
// reads that plane and it does not hold the frame (never with RAM ping-pong on): callers seed nothing. On the PSRAM
// boards the block is the arena, which moves no frame.
class ScratchLend {
 public:
  enum class Keeps : uint8_t { PageStaysOnGlass, FrameBeingDrawn };

  // With a `holder`, a build that has the buffer already: the arena is what it leaves free, and nothing is given back.
  ScratchLend(GfxRenderer& renderer, const Keeps keeps, BuildArena* holder = nullptr)
      : renderer_(renderer), holder_(holder), keeps_(keeps) {
    size_t size = 0;
    uint8_t* const block =
        holder_ ? holder_->freeTail(&size)
                : renderer_.lendScratch(keeps == Keeps::PageStaysOnGlass ? HalDisplay::LendKeeps::DisplayedFrame
                                                                         : HalDisplay::LendKeeps::WriteBuffer,
                                        &size);
    if (block) arena_.emplace(block, size);
  }
  ~ScratchLend() { giveBack(); }
  ScratchLend(const ScratchLend&) = delete;
  ScratchLend& operator=(const ScratchLend&) = delete;

  BuildArena* arena() { return arena_ ? &*arena_ : nullptr; }
  void giveBack() {
    if (!arena_) return;
    arena_.reset();
    if (!holder_) {
      renderer_.endScratchLend(keeps_ == Keeps::PageStaysOnGlass ? HalDisplay::WriteBufferHolds::DisplayedFrame
                                                                 : HalDisplay::WriteBufferHolds::Unknown);
    }
  }

 private:
  GfxRenderer& renderer_;
  BuildArena* holder_;
  Keeps keeps_;
  std::optional<BuildArena> arena_;
};
