#pragma once

// The C3's Bluetooth LE heap: a private multi_heap in the secondary framebuffer, which the radio's owner
// (src/BleRadio.cpp) holds as a standing lend (HalDisplay::lendSecondaryBufferStanding) while the radio is up. The C3
// has no PSRAM, and beside the reader its heap has no room for the radio: the controller and NimBLE together take about
// 34 KB, measured on the X3 (docs/future_work/ble-keyboards.md, E2).
//
// While the pool captures, the controller's allocations (its OSI table, patched when the controller registers it) and
// NimBLE's (nimble_platform_mem_*, linked through -Wl,--wrap) are served from it. C++ objects (NimBLE-Arduino's, the
// SDK's), task stacks and FreeRTOS queues stay on the general heap, about 20 KB. Every free goes back to where its
// block came from, captured or not.
//
// Only in builds with [ble_c3] (platformio.ini), which sets CP_BLE_FRAMEBUFFER_POOL and the --wrap flags together.

#include <cstddef>
#include <cstdint>

#ifndef CP_BLE_FRAMEBUFFER_POOL
#define CP_BLE_FRAMEBUFFER_POOL 0
#endif

namespace HalBlePool {

inline constexpr bool kBuilt = CP_BLE_FRAMEBUFFER_POOL != 0;

#if CP_BLE_FRAMEBUFFER_POOL
// Registers the heap in `block` and serves the radio's allocations from it. False when one is attached already or the
// block holds no heap.
bool attach(uint8_t* block, size_t size);
// New allocations go to the general heap again; frees still find their block. Before the radio's end() returns its
// memory, or after it.
void stopCapture();
// The heap is empty again and forgets the block, which may then go back to the display. False (and still attached)
// while anything is allocated in it: the block is still someone's memory.
bool detach();
bool attached();
size_t usedBytes();
size_t peakBytes();
// Allocations that went to the general heap while capturing: the pool was full.
uint32_t spills();
// The controller's table was routed here when it registered: its magic and version matched IDF 5.5.5's. Without it the
// controller allocates from the general heap, which has no room for it beside the reader.
bool osiPatched();
#else
inline bool attach(uint8_t*, size_t) { return false; }
inline void stopCapture() {}
inline bool detach() { return true; }
inline bool attached() { return false; }
inline size_t usedBytes() { return 0; }
inline size_t peakBytes() { return 0; }
inline uint32_t spills() { return 0; }
inline bool osiPatched() { return false; }
#endif

}  // namespace HalBlePool
