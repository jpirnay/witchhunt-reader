// Ported from CrossPoint Reader #3785 (Tuan Q. Nguyen, with Justin Mitchell), scripts/s3_nimble_psram.h; its C61
// profile left out.
//
// Boards with PSRAM (BOARD_HAS_PSRAM): NimBLE's host (mbuf and HCI pools, connection and GATT structures) allocated
// from PSRAM instead of internal RAM. CrossPoint measured on an X4 Pro (13/10/2026) that the stack then takes 46,508 B
// of internal RAM instead of 68,152 B; we measured 46,568 to 46,648 B on the X4 Pro, T5S3 and Picco (2026-11-28,
// src/BleRadioPolicy.h). The controller (libbtdm) and the task stacks stay in internal RAM whatever this says.
//
// Included on the command line (-include, [ble_s3] in platformio.ini), so it lands after the prebuilt sdkconfig.h,
// which sets CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_INTERNAL; the host source is compiled with the firmware, so the change
// takes effect.
#pragma once
#include <sdkconfig.h>

#ifdef BOARD_HAS_PSRAM
#undef CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_INTERNAL
#define CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL 1
#endif

// The Arduino 4 core's NimBLE settings give the host 30 message blocks of 512 B (12 of 256 B in the Arduino 3 core),
// one L2CAP channel nothing here opens, and a host task stack of 4 KB instead of 5 KB. The figures above, and the
// remotes tried, are from the old values, so those stay.
#undef CONFIG_BT_NIMBLE_MSYS1_BLOCK_COUNT
#define CONFIG_BT_NIMBLE_MSYS1_BLOCK_COUNT 12
#undef CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT
#define CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT 12
#undef CONFIG_BT_NIMBLE_MSYS_1_BLOCK_SIZE
#define CONFIG_BT_NIMBLE_MSYS_1_BLOCK_SIZE 256
#undef CONFIG_BT_NIMBLE_L2CAP_COC_MAX_NUM
#define CONFIG_BT_NIMBLE_L2CAP_COC_MAX_NUM 0
#undef CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE
#define CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE 5120

// The prebuilt core keeps the keys of 3 remotes, the SDK lists 4 (BleKeyboardHost::kMaxBonds): pairing the fourth would
// delete the first one's keys. The C3's rebuilt core asks for 4 too ([firmware_tuned] in platformio.ini).
#undef CONFIG_BT_NIMBLE_MAX_BONDS
#define CONFIG_BT_NIMBLE_MAX_BONDS 4
