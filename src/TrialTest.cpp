#include "TrialTest.h"

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <string>

#include "UpdateTrial.h"
#include "network/OtaBootSwitch.h"

namespace trial_test {
namespace {
constexpr char kOrder[] = "/trial.txt";
constexpr char kLog[] = "/trial-log.txt";
char mode[16] = "none";
unsigned starts = 0;
}  // namespace

void early() {
  Preferences p;
  p.begin("trialtest", false);
  p.getString("mode", mode, sizeof(mode));
  starts = p.getUInt("starts", 0);
  if (update_trial::running()) p.putUInt("starts", ++starts);
  p.end();
  if (update_trial::running() && strcmp(mode, "early") == 0) abort();
}

bool cardFails() { return update_trial::running() && strcmp(mode, "nocard") == 0; }

void afterMount() {
  ota_boot::Record r;
  ota_boot::readRecord(r);
  char line[220];
  snprintf(line, sizeof(line), "slot=%s trial=%d mode=%s starts=%u reset=%d wake=%d gaveway=%d rec0=%u/%d rec1=%u/%d\n",
           esp_ota_get_running_partition()->label, update_trial::running(), mode, starts,
           static_cast<int>(esp_reset_reason()), static_cast<int>(esp_sleep_get_wakeup_cause()),
           update_trial::gaveWay(), static_cast<unsigned>(r.entries[0].ota_seq),
           static_cast<int>(r.entries[0].ota_state), static_cast<unsigned>(r.entries[1].ota_seq),
           static_cast<int>(r.entries[1].ota_state));
  LOG_INF("TRIAL", "%s", line);
  {
    HalFile f = Storage.open(kLog, O_WRONLY | O_CREAT | O_APPEND);
    if (f) f.write(reinterpret_cast<const uint8_t*>(line), strlen(line));
  }
  if (update_trial::running() || !Storage.exists(kOrder)) return;
  char order[16] = {};
  {
    HalFile f;
    if (Storage.openFileForRead("TRIAL", kOrder, f)) f.read(reinterpret_cast<uint8_t*>(order), sizeof(order) - 1);
  }
  Storage.remove(kOrder);
  for (char& c : order) {
    if (c < 'a' || c > 'z') c = 0;
  }
  Preferences p;
  p.begin("trialtest", false);
  p.putString("mode", order);
  p.putUInt("starts", 0);
  p.end();
  // What an update from the SD card ends with (FirmwareFlasher.cpp); both slots hold this build.
  if (ota_boot::switchTo(ota_boot::idleAppPartition())) ESP.restart();  // flash-area: test build
}

void beforeFirstScreen() {
  if (!update_trial::running()) return;
  if (strcmp(mode, "late") == 0) abort();
  if (strcmp(mode, "hang") == 0) {
    while (true) delay(10);
  }
  if (strcmp(mode, "restart") == 0) ESP.restart();  // flash-area: test build
  if (strcmp(mode, "sleep") == 0 && starts == 1) {
    update_trial::beforeSleep();
    esp_sleep_enable_timer_wakeup(3000000);
    esp_deep_sleep_start();
  }
}
}  // namespace trial_test
