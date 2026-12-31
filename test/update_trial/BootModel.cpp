#include "BootModel.h"

#include <vector>

namespace {

std::vector<shutdown_handler_t> handlers;
bool handlersFull = false;

size_t offsetOf(const int slot) { return static_cast<size_t>(slot) * fake_flash::kSector; }

// bootloader_common_ota_select_invalid()
bool unusable(const ota_boot::SelectEntry& e) {
  return e.ota_seq == 0xFFFFFFFFu || e.ota_state == boot_model::kInvalid || e.ota_state == boot_model::kAborted;
}

bool selectable(const ota_boot::SelectEntry& e) { return !unusable(e) && e.crc == ota_boot::computeSeqCrc(e.ota_seq); }

// bootloader_common_get_active_otadata()
int activeSlot() {
  const ota_boot::SelectEntry a = boot_model::entry(0);
  const ota_boot::SelectEntry b = boot_model::entry(1);
  if (selectable(a) && selectable(b)) return a.ota_seq >= b.ota_seq ? 0 : 1;
  if (selectable(a)) return 0;
  return selectable(b) ? 1 : -1;
}

void rewrite(const int slot, const ota_boot::SelectEntry& e) {
  esp_partition_erase_range(&fake_flash::chip().otadata, offsetOf(slot), fake_flash::kSector);
  esp_partition_write(&fake_flash::chip().otadata, offsetOf(slot), &e, sizeof(e));
}

}  // namespace

namespace boot_model {

ota_boot::SelectEntry entry(const int slot) {
  ota_boot::SelectEntry e;
  esp_partition_read(&fake_flash::chip().otadata, offsetOf(slot), &e, sizeof(e));
  return e;
}

void setEntry(const int slot, const uint32_t seq, const uint32_t state) {
  ota_boot::SelectEntry e;
  memset(&e, 0xFF, sizeof(e));
  e.ota_seq = seq;
  e.ota_state = state;
  e.crc = ota_boot::computeSeqCrc(seq);
  rewrite(slot, e);
}

void factoryFresh() {
  fake_flash::chip() = fake_flash::Chip{};
  handlers.clear();
  handlersFull = false;
}

int coldStart() {
  handlers.clear();
  for (int i = 0; i < 2; ++i) {
    ota_boot::SelectEntry e = entry(i);
    if (e.ota_state == kPendingVerify) {
      e.ota_state = kAborted;
      rewrite(i, e);
    }
  }
  const int active = activeSlot();
  int slot = 0;  // no factory app in our table: slot 0
  if (active != -1) {
    ota_boot::SelectEntry e = entry(active);
    slot = static_cast<int>((e.ota_seq - 1) % static_cast<uint32_t>(fake_flash::chip().appCount));
    if (e.ota_state == kNew) {
      e.ota_state = kPendingVerify;
      rewrite(active, e);
    }
  }
  // bootloader_utility_load_boot_image(): the next slot down, then up, when this one's app does not check out
  if (fake_flash::chip().damaged[slot] && fake_flash::chip().appCount == 2) slot = 1 - slot;
  fake_flash::chip().running = slot;
  return slot;
}

int wakeFromDeepSleep() {
  handlers.clear();
  return fake_flash::chip().running;
}

int plannedRestart() {
  for (auto it = handlers.rbegin(); it != handlers.rend(); ++it) (*it)();
  return coldStart();
}

int crash() { return coldStart(); }

int shutdownHandlers() { return static_cast<int>(handlers.size()); }

void setNoRoomForHandlers(const bool full) { handlersFull = full; }

}  // namespace boot_model

const esp_partition_t* esp_ota_get_running_partition() {
  fake_flash::Chip& c = fake_flash::chip();
  return &c.app[c.running];
}

const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) {
  fake_flash::Chip& c = fake_flash::chip();
  return &c.app[c.appCount == 2 ? 1 - c.running : c.running];
}

uint8_t esp_ota_get_app_partition_count() { return static_cast<uint8_t>(fake_flash::chip().appCount); }

// As ESP-IDF 6.1 does it: read_otadata() maps the record, and says "not found" without a free page for that.
esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
  if (fake_flash::chip().freeMapPages == 0) return ESP_ERR_NOT_FOUND;
  const int active = activeSlot();
  if (active == -1) return ESP_FAIL;
  ota_boot::SelectEntry e = boot_model::entry(active);
  if (e.ota_state == boot_model::kValid) return ESP_OK;
  e.ota_state = boot_model::kValid;
  rewrite(active, e);
  return boot_model::entry(active).ota_state == boot_model::kValid ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_register_shutdown_handler(const shutdown_handler_t handler) {
  if (handlersFull) return ESP_ERR_NO_MEM;
  handlers.push_back(handler);
  return ESP_OK;
}

esp_err_t esp_unregister_shutdown_handler(const shutdown_handler_t handler) {
  for (auto it = handlers.begin(); it != handlers.end(); ++it) {
    if (*it != handler) continue;
    handlers.erase(it);
    return ESP_OK;
  }
  return ESP_FAIL;
}
