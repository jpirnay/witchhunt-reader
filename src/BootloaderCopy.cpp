#include "BootloaderCopy.h"

#if NETWORK_TEST_API

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>
#include <esp_flash.h>

#include "network/OtaBootSwitch.h"

namespace {

constexpr const char* kFolder = "/logs";
constexpr const char* kFile = "/logs/bootloader.bin";
constexpr uint32_t kBytes = 0x9000;  // the bootloader's 32 KB from 0x0 on, and the partition table's sector at 0x8000

bool wholeCopyThere() {
  if (!Storage.exists(kFile)) return false;
  HalFile file = Storage.open(kFile);
  return file && file.fileSize() == kBytes;
}

bool copy() {
  HalFile file;
  if (!Storage.openFileForWrite("BLDR", kFile, file)) return false;
  uint8_t piece[512];
  for (uint32_t at = 0; at < kBytes; at += sizeof(piece)) {
    const esp_err_t read = esp_flash_read(nullptr, piece, at, sizeof(piece));
    if (read != ESP_OK) {
      LOG_ERR("BLDR", "Flash not read at 0x%lx: %d", static_cast<unsigned long>(at), static_cast<int>(read));
      return false;
    }
    if (file.write(piece, sizeof(piece)) != sizeof(piece)) return false;
  }
  return file.close();
}

}  // namespace

namespace bootloader_copy {

void save() {
  // On the first start after an update: 1 (pending) was written by the bootloader, which then takes the other slot
  // should this start fail. 0 (new) is as the update left it: that bootloader does not know the fallback.
  if (ota_boot::Record record; ota_boot::readRecord(record) && record.active >= 0) {
    LOG_INF("BLDR", "Boot record: state %lu (0 new, 1 pending, 2 confirmed)",
            static_cast<unsigned long>(record.entries[record.active].ota_state));
  }
  if (wholeCopyThere()) return;
  Storage.mkdir(kFolder);
  if (copy()) {
    LOG_INF("BLDR", "Bootloader and partition table copied to %s", kFile);
  } else {
    LOG_ERR("BLDR", "No copy of the bootloader: %s", kFile);
  }
}

}  // namespace bootloader_copy

#endif
