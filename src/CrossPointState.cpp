#include "CrossPointState.h"

#include <HalStorage.h>
#include <JsonSettingsIO.h>
#include <Logging.h>

namespace {
constexpr char STATE_FILE_JSON[] = "/.crosspoint/state.json";
// state.json is rewritten in place, and a save cut short (a power cut, a reset) leaves it empty or half written. Each
// save writes this copy first, so one of the two is whole. Not "state.json.bak": the SDK's writeFile() reads a .bak
// beside a file as its own replace left unfinished, and moves it back over the file.
constexpr char STATE_COPY_JSON[] = "/.crosspoint/state-copy.json";

bool loadFrom(CrossPointState& state, const char* path) {
  const String json = Storage.readFile(path);
  return !json.isEmpty() && JsonSettingsIO::loadState(state, json.c_str());
}
}  // namespace

CrossPointState CrossPointState::instance;

bool CrossPointState::saveToFile(const Copy copy) const {
  Storage.mkdir("/.crosspoint");
  return JsonSettingsIO::saveState(*this, STATE_FILE_JSON, copy == Copy::Write ? STATE_COPY_JSON : nullptr);
}

// The copy only when state.json is there and cannot be read: a state.json that is not there was never saved, or was
// removed on purpose, and a copy left behind must not bring it back.
bool CrossPointState::loadFromFile() {
  if (!Storage.exists(STATE_FILE_JSON)) return false;
  if (loadFrom(*this, STATE_FILE_JSON)) return true;
  if (!Storage.exists(STATE_COPY_JSON)) return false;
  LOG_ERR("CPS", "%s cannot be read: loading %s", STATE_FILE_JSON, STATE_COPY_JSON);
  return loadFrom(*this, STATE_COPY_JSON);
}
