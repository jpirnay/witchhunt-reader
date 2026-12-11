// The EEGO A4's VCOM record for the simulator (flavour eego_a4; run_sim.py links stubs/<flavour>_extra.cpp).
//
// The SDK's UcVcom.cpp keeps measured VCOM readings in NVS and runs the controller's ~9 s auto-measure. VCOM changes
// how dark a refresh drives, which no model here sees, so this stands in for it as a unit with nothing recorded and
// no measurement asked for: the driver runs on its fallback (the stock value), as on a device before its first reading.
// Older SDKs have no UcVcom.h; then there is nothing to stand in for.
#if __has_include("driver/UcVcom.h")
#include "driver/UcVcom.h"

namespace freeink {
uint8_t ucMeasuredVcomDc(EpdBus&, uint8_t fallback) { return fallback; }
uint8_t ucVcomFromHistory(uint8_t fallback) { return fallback; }
bool ucVcomWantsReading() { return false; }
bool ucRecordVcomReading(EpdBus&) { return false; }
}  // namespace freeink
#endif
