#include "CardReadFault.h"

#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
#include <FS.h>  // before SdFat.h, as in HalStorage.cpp
#include <Logging.h>
#include <SdFat.h>
#include <esp_attr.h>
#include <freertos/FreeRTOS.h>

namespace {

// Reads come one at a time, under the storage lock; the commands come from the loop task at any time.
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
uint32_t reads = 0;
uint32_t failed = 0;
int32_t skipLeft = 0;
int32_t failLeft = 0;

constexpr uint32_t kFailuresLogged = 20;  // of each arm(): with kUntilOff a build can fail thousands of reads

struct Kept {
  uint32_t magic;
  int32_t skip;
  int32_t fail;
  uint32_t check;
};
constexpr uint32_t kKeptMagic = 0x43524446;
RTC_NOINIT_ATTR Kept kept;  // garbage after a power-off

uint32_t checkOf(const int32_t skip, const int32_t fail) {
  return kKeptMagic ^ static_cast<uint32_t>(skip) ^
         (static_cast<uint32_t>(fail) << 16 | static_cast<uint32_t>(fail) >> 16);
}
bool keptIsValid() { return kept.magic == kKeptMagic && kept.check == checkOf(kept.skip, kept.fail); }

}  // namespace

// The call in the patched SdFat: true fails this read.
bool sdFatReadFault([[maybe_unused]] const Sector_t sector, [[maybe_unused]] const size_t count) {
  portENTER_CRITICAL(&mux);
  [[maybe_unused]] const uint32_t read = ++reads;
  bool fails = false;
  if (failLeft != 0) {
    if (skipLeft > 0) {
      --skipLeft;
    } else {
      fails = true;
      ++failed;
      if (failLeft > 0) --failLeft;
    }
  }
  const bool log = fails && failed <= kFailuresLogged;
  portEXIT_CRITICAL(&mux);
  if (log) {
    LOG_INF("SD", "CARDFAULT: read %lu since the mount fails (sector %lu, %u)", static_cast<unsigned long>(read),
            static_cast<unsigned long>(sector), static_cast<unsigned>(count));
  }
  return fails;
}

namespace CardReadFault {

void arm(const int32_t skip, const int32_t fail) {
  portENTER_CRITICAL(&mux);
  failed = 0;
  skipLeft = skip;
  failLeft = fail;
  portEXIT_CRITICAL(&mux);
}

void keepForRestart(const int32_t skip, const int32_t fail) { kept = {kKeptMagic, skip, fail, checkOf(skip, fail)}; }

void off() {
  arm(0, 0);
  kept.magic = 0;
}

Status status() {
  const bool waits = keptIsValid();
  portENTER_CRITICAL(&mux);
  const Status now{reads, failed, skipLeft, failLeft, waits, waits ? kept.skip : 0, waits ? kept.fail : 0};
  portEXIT_CRITICAL(&mux);
  return now;
}

void onMount() {
  portENTER_CRITICAL(&mux);
  reads = 0;
  portEXIT_CRITICAL(&mux);
  if (!keptIsValid()) return;
  const Kept plan = kept;
  // Used up before it acts: a start that crashes on the error must not meet it at every start after it.
  kept.magic = 0;
  arm(plan.skip, plan.fail);
  LOG_INF("SD", "CARDFAULT: lets %ld reads through, then fails %ld", static_cast<long>(plan.skip),
          static_cast<long>(plan.fail));
}

}  // namespace CardReadFault
#endif
