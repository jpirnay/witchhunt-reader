#include "HalBlePool.h"

#if CP_BLE_FRAMEBUFFER_POOL

#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <multi_heap.h>

#include <atomic>
#include <cstring>

namespace {

portMUX_TYPE poolMux = portMUX_INITIALIZER_UNLOCKED;
// Read by every free (contains()), so set before the heap is used and cleared only once it is empty.
std::atomic<uint8_t*> poolBase{nullptr};
size_t poolSize = 0;
multi_heap_handle_t poolHeap = nullptr;
size_t freeAtStart = 0;
std::atomic<bool> capturing{false};
std::atomic<size_t> peakUsed{0};
std::atomic<uint32_t> spilled{0};
std::atomic<bool> osiRouted{false};

bool contains(const void* p) {
  const uint8_t* const base = poolBase.load();
  return base != nullptr && static_cast<const uint8_t*>(p) >= base && static_cast<const uint8_t*>(p) < base + poolSize;
}

size_t used() { return poolHeap != nullptr ? freeAtStart - multi_heap_free_size(poolHeap) : 0; }

// From the pool while it captures; nullptr when it does not, or is full (counted, and the caller takes the heap).
void* take(const size_t n) {
  if (!capturing.load() || poolHeap == nullptr) return nullptr;
  void* const p = multi_heap_malloc(poolHeap, n);
  if (p == nullptr) {
    spilled.fetch_add(1);
    return nullptr;
  }
  const size_t now = used();
  if (now > peakUsed.load()) peakUsed.store(now);
  return p;
}

bool give(void* p) {
  if (p == nullptr || !contains(p)) return false;
  multi_heap_free(poolHeap, p);
  return true;
}

}  // namespace

// NimBLE's allocator (NimBLE-Arduino's porting layer), linked through -Wl,--wrap ([ble_c3] in platformio.ini).
extern "C" {
void* __real_nimble_platform_mem_malloc(size_t size);
void* __real_nimble_platform_mem_calloc(size_t n, size_t size);
void __real_nimble_platform_mem_free(void* ptr);

void* __wrap_nimble_platform_mem_malloc(const size_t size) {
  if (void* const p = take(size)) return p;
  return __real_nimble_platform_mem_malloc(size);
}

void* __wrap_nimble_platform_mem_calloc(const size_t n, const size_t size) {
  if (void* const p = take(n * size)) {
    std::memset(p, 0, n * size);
    return p;
  }
  return __real_nimble_platform_mem_calloc(n, size);
}

void __wrap_nimble_platform_mem_free(void* ptr) {
  if (!give(ptr)) __real_nimble_platform_mem_free(ptr);
}
}

namespace {

// The head of the controller's struct osi_funcs_t (IDF 5.5.5 components/bt/controller/esp32c3/bt.c): magic, version,
// 27 function pointers, then _malloc, _malloc_internal and _free. scripts/check_bt_osi.py checks the layout against the
// IDF a build compiles; the magic and version are checked again here, at the controller's registration.
constexpr uint32_t kOsiMagic = 0xFADEBEAD;
constexpr uint32_t kOsiVersion = 0x0001000B;
struct OsiHead {
  uint32_t magic;
  uint32_t version;
  void* before[27];
  void* (*mallocFn)(size_t);
  void* (*mallocInternalFn)(size_t);
  void (*freeFn)(void*);
};
static_assert(offsetof(OsiHead, mallocFn) == 8 + 27 * sizeof(void*), "osi_funcs_t layout");

void* (*osiMalloc)(size_t) = nullptr;
void* (*osiMallocInternal)(size_t) = nullptr;
void (*osiFree)(void*) = nullptr;

void* poolOsiMalloc(const size_t n) {
  if (void* const p = take(n)) return p;
  return osiMalloc(n);
}
void* poolOsiMallocInternal(const size_t n) {
  if (void* const p = take(n)) return p;
  return osiMallocInternal(n);
}
void poolOsiFree(void* p) {
  if (!give(p)) osiFree(p);
}

}  // namespace

// The controller passes its table (a heap copy, bt.c) here at every esp_bt_controller_init().
extern "C" int __real_btdm_osi_funcs_register(void* funcs);
extern "C" int __wrap_btdm_osi_funcs_register(void* funcs) {
  auto* const head = static_cast<OsiHead*>(funcs);
  if (head != nullptr && head->magic == kOsiMagic && head->version == kOsiVersion) {
    osiMalloc = head->mallocFn;
    osiMallocInternal = head->mallocInternalFn;
    osiFree = head->freeFn;
    head->mallocFn = poolOsiMalloc;
    head->mallocInternalFn = poolOsiMallocInternal;
    head->freeFn = poolOsiFree;
    osiRouted.store(true);
  } else {
    LOG_ERR("BLEPOOL", "controller table magic %08lx version %08lx: not routed to the pool",
            head ? static_cast<unsigned long>(head->magic) : 0UL,
            head ? static_cast<unsigned long>(head->version) : 0UL);
    osiRouted.store(false);
  }
  return __real_btdm_osi_funcs_register(funcs);
}

namespace HalBlePool {

bool attach(uint8_t* block, const size_t size) {
  if (block == nullptr || poolBase.load() != nullptr) return false;
  multi_heap_handle_t const heap = multi_heap_register(block, size);
  if (heap == nullptr) {
    LOG_ERR("BLEPOOL", "no heap in a %u-byte block", static_cast<unsigned>(size));
    return false;
  }
  multi_heap_set_lock(heap, &poolMux);
  poolHeap = heap;
  poolSize = size;
  freeAtStart = multi_heap_free_size(heap);
  peakUsed.store(0);
  spilled.store(0);
  poolBase.store(block);
  capturing.store(true);
  return true;
}

void stopCapture() { capturing.store(false); }

bool detach() {
  if (poolBase.load() == nullptr) return true;
  capturing.store(false);
  const size_t left = used();
  if (left != 0) {
    LOG_ERR("BLEPOOL", "%u bytes still allocated: the block stays the radio's", static_cast<unsigned>(left));
    return false;
  }
  poolBase.store(nullptr);
  poolHeap = nullptr;
  poolSize = 0;
  return true;
}

bool attached() { return poolBase.load() != nullptr; }
size_t usedBytes() { return used(); }
size_t peakBytes() { return peakUsed.load(); }
uint32_t spills() { return spilled.load(); }
bool osiPatched() { return osiRouted.load(); }

}  // namespace HalBlePool

#endif  // CP_BLE_FRAMEBUFFER_POOL
