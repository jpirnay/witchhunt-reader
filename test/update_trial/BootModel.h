#pragma once
// A reader's starts and stops, over the boot record in esp_partition.h: which app slot ESP-IDF's bootloader picks
// (bootloader_utility_get_selected_boot_partition() with CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE, ESP-IDF 5.5) and what
// each kind of stop does to the record.

#include <cstdint>

#include "esp_ota_ops.h"
#include "esp_system.h"
#include "network/OtaBootSwitch.h"

namespace boot_model {

constexpr uint32_t kNew = 0;
constexpr uint32_t kPendingVerify = 1;
constexpr uint32_t kValid = 2;
constexpr uint32_t kInvalid = 3;
constexpr uint32_t kAborted = 4;
constexpr uint32_t kUndefined = 0xFFFFFFFFu;

ota_boot::SelectEntry entry(int slot);
void setEntry(int slot, uint32_t seq, uint32_t state);

// A reader flashed over USB: both slots hold firmware, slot 0 runs, no update has ever been made.
void factoryFresh();

// Power applied, or any reset but a wake from deep sleep: the bootloader reads the record. Returns the slot it starts.
int coldStart();
// A wake from deep sleep: the slot that slept, and the record is not looked at.
int wakeFromDeepSleep();
// ESP.restart(): the shutdown handlers run, then a cold start.
int plannedRestart();
// A panic, a watchdog reset or the Reset button: no handler runs.
int crash();

// The handlers now registered.
int shutdownHandlers();
// esp_register_shutdown_handler() answers that its table is full.
void setNoRoomForHandlers(bool full);

}  // namespace boot_model
