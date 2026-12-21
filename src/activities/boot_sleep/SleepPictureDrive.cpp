#include "SleepPictureDrive.h"

#include <HalDisplay.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

namespace {
constexpr char STATE_FILE[] = "/.crosspoint/sleep_drive.bin";
}  // namespace

namespace SleepPictureDrive {

void keepOverSleep() {
  if constexpr (!HalDisplay::kMayOweGray16Drive) return;
  const size_t size = display.gray16StateSize();
  if (size == 0) return;
  // 192 KB: PSRAM, as is the driver's own copy.
  const auto state = makeUniqueNoThrow<uint8_t[]>(size);
  if (!state) {
    LOG_ERR("SLP", "No %u bytes for the sleep picture's levels", static_cast<unsigned>(size));
    return;
  }
  if (display.exportGray16State(state.get(), size) != size) return;
  FsFile file;
  if (!Storage.openFileForWrite("SLP", STATE_FILE, file)) return;
  const size_t written = file.write(state.get(), size);
  file.close();
  if (written == size) {
    LOG_INF("SLP", "Kept the sleep picture's levels (%u bytes)", static_cast<unsigned>(size));
    return;
  }
  LOG_ERR("SLP", "Sleep picture's levels: wrote %u of %u bytes", static_cast<unsigned>(written),
          static_cast<unsigned>(size));
  Storage.remove(STATE_FILE);
}

void giveBackWithNextFrame() {
  if constexpr (!HalDisplay::kMayOweGray16Drive) return;
  const size_t size = display.gray16StateSize();
  if (size == 0 || !Storage.exists(STATE_FILE)) return;
  const auto state = makeUniqueNoThrow<uint8_t[]>(size);
  bool whole = false;
  FsFile file;
  if (Storage.openFileForRead("SLP", STATE_FILE, file)) {
    whole = state && file.fileSize() == size && file.read(state.get(), size) == static_cast<int>(size);
    file.close();
  }
  // Gone before the panel is driven. A cut in between loses one picture's return; kept, it would be made twice.
  Storage.remove(STATE_FILE);
  if (whole && display.importGray16State(state.get(), size)) {
    LOG_INF("SLP", "The last sleep picture's drive goes back first");
  } else {
    LOG_ERR("SLP", "The last sleep picture's levels are of no use, dropped");
  }
}

}  // namespace SleepPictureDrive
