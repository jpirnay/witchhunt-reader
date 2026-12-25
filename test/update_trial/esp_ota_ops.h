#pragma once
// ESP-IDF's OTA calls as the update code makes them, over the boot record in this directory's esp_partition.h.
#include "esp_partition.h"

const esp_partition_t* esp_ota_get_running_partition();
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t* start);
uint8_t esp_ota_get_app_partition_count();
esp_err_t esp_ota_mark_app_valid_cancel_rollback();
