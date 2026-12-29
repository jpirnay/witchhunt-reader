#pragma once
// Host stand-in for the SDK's XteinkDetect.h. The made-up board is no Xteink one, so nothing here is called.
#include <cstdint>

namespace freeink {
enum class XteinkVerdict : uint8_t { X4Confirmed, X3Confirmed, Inconclusive };
inline XteinkVerdict detectXteinkVerdict(uint8_t*, uint8_t*) { return XteinkVerdict::Inconclusive; }
inline void applyXteinkDisplayController() {}
}  // namespace freeink
