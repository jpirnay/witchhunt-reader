#pragma once
// TEMPORARY, branch perf/decoder-timing-probe (a draft PR that is never merged): cycle accumulators
// that split an image decode into its parts on the device (decoder review, 2026-11-30, item 4).

#include <cstdint>

#if defined(ESP_PLATFORM)
#include <esp_cpu.h>
inline uint32_t probeCycles() { return static_cast<uint32_t>(esp_cpu_get_cycle_count()); }
#else
inline uint32_t probeCycles() { return 0; }
#endif

namespace decode_probe {

struct Acc {
  uint64_t cycles = 0;
  uint32_t calls = 0;
};

// JPEG: TJpgDec's input and output callbacks, the dither-band flush, PixelCache's SD writes.
inline Acc gInput;
inline Acc gOutput;
inline Acc gFlush;
inline Acc gCacheIo;
// PNG: inflate (InflateReader reads inside decodeFilteredRow), and the decoder's whole row (inflate + unfilter +
// convert).
inline Acc gInflate;
inline Acc gPngRow;

inline void resetAll() { gInput = gOutput = gFlush = gCacheIo = gInflate = gPngRow = Acc{}; }

inline unsigned long kcyc(const Acc& a) { return static_cast<unsigned long>(a.cycles / 1000U); }

struct Scope {
  Acc& acc;
  uint32_t t0;
  explicit Scope(Acc& a) : acc(a), t0(probeCycles()) {}
  ~Scope() {
    acc.cycles += static_cast<uint32_t>(probeCycles() - t0);
    ++acc.calls;
  }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
};

}  // namespace decode_probe
