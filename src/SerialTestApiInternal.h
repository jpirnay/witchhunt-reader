#pragma once

// What the serial test API's own sources share; the rest of the firmware sees SerialTestApi.h only.
//
//   SerialTestApi.cpp        the reply lines, the command table, STATE, IDLE and EVENTS, and service()
//   SerialTestApiDevice.cpp  presses, touches, screens, settings and power
//   SerialTestApiFiles.cpp   PAGE and FS
//   SerialTestApiLab.cpp     measurements and test states of the hardware, the heap and the fonts

#include <Logging.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "SerialTestApi.h"

namespace SerialTestApi {

// ---- Output (SerialTestApi.cpp says how each keeps its line whole) ----------------------------

// A reply waits up to 2 s for the host to read it.
constexpr unsigned long kReplyStallMs = 2000;

bool writeAll(const uint8_t* data, size_t len, unsigned long stallMs, void (*waiting)() = nullptr);
bool startLine(unsigned long stallMs);
bool reply(std::string_view head, std::string_view tail = {}, unsigned long stallMs = kReplyStallMs);
bool replyf(const char* format, ...);

// Holds LOG_* lines back from the wire while it lives, as the USB Transfer screen does (Logging's mute: they still
// reach the crash ring), so none cuts into a binary payload or a dump; then puts back what was, since the transfer
// screen keeps the mute on for its whole session. The mute is set with the wire held, so a log line already on its
// way is finished first rather than cut by what follows.
class LogHold {
 public:
  LogHold() : wasMuted_(isSerialWireMuted()) {
    const SerialWireLock wire;
    setSerialWireMuted(true);
  }
  ~LogHold() { setSerialWireMuted(wasMuted_); }
  LogHold(const LogHold&) = delete;
  LogHold& operator=(const LogHold&) = delete;

 private:
  bool wasMuted_;
};

// "NAME" and "rest" of "NAME:rest".
void splitHead(std::string_view text, std::string_view& head, std::string_view& rest);

// ---- State shared by the commands and service() ---------------------------------------------

// The last command meant to change the screen, which CMD:IDLE waits to see through (IdleGate).
// Input: a press or touch, handed over once HalGPIO has delivered it and the classifier is done
// with it. Screen: an ACT, handed over once the activity on top has changed.
enum class Effect : uint8_t { Input, Screen };

#if SERIAL_TEST_API
void noteEffect(Effect kind);

extern GfxRenderer* testRenderer;  // null until begin()

// Every press a command sends goes in below the debounce, as a key held down for holdMs (util/ButtonPressQueue.h).
// Both note the effect CMD:IDLE follows, and are false, with nothing queued, for a press they cannot take.
// A tap, or two for a double press: the next command waits until the loop has it (readyForCommand()), so none
// overtakes it. Refused while a press plays.
bool playTap(uint8_t button, uint16_t holdMs, uint8_t times = 1);
// A key held behind those already queued, while commands go on. Refused when the queue is full.
bool playHold(uint8_t button, uint16_t holdMs);

// CMD:LSLEEP's test, stepped by service().
namespace lightsleeptest {
void service();
bool keepsAwake();
}  // namespace lightsleeptest
#else
inline void noteEffect(Effect) {}
#endif

// ---- Commands -------------------------------------------------------------------------------
// The handlers kCommands (SerialTestApi.cpp) names. `arg` is the text after the command's name.

// SerialTestApiDevice.cpp
void cmdButton(std::string_view arg);
void cmdActivity(std::string_view arg);
void cmdBootLog(std::string_view arg);
void cmdWeb(std::string_view arg);

#if SERIAL_TEST_API
void cmdGet(std::string_view key);
void cmdSet(std::string_view arg);
void cmdLog(std::string_view arg);
void cmdTouch(std::string_view arg);
void cmdSwipe(std::string_view arg);
void cmdKey(std::string_view arg);
void cmdTap(std::string_view arg);
void cmdLight(std::string_view arg);
void cmdSleep(std::string_view arg);
void cmdReboot(std::string_view arg);

// SerialTestApiFiles.cpp
void cmdPage(std::string_view arg);
void cmdFs(std::string_view arg);

// SerialTestApiLab.cpp
void cmdLightSleep(std::string_view arg);
void cmdHeap(std::string_view arg);
void cmdTtf(std::string_view arg);
void cmdLab(std::string_view arg);
void cmdImu(std::string_view arg);
void cmdBle(std::string_view arg);  // built with FREEINK_CAP_BLE_HID_HOST only
void cmdCpu(std::string_view arg);
void cmdLend(std::string_view arg);
// TEST ONLY (test/x3-batched-spi), drop before merging.
void cmdSpiAb(std::string_view arg);
void cmdCardFault(std::string_view arg);
#endif

}  // namespace SerialTestApi
