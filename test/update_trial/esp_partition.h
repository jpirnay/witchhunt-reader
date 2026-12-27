#pragma once
// The boot record (`otadata`, two sectors) and two app slots for the update tests, with NOR semantics: an erase sets a
// sector to 0xFF, a write only clears bits. BootModel.h starts the "reader" from it.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_NOT_FOUND 0x105

typedef enum { ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_TYPE_DATA = 1 } esp_partition_type_t;
typedef enum {
  ESP_PARTITION_SUBTYPE_DATA_OTA = 0x00,
  ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10,
  ESP_PARTITION_SUBTYPE_APP_OTA_1 = 0x11,
} esp_partition_subtype_t;

typedef struct {
  esp_partition_type_t type;
  esp_partition_subtype_t subtype;
  uint32_t address;
  uint32_t size;
  char label[17];
} esp_partition_t;

namespace fake_flash {

constexpr size_t kSector = 4096;

struct Chip {
  esp_partition_t otadata{ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, 0xE000, 2 * kSector, "otadata"};
  esp_partition_t app[2] = {{ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0x10000, 0x640000, "app0"},
                            {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, 0x650000, 0x640000, "app1"}};
  std::vector<uint8_t> record = std::vector<uint8_t>(2 * kSector, 0xFF);
  int running = 0;
  int appCount = 2;                  // 1: only slot 0 exists (Onyx's own table on the BOOX Picco)
  bool damaged[2] = {false, false};  // the bootloader finds no valid app in the slot
  int erases = 0;
  int writes = 0;
  bool writesFail = false;
  int freeMapPages = 2;  // of the flash MMU's 64 KB pages: what a reader's font leaves on a C3
};

inline Chip& chip() {
  static Chip c;
  return c;
}

}  // namespace fake_flash

inline const esp_partition_t* esp_partition_find_first(const esp_partition_type_t type,
                                                       const esp_partition_subtype_t subtype, const char*) {
  fake_flash::Chip& c = fake_flash::chip();
  return type == c.otadata.type && subtype == c.otadata.subtype ? &c.otadata : nullptr;
}

inline esp_err_t esp_partition_read(const esp_partition_t*, const size_t offset, void* dst, const size_t len) {
  const fake_flash::Chip& c = fake_flash::chip();
  if (offset + len > c.record.size()) return ESP_FAIL;
  memcpy(dst, c.record.data() + offset, len);
  return ESP_OK;
}

inline esp_err_t esp_partition_write(const esp_partition_t*, const size_t offset, const void* src, const size_t len) {
  fake_flash::Chip& c = fake_flash::chip();
  if (c.writesFail || offset + len > c.record.size()) return ESP_FAIL;
  const auto* in = static_cast<const uint8_t*>(src);
  for (size_t i = 0; i < len; ++i) c.record[offset + i] &= in[i];
  ++c.writes;
  return ESP_OK;
}

inline esp_err_t esp_partition_erase_range(const esp_partition_t*, const size_t offset, const size_t len) {
  fake_flash::Chip& c = fake_flash::chip();
  if (c.writesFail || offset % fake_flash::kSector || len % fake_flash::kSector || offset + len > c.record.size()) {
    return ESP_FAIL;
  }
  memset(c.record.data() + offset, 0xFF, len);
  ++c.erases;
  return ESP_OK;
}
