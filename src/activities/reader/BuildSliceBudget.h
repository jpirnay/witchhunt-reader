#pragma once

#include <cstdint>

// Per-slice time budget for a Background-B parse step. Conservative start (handoff plan
// suggests 30–50 ms); tune from the DEBUG_BACKGROUND_WORK serial counters.
constexpr uint32_t BG_BUILD_BUDGET_MS = 40;
