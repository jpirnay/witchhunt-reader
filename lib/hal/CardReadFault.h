#pragma once
// Reads of the SD card that fail when asked: CMD:CARDFAULT (docs/serial-test-api.md), to see on a device what a card
// error does at a chosen moment. They fail between SdFat's volume and the card (scripts/sdfat_patches/0007 and 0008),
// so a folder lookup, an open and a read of a file's data all meet the error, as they do a real one. Writes keep
// working.
//
// Test builds only: a release build has neither this nor the call in SdFat.
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
#include <cstdint>

namespace CardReadFault {

inline constexpr int32_t kUntilOff = -1;  // as `fail`: every read, until off()

struct Status {
  uint32_t reads;   // of the card since the mount: one for each call of SdFat's, whether for one sector or several
  uint32_t failed;  // since arm()
  int32_t skip;     // still to be let through
  int32_t fail;     // still to fail, or kUntilOff
  bool kept;        // whether keepForRestart()'s numbers wait for the restart
  int32_t keptSkip;
  int32_t keptFail;
};

// Lets the next `skip` reads through and fails the `fail` after them.
void arm(int32_t skip, int32_t fail);
// arm() for the next start, from the first read after the mount: settings and accounts load before any command can
// come. Kept in RTC memory, so over a restart and a crash, not over a power-off. One start uses it up.
void keepForRestart(int32_t skip, int32_t fail);
// No read fails any more, nor will one after the restart.
void off();
Status status();

// HalStorage::begin() has mounted the card.
void onMount();

}  // namespace CardReadFault
#endif
