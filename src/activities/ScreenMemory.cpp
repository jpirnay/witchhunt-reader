#include "ScreenMemory.h"

#include <I18n.h>
#include <Logging.h>
#include <esp_heap_caps.h>

#include <new>

#include "SerialTestApi.h"
#include "util/ToggleNotice.h"

void* ScreenMemory::operator new(const size_t size) noexcept {
#if SERIAL_TEST_API
  void* const screen = SerialTestApi::takeScreenRefusal() ? nullptr : ::operator new(size, std::nothrow);
#else
  void* const screen = ::operator new(size, std::nothrow);
#endif
  if (screen) return screen;
  LOG_ERR("ACT", "No room for a screen of %u bytes: %u free, largest block %u", static_cast<unsigned>(size),
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  // Until a press, and over another screen too: one that was only on the way to this one leaves next.
  ToggleNotice::showMessage(tr(STR_DICT_LOW_MEMORY), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/false);
  return nullptr;
}

void ScreenMemory::operator delete(void* const screen) noexcept { ::operator delete(screen); }
