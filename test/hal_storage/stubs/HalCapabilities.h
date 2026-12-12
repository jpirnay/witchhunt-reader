// Host stand-in for lib/hal/HalCapabilities.h, whose predicates read board profile fields the stub
// BoardConfig.h does not carry. Only what HalStorage.cpp asks in a C3 build, written as there over the stub's fields.
#pragma once
#include <BoardConfig.h>

namespace HalCapabilities {
inline bool sdUsesSpi() { return BoardConfig::ACTIVE.sdmmc.busWidth == 0; }
inline bool cardSharesPanelBus() { return sdUsesSpi() && !BoardConfig::ACTIVE.sd.separateSpi; }
}  // namespace HalCapabilities
