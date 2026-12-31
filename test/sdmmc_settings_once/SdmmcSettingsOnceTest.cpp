#include <gtest/gtest.h>

#include "esp_err.h"

namespace {
int widths, samplings, phases;
esp_err_t widthResult = ESP_OK;
}  // namespace

// The driver behind the wraps: it counts what reaches the hardware.
extern "C" {
esp_err_t __real_sd_host_sdmmc_controller_add_slot(void*, const void*, void*) { return ESP_OK; }
esp_err_t __real_sd_host_slot_configure(void*, const void*) { return ESP_OK; }
esp_err_t __real_sd_host_slot_set_bus_width(void*) {
  widths++;
  return widthResult;
}
esp_err_t __real_sd_host_slot_set_bus_sampling_mode(void*) {
  samplings++;
  return ESP_OK;
}
esp_err_t __real_sd_host_set_delay_phase(void*) {
  phases++;
  return ESP_OK;
}

esp_err_t __wrap_sd_host_sdmmc_controller_add_slot(void*, const void*, void*);
esp_err_t __wrap_sd_host_slot_configure(void*, const void*);
esp_err_t __wrap_sd_host_slot_set_bus_width(void*);
esp_err_t __wrap_sd_host_slot_set_bus_sampling_mode(void*);
esp_err_t __wrap_sd_host_set_delay_phase(void*);
}

namespace {

int slotA, slotB;

// What the driver does before it sends a command.
esp_err_t command(void* slot) {
  esp_err_t err = __wrap_sd_host_slot_set_bus_width(slot);
  if (err == ESP_OK) err = __wrap_sd_host_slot_set_bus_sampling_mode(slot);
  if (err == ESP_OK) err = __wrap_sd_host_set_delay_phase(slot);
  return err;
}

class SdmmcSettingsOnce : public ::testing::Test {
 protected:
  void SetUp() override {
    widthResult = ESP_OK;
    __wrap_sd_host_sdmmc_controller_add_slot(nullptr, nullptr, nullptr);
    widths = samplings = phases = 0;
  }
};

TEST_F(SdmmcSettingsOnce, WritesEachSettingForTheFirstCommandOnly) {
  for (int i = 0; i < 100; i++) EXPECT_EQ(command(&slotA), ESP_OK);
  EXPECT_EQ(widths, 1);
  EXPECT_EQ(samplings, 1);
  EXPECT_EQ(phases, 1);
}

TEST_F(SdmmcSettingsOnce, WritesThemAgainAfterTheSlotWasConfigured) {
  command(&slotA);
  __wrap_sd_host_slot_configure(&slotA, nullptr);  // the mount goes from one data line to four
  command(&slotA);
  command(&slotA);
  EXPECT_EQ(widths, 2);
  EXPECT_EQ(samplings, 2);
  EXPECT_EQ(phases, 2);
}

TEST_F(SdmmcSettingsOnce, WritesThemAgainForASlotAddedAtTheSameAddress) {
  command(&slotA);
  __wrap_sd_host_sdmmc_controller_add_slot(nullptr, nullptr,
                                           nullptr);  // the card mounted anew: the controller was reset
  command(&slotA);
  EXPECT_EQ(widths, 2);
  EXPECT_EQ(phases, 2);
}

TEST_F(SdmmcSettingsOnce, WritesThemForEachOfTwoSlots) {
  command(&slotA);
  command(&slotB);
  command(&slotA);
  EXPECT_EQ(widths, 3);
}

TEST_F(SdmmcSettingsOnce, TriesAgainAfterAnError) {
  widthResult = -1;
  EXPECT_EQ(command(&slotA), -1);
  widthResult = ESP_OK;
  EXPECT_EQ(command(&slotA), ESP_OK);
  EXPECT_EQ(command(&slotA), ESP_OK);
  EXPECT_EQ(widths, 2);
  EXPECT_EQ(phases, 1);
}

}  // namespace
