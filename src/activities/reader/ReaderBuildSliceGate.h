#pragma once

#include "InputFirst.h"

// Whether a reader's build slice may start on the loop task: the decision of ReaderBuildSlice.h, apart from the
// render lock, the panel and the buttons that feed it, so the host can test it.
namespace ReaderBuildSlice {

// lockBusy: the render lock is held (a render pass), or the try-take of it failed. refreshWaits:
// BuildDuringRefresh::sliceWaits(), read with the lock held. Input first (InputFirst.h) decides the rest.
constexpr bool mayStart(const bool lockBusy, const bool refreshWaits, const InputFirst::Work work,
                        const InputFirst::Press& press) {
  return !lockBusy && !refreshWaits && InputFirst::mayRunSlice(work, press);
}

// The loop hint (skipLoopDelay): a slice could start on the next pass, as far as the lock and the press tell. The
// refresh is not asked: it is read under the lock, which the hint does not take.
constexpr bool wouldRun(const bool lockBusy, const InputFirst::Work work, const InputFirst::Press& press) {
  return !lockBusy && InputFirst::mayRunSlice(work, press);
}

}  // namespace ReaderBuildSlice
