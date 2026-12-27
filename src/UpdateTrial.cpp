#include "UpdateTrial.h"

#include <Logging.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#include <cstddef>
#include <cstdint>

#include "network/OtaBootSwitch.h"

// Asked by Arduino's initArduino() before setup(): true leaves an update unconfirmed. The core has a weak one that says
// false (cores/esp32/esp32-hal-misc.c).
extern "C" bool verifyRollbackLater();
extern "C" bool verifyRollbackLater() { return true; }

namespace update_trial {

namespace {

using ota_boot::Record;
using ota_boot::SelectEntry;

enum class State : uint8_t {
  None,         // the running firmware is confirmed, or nothing says otherwise
  Open,         // waiting for its first screen
  Unconfirmed,  // the first screen came, the confirmation could not be written: made at the next start
};
State state = State::None;

// The boot record, when its active entry is the running app's and not confirmed yet. kOtaImgNew is what forgive()
// leaves: a wake from deep sleep passes the bootloader without it turning that into kOtaImgPendingVerify again.
bool readOwnEntry(Record& record) {
  if (!ota_boot::readRecord(record) || record.active < 0) return false;
  const SelectEntry& own = record.entries[record.active];
  return ota_boot::names(own, esp_ota_get_running_partition()) &&
         (own.ota_state == ota_boot::kOtaImgPendingVerify || own.ota_state == ota_boot::kOtaImgNew);
}

// The running app's entry as confirmed. Not by esp_ota_mark_app_valid_cancel_rollback(), which maps the record: on a C3
// a reader's font can hold the last free map page from Home on, laid out when a smaller firmware left more of them. The
// update would stay unconfirmed however long it ran, and the next reset undo it.
bool writeConfirmed() {
  Record record;
  if (!readOwnEntry(record)) return false;
  record.entries[record.active].ota_state = ota_boot::kOtaImgValid;
  return ota_boot::writeEntry(record, record.active);
}

// The entry back to "not yet started", so the bootloader starts the update once more. How often is kept in the entry's
// label, which nothing else reads and its CRC does not cover: one byte set to 0 each time. Only clears bits, so no
// erase, and a power loss in between leaves a readable entry.
void forgive() {
  Record record;
  if (!readOwnEntry(record)) return;
  const SelectEntry& own = record.entries[record.active];
  if (own.ota_state == ota_boot::kOtaImgNew) return;
  static_assert(kForgivenStops <= sizeof(own.seq_label));
  size_t forgiven = 0;
  while (forgiven < sizeof(own.seq_label) && own.seq_label[forgiven] == 0) ++forgiven;
  if (forgiven >= kForgivenStops) {
    LOG_ERR("UPD", "no first screen after %d starts: the next start brings the old firmware back", kForgivenStops + 1);
    return;
  }
  const size_t at = ota_boot::entryOffset(record.active);
  constexpr uint8_t kUsed = 0;
  constexpr uint32_t kNew = ota_boot::kOtaImgNew;
  if (esp_partition_write(record.otadata, at + offsetof(SelectEntry, seq_label) + forgiven, &kUsed, sizeof(kUsed)) !=
          ESP_OK ||
      esp_partition_write(record.otadata, at + offsetof(SelectEntry, ota_state), &kNew, sizeof(kNew)) != ESP_OK) {
    LOG_ERR("UPD", "the update's state could not be written");
  }
}

}  // namespace

void begin() {
  state = State::None;
  Record record;
  if (!readOwnEntry(record)) return;
  if (esp_register_shutdown_handler(&forgive) != ESP_OK) {
    // Every restart of our own would count as a crash then.
    LOG_ERR("UPD", "no free shutdown handler: update confirmed without a trial");
    writeConfirmed();
    return;
  }
  state = State::Open;
}

bool running() { return state == State::Open; }

void confirm() {
  if (state != State::Open) return;
  if (!writeConfirmed()) {
    LOG_ERR("UPD", "the update could not be confirmed");
    state = State::Unconfirmed;
    return;
  }
  esp_unregister_shutdown_handler(&forgive);
  state = State::None;
  LOG_INF("UPD", "first screen drawn: update confirmed");
}

void beforeSleep() {
  if (state != State::None) forgive();
}

bool giveUp() {
  Record record;
  if (state == State::None || !readOwnEntry(record)) return false;
  record.entries[record.active].ota_state = ota_boot::kOtaImgAborted;
  if (!ota_boot::writeEntry(record, record.active)) return false;
  LOG_ERR("UPD", "update given up: the next start brings the old firmware back");
  return true;
}

namespace {

// The entry of an update that did not stay, -1 when there is none: the other app's, marked as failed by the bootloader
// (aborted) or, when it could not even be loaded, on this very start (pending).
int givenWayEntry(Record& record) {
  if (!ota_boot::readRecord(record)) return -1;
  const esp_partition_t* const update = ota_boot::idleAppPartition();
  for (int i = 0; i < 2; ++i) {
    const uint32_t itsState = record.entries[i].ota_state;
    if (itsState != ota_boot::kOtaImgAborted && itsState != ota_boot::kOtaImgPendingVerify) continue;
    if (ota_boot::names(record.entries[i], update)) return i;
  }
  return -1;
}

}  // namespace

bool gaveWay() {
  Record record;
  return givenWayEntry(record) >= 0;
}

void forgetGivenWay() {
  Record record;
  const int slot = givenWayEntry(record);
  if (slot < 0) return;
  if (esp_partition_erase_range(record.otadata, ota_boot::entryOffset(slot), ota_boot::entryOffset(1)) != ESP_OK) {
    LOG_ERR("UPD", "the failed update's entry could not be cleared");
  }
}

}  // namespace update_trial
