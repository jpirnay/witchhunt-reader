// ESP-IDF 6 writes an SDMMC slot's bus width, sampling mode and clock phase to the hardware again before every command,
// and with four data lines it also sets up D3's pin anew each time (esp_driver_sdmmc,
// sd_host_slot_sdmmc_do_transaction()). ESP-IDF 5.5 wrote them when they changed. Every read of the card is at least
// two commands, and these settings cost 27 us of each on the Picco: a file read from end to end took 12 % longer
// (2026-12-31).
//
// The linker sends the driver's calls here (-Wl,--wrap in platformio.ini). A setting goes to the hardware when a slot
// was added or configured since it was last written, and else the call has nothing to do. The driver makes these calls
// one at a time, under its own mutex; the settings change while a card is mounted, by the task that mounts it.
#include <BoardConfig.h>
#include <esp_err.h>

#if FREEINK_SD_SDMMC

#include <atomic>
#include <cstdint>

namespace {

std::atomic<uint32_t> changes{1};

using Write = esp_err_t (*)(void* slot);

// The slot the hardware last got a setting for, and the count of changes it was up to date with.
struct Written {
  uint32_t change = 0;
  void* slot = nullptr;
};

esp_err_t writeOnce(Written& written, const Write write, void* slot) {
  const Written wanted{changes.load(), slot};
  if (written.change == wanted.change && written.slot == slot) return ESP_OK;
  const esp_err_t err = write(slot);
  if (err == ESP_OK) written = wanted;
  return err;
}

}  // namespace

extern "C" {

esp_err_t __real_sd_host_sdmmc_controller_add_slot(void* controller, const void* config, void* slotOut);
esp_err_t __real_sd_host_slot_configure(void* slot, const void* config);
esp_err_t __real_sd_host_slot_set_bus_width(void* slot);
esp_err_t __real_sd_host_slot_set_bus_sampling_mode(void* slot);
esp_err_t __real_sd_host_set_delay_phase(void* slot);

esp_err_t __wrap_sd_host_sdmmc_controller_add_slot(void* controller, const void* config, void* slotOut) {
  const esp_err_t err = __real_sd_host_sdmmc_controller_add_slot(controller, config, slotOut);
  changes++;
  return err;
}

esp_err_t __wrap_sd_host_slot_configure(void* slot, const void* config) {
  const esp_err_t err = __real_sd_host_slot_configure(slot, config);
  changes++;
  return err;
}

esp_err_t __wrap_sd_host_slot_set_bus_width(void* slot) {
  static Written written;
  return writeOnce(written, __real_sd_host_slot_set_bus_width, slot);
}

esp_err_t __wrap_sd_host_slot_set_bus_sampling_mode(void* slot) {
  static Written written;
  return writeOnce(written, __real_sd_host_slot_set_bus_sampling_mode, slot);
}

esp_err_t __wrap_sd_host_set_delay_phase(void* slot) {
  static Written written;
  return writeOnce(written, __real_sd_host_set_delay_phase, slot);
}

}  // extern "C"

#endif  // FREEINK_SD_SDMMC
