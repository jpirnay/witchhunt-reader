#include "OtaBootSwitch.h"

#include <Logging.h>
#include <esp_ota_ops.h>
#include <esp_rom_crc.h>
#include <spi_flash_mmap.h>
#include <string.h>

namespace ota_boot {

uint32_t computeSeqCrc(uint32_t seq) {
  return esp_rom_crc32_le(UINT32_MAX, reinterpret_cast<const uint8_t*>(&seq), kOtaSeqCrcLen);
}

const esp_partition_t* idleAppPartition() {
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (next == nullptr || (running != nullptr && next->address == running->address)) return nullptr;
  return next;
}

bool readRecord(Record& record) {
  record = Record{};
  const esp_partition_t* otadata =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (!otadata) {
    LOG_ERR("BOOT", "otadata partition not found");
    return false;
  }
  if (otadata->size < 2 * SPI_FLASH_SEC_SIZE) {
    LOG_ERR("BOOT", "otadata too small: %u", static_cast<unsigned>(otadata->size));
    return false;
  }

  SelectEntry* const slots = record.entries;
  if (esp_partition_read(otadata, entryOffset(0), &slots[0], sizeof(SelectEntry)) != ESP_OK ||
      esp_partition_read(otadata, entryOffset(1), &slots[1], sizeof(SelectEntry)) != ESP_OK) {
    LOG_ERR("BOOT", "otadata read failed");
    return false;
  }
  record.otadata = otadata;

  // Pick the slot with valid CRC and highest seq, ignoring INVALID/ABORTED.
  for (int i = 0; i < 2; ++i) {
    if (slots[i].ota_seq == 0xFFFFFFFFu) continue;
    if (slots[i].crc != computeSeqCrc(slots[i].ota_seq)) continue;
    if (slots[i].ota_state == kOtaImgInvalid || slots[i].ota_state == kOtaImgAborted) continue;
    if (record.active < 0 || slots[i].ota_seq > slots[record.active].ota_seq) record.active = i;
  }
  return true;
}

bool names(const SelectEntry& entry, const esp_partition_t* app) {
  if (app == nullptr || entry.ota_seq == 0xFFFFFFFFu || entry.crc != computeSeqCrc(entry.ota_seq)) return false;
  const uint32_t slots = esp_ota_get_app_partition_count();
  const uint32_t slot = static_cast<uint32_t>(app->subtype) - static_cast<uint32_t>(ESP_PARTITION_SUBTYPE_APP_OTA_0);
  return slots != 0 && slot < slots && (entry.ota_seq - 1u) % slots == slot;
}

bool writeEntry(const Record& record, const int slot) {
  static_assert(entryOffset(1) == SPI_FLASH_SEC_SIZE);
  const size_t offset = entryOffset(slot);
  if (esp_partition_erase_range(record.otadata, offset, SPI_FLASH_SEC_SIZE) != ESP_OK) {
    LOG_ERR("BOOT", "otadata erase failed (slot=%d)", slot);
    return false;
  }
  if (esp_partition_write(record.otadata, offset, &record.entries[slot], sizeof(SelectEntry)) != ESP_OK) {
    LOG_ERR("BOOT", "otadata write failed (slot=%d)", slot);
    return false;
  }
  return true;
}

bool switchTo(const esp_partition_t* dest) {
  if (!dest) return false;

  Record record;
  if (!readRecord(record)) return false;
  const int activeIdx = record.active;
  const uint32_t activeSeq = activeIdx < 0 ? 0 : record.entries[activeIdx].ota_seq;
  LOG_INF("BOOT", "otadata: active slot=%d seq=%u", activeIdx, static_cast<unsigned>(activeSeq));

  // ota_seq encoding: (seq - 1) % NUM_OTA_PARTITIONS picks the partition.
  const uint32_t destOtaIdx =
      static_cast<uint32_t>(dest->subtype) - static_cast<uint32_t>(ESP_PARTITION_SUBTYPE_APP_OTA_0);
  if (destOtaIdx > 15) {
    LOG_ERR("BOOT", "dest is not an OTA app partition (subtype=0x%02X)", dest->subtype);
    return false;
  }

  // Find smallest seq > activeSeq such that (seq-1) % 2 == destOtaIdx,
  // assuming 2 OTA partitions (matches our partitions.csv with ota_0 + ota_1).
  uint32_t newSeq = activeSeq + 1;
  while (((newSeq - 1u) % 2u) != (destOtaIdx % 2u)) ++newSeq;

  // Write to the OTHER slot (so the bootloader sees a higher seq there).
  const int targetSlot = (activeIdx == 0) ? 1 : 0;
  SelectEntry& next = record.entries[targetSlot];
  next.ota_seq = newSeq;
  memset(next.seq_label, 0xFF, sizeof(next.seq_label));
  next.ota_state = kOtaImgNew;
  next.crc = computeSeqCrc(next.ota_seq);

  if (!writeEntry(record, targetSlot)) return false;

  LOG_INF("BOOT", "otadata: wrote slot=%d seq=%u crc=0x%08x -> %s", targetSlot, static_cast<unsigned>(newSeq),
          static_cast<unsigned>(next.crc), dest->label);
  return true;
}

}  // namespace ota_boot
