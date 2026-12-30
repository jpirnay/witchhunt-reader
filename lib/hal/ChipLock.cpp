#include "ChipLock.h"

#include <esp_efuse.h>
#include <esp_efuse_table.h>
#include <sdkconfig.h>

ChipLock ChipLock::read() {
  ChipLock lock;
  lock.usbSerial = esp_efuse_read_field_bit(ESP_EFUSE_DIS_USB_SERIAL_JTAG);
#if CONFIG_IDF_TARGET_ESP32S3
  lock.usbOtg = esp_efuse_read_field_bit(ESP_EFUSE_DIS_USB_OTG);
#endif
  lock.usbFlashing = esp_efuse_read_field_bit(ESP_EFUSE_DIS_USB_SERIAL_JTAG_DOWNLOAD_MODE);
  lock.flashing = esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE);
  lock.secureDownload = esp_efuse_read_field_bit(ESP_EFUSE_ENABLE_SECURITY_DOWNLOAD);
  lock.secureBoot = esp_efuse_read_field_bit(ESP_EFUSE_SECURE_BOOT_EN);
  // On with an odd number of the counter's bits burned.
  size_t burned = 0;
  lock.flashEncryption = esp_efuse_read_field_cnt(ESP_EFUSE_SPI_BOOT_CRYPT_CNT, &burned) == ESP_OK && burned % 2 == 1;
  return lock;
}
