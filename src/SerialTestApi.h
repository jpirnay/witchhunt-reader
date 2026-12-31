#pragma once

#include <cstdint>
#include <string_view>

#include "LowBattery.h"

// The serial test interface: a host (a person at a terminal, a script, an AI agent) drives the
// device with one "CMD:..." line per command over the USB serial port and reads back one reply
// line with a stable prefix. docs/serial-test-api.md is the reference for every command, its
// replies and its use; tools/devctl.py is a host driver.
//
// The commands go through the same routes the UI does: a press is a key held down below the debounce
// (util/ButtonPressQueue.h; HalGPIO::injectPress without the full set), an
// activity is an ActivityManager::goTo*(), a setting is the row the web settings API writes. The
// argument grammar lives in util/SerialCommandGrammar so it can be tested on the host.
//
// SERIAL_TEST_API (set by the development environments in platformio.ini) builds the full set.
// Without it only the original commands remain -- BTN (the six front and side keys, :LONG), ACT
// (HOME, READER:<path>, SETTINGS, BOOKMARKS, FILES, LIBRARY), STATE (screen, stack, the reader's
// position), SCREENSHOT and BOOTLOG -- plus what the web flasher (flasher/) needs to install the web
// bundle after a flash: ACT:USB_TRANSFER and WEB. Every probe below compiles to nothing.
#ifndef SERIAL_TEST_API
#define SERIAL_TEST_API 0
#endif

class GfxRenderer;
class Page;

namespace SerialTestApi {

// One received line. Anything not starting with "CMD:" is ignored, so log noise and a terminal's
// stray keys do no harm. Called by the main loop, and by the USB transfer screen, which owns the
// port while it is up and reads the lines itself. Replies and event lines are only ever written
// from the loop task, so they never interleave with each other or a screenshot.
// A command runs and answers at the full CPU clock (a HalPowerManager::Lock, and ensureFullSpeed() for
// a refresh's drop). True when the line named a command this build has: main.cpp counts that as user
// activity, as it does a key press.
bool handleLine(std::string_view line);

// ScreenshotUtil's host sender (CMD:SCREENSHOT): SCREENSHOT_START:<w>:<h>:<bytes>, the raw
// 1-bit frame, SCREENSHOT_END; or SCREENSHOT_ERROR:<why>.
void sendScreenshot(const uint8_t* frame, uint32_t size, int width, int height, bool busy);

// Set by CMD:SLEEP and CMD:REBOOT; main.cpp acts on them after the reply is out, since sleep and
// the restart helpers live there. SleepScreen: the sleep screen without the sleep (CMD:SLEEP:SCREEN).
enum class PowerRequest : uint8_t { None, Sleep, Reboot, SleepScreen };

#if SERIAL_TEST_API
// Once from setup(): the renderer CMD:TOUCH maps screen coordinates with.
void begin(GfxRenderer& renderer);

// Once per main loop pass, after the activity's loop(): answers a pending CMD:IDLE and writes the
// EVT: lines a host asked for (CMD:EVENTS:ON).
void service();
PowerRequest takePowerRequest();
// The book CMD:SLEEP:SCREEN:BOOK= named, empty when none; cleared by the call.
std::string takeSleepScreenBook();
// The battery CMD:BATTSIM plays instead of the board's own; false when it plays none. Looked at more often than a real
// one, so a test does not wait minutes for each step.
bool simulatedBattery(LowBattery::Reading& reading);
inline constexpr uint32_t kSimulatedBatteryEveryMs = 2000;
// True while a CMD:IDLE waits, or while the effect of a BTN, TOUCH, SWIPE or ACT is still being followed
// (IdleGate::active()). main.cpp counts that as user activity too, so a device under test neither
// sleeps nor drops to its idle clock while a command is under way.
bool commandPending();
// True while the network's host waits for the answer to a CMD:IDLE.
bool owesNetworkAnswer();
// False while a tap sent by the last command has yet to reach the loop: main.cpp reads no further line until then.
bool readyForCommand();

// Probes the UI calls from whichever task draws. Each copies a few bytes into a fixed slot (no
// heap) for CMD:STATE and the EVT: lines to report later.
// A popup with this text was just drawn (BaseTheme/LyraTheme drawPopup).
void notePopup(const char* text);
// The frame just shipped still shows that popup, grown (the first open's progress bar): it stays reported
// (PopupProbe).
void notePopupContinued();
// A list or menu was drawn with row `index` highlighted, showing `label` (null when unknown). The
// last list drawn on the current screen wins.
void noteSelection(int index, const char* label);
// A section build finished: `spineIndex` is 0-based, as the reader holds it.
void noteBuildDone(int spineIndex, int pageCount);
// A font family's download ended, installed (`ok`) or not: the Font Manager's or the web page's.
void noteFontInstalled(const char* family, bool ok);
// CMD:HEAP:REFUSE: the memory ladder's next decode steps, and reloads of the TrueType set, fail as if the heap were
// short. Each true answer uses one up. The reader asks before each decode step, SdCardFontSystem before a reload.
bool takeDecodeRefusal();
bool takeReloadRefusal();
// CMD:HEAP:SCREENS: the next screens find no room (ScreenMemory). Each true answer uses one up.
bool takeScreenRefusal();
// A device test's book: one under /test/ (in any case, as FAT). Opening it records it neither in the recent books
// nor in the reading stats, whose caps (10 and 100 books) a test run would otherwise fill, pushing the reader's own
// books out.
bool isTestBook(std::string_view path);

// CMD:PAGE: the EPUB reader's page on screen, as the reader hands it over (Activity::sendPageOnScreen): loaded from
// its section, with where it is drawn. sendPage() writes it out element by element while the reader holds it, on the
// loop task under RenderLock(ExclusiveActivityAccess): its words are measured as they are drawn.
struct PageOnScreen {
  const Page* page = nullptr;
  int fontId = 0;  // the reader's font, as Page::render takes it
  // Where the page's element positions count from, in the frame the page draws in: the screen's, or the turned one on
  // a vertical-rl page (what TextBlock::wordBox is given).
  int originX = 0;
  int originY = 0;
  // 1-based, as CMD:STATE reports them: spine item `spine` of `spineCount`, page `pageNumber` of `pageCount`.
  int spine = 0;
  int spineCount = 0;
  int pageNumber = 0;
  int pageCount = 0;
  bool verticalFlow = false;  // the section runs vertical-rl
};
// False, with nothing written, when the heap had no block for the dump's scratch (2 KB, for its length only).
bool sendPage(const PageOnScreen& onScreen);
#else
inline void begin(GfxRenderer&) {}
inline void service() {}
inline PowerRequest takePowerRequest() { return PowerRequest::None; }
inline bool commandPending() { return false; }
inline bool owesNetworkAnswer() { return false; }
inline bool readyForCommand() { return true; }
inline void notePopup(const char*) {}
inline void notePopupContinued() {}
inline void noteSelection(int, const char*) {}
inline void noteBuildDone(int, int) {}
inline void noteFontInstalled(const char*, bool) {}
inline bool takeDecodeRefusal() { return false; }
inline bool takeReloadRefusal() { return false; }
inline bool isTestBook(std::string_view) { return false; }
#endif

}  // namespace SerialTestApi
