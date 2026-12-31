// The ESP32-S3's instruction cache at 32 KB instead of 16 (CP_S3_ICACHE_32KB, platformio.ini [s3]).
//
// The size is not the bootloader's to choose: the app sets it at its start (call_start_cpu0, cpu_start.c), with a ROM
// function and the size its ESP-IDF was built with, 16 KB in the prebuilt Arduino core. Three places know that size,
// and each is changed here without a core of our own:
// - the ROM call: wrapped below (scripts/s3_icache.py adds the --wrap);
// - the linker's memory.ld: the cache's second half is 0x40374000 to 0x40377FFF, where IRAM code starts otherwise. The
//   script links with a copy that starts it at 0x40378000, so everything in internal RAM moves up by 16 KB and the heap
//   has that much less;
// - the heap's table of memory: it was compiled for 16 KB and would hand out that half as IRAM, since no code is
//   there to reserve it. The reservation below keeps it out of the heap.
// Light sleep asks the chip for the cache's size (cache_tagmem_retention_setup, sleep_cpu.c).
#include <sdkconfig.h>

#if CONFIG_IDF_TARGET_ESP32S3 && CP_S3_ICACHE_32KB
#include <esp_attr.h>
#include <heap_memory_layout.h>

#include <cstdint>

#if !CONFIG_ESP32S3_INSTRUCTION_CACHE_16KB
#error "This core sets the instruction cache itself: take CP_S3_ICACHE_32KB out of platformio.ini"
#endif

namespace {
constexpr uint32_t kCacheBytes = 0x8000;
}

SOC_RESERVE_MEMORY_REGION(0x40374000, 0x40378000, icache_second_half)

extern "C" {
void __real_rom_config_instruction_cache_mode(uint32_t bytes, uint8_t ways, uint8_t lineBytes);
void __wrap_rom_config_instruction_cache_mode(uint32_t bytes, uint8_t ways, uint8_t lineBytes);
}

// Runs before .bss is cleared, with the cache about to be set anew: in IRAM, and no global data.
void IRAM_ATTR __wrap_rom_config_instruction_cache_mode(uint32_t /*bytes*/, const uint8_t ways,
                                                        const uint8_t lineBytes) {
  __real_rom_config_instruction_cache_mode(kCacheBytes, ways, lineBytes);
}
#endif
