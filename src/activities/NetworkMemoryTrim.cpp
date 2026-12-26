#include "NetworkMemoryTrim.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <Logging.h>
#include <esp_heap_caps.h>

#include <optional>

#include "SdCardFontGlobals.h"
#include "activities/Activity.h"  // and ActivityManager, which needs the complete Activity
#include "activities/RenderLock.h"

void trimMemoryForNetworkSession(const GfxRenderer& renderer, const char* logTag) {
  // The render task draws from what goes here, and most callers have just asked it for a "Loading" screen. It takes
  // turns with this task on every board, wherever this one waits or its time slice ends.
  std::optional<RenderLock> lock;
  if (!RenderLock::heldByCurrentTask()) lock.emplace();

  renderer.releaseGlyphCaches();
  // A standing lend (the C3's radio heap) is asked back by its holder, which stops what lives in the block first; the
  // return below never ends one (HalDisplay::lendSecondaryBufferStanding).
  if (!renderer.reclaimSecondaryBuffer()) LOG_ERR(logTag, "The standing lend was not given back: no trim");
  // Reclaim the buffer first if the reader lent it out for a background page build. A lent
  // buffer reports hasSecondaryBuffer() == false, so without this the trim below would quietly
  // do nothing AND the later releaseFrameBuffers() would bail out on _secondaryLent — leaving
  // ~52 KB held for the whole session by the one code path that exists to free it. Returns
  // false and costs nothing when nothing is lent, which is the normal case.
  if (renderer.returnSecondaryBuffer()) {
    LOG_DBG(logTag, "Reclaimed a lent secondary framebuffer before trimming");
  }

  if (renderer.hasSecondaryBuffer()) {
    // Seed the controller baseline while frameBufferActive is still valid.
    renderer.syncRedRamFromFrameBuffer();
    if (renderer.releaseSecondaryBuffer()) {
      LOG_DBG(logTag, "Released secondary framebuffer before network session (~52 KB contiguous)");
      renderer.setSingleBufferFastDiff(true);
    }
  }
}

void releaseMemoryForDownload(const GfxRenderer& renderer, const char* logTag) {
  const size_t freeBefore = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
  const size_t largestBefore = heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT);
  trimMemoryForNetworkSession(renderer, logTag);
  // Where a Wi-Fi session can end without a restart, the screens below come back in this boot, so their rows stay, and
  // so does a buried reader's SD font. Nothing would rebuild them; whether the heap left is enough is what
  // wifi_session::end() measures at the exit.
  if (!HalCapabilities::restartsAfterWifiSession()) {
    LOG_DBG(logTag, "Kept the screens below for the download: free %u B, largest block %u B",
            static_cast<unsigned>(freeBefore), static_cast<unsigned>(largestBefore));
    return;
  }
  // A loaded SD font: intervals, kern and ligature tables, up to ~60 KB. Usually already gone,
  // since leaving the reader unloads it. Under the lock for the same reason as the trim above.
  int buried = 0;
  {
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    unloadSdFontIfLoaded();
    buried = activityManager.releaseBuriedActivityState();
  }
  LOG_DBG(logTag, "Released for download (%d buried screen(s)): free %u -> %u B, largest block %u -> %u B", buried,
          static_cast<unsigned>(freeBefore), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DEFAULT)),
          static_cast<unsigned>(largestBefore),
          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT)));
}
