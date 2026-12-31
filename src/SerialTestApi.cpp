#include "SerialTestApi.h"

#include <Arduino.h>
#include <HalCapabilities.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <esp_random.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "BleRadio.h"  // FREEINK_CAP_BLE_HID_HOST, through BoardConfig.h
#include "SerialTestApiInternal.h"
#include "SerialTestWire.h"
#include "SystemStatus.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "util/PopupProbe.h"
#include "util/ScreenshotUtil.h"
#include "util/SerialCommandGrammar.h"

#if SERIAL_TEST_API
#include <GfxRenderer.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <ttf/TtfFont.h>

#include "ButtonEventManager.h"
#include "CjkUiFonts.h"
#include "SdCardFontGlobals.h"
#include "util/ButtonPressQueue.h"
#include "util/IdleGate.h"
#endif

namespace SerialTestApi {

using SerialCommandGrammar::appendField;

// ---- Output ---------------------------------------------------------------------------------

// logSerial.write() returns short when the USB-CDC TX ring stays full past its timeout (1 ms
// outside a transfer), so every line is written in a loop until the host has taken it. Yields
// rather than spins: a tight loop on the C3 starves the USB-CDC task being waited on. Gives up
// after `stallMs` without progress (the host stopped reading). `waiting` runs on each wait: a long stream feeds the
// task watchdog there.
//
// A write that gives up leaves its line (or stream) unfinished: it marks the wire's line cut (Logging's
// markSerialLineCut(), which a log line the USB link cut short marks too), and the next reply starts with "\n", so it
// is a line of its own on the host rather than the tail of the cut one.
bool writeAll(const uint8_t* data, const size_t len, const unsigned long stallMs, void (*waiting)()) {
  size_t sent = 0;
  unsigned long lastProgressMs = millis();
  while (sent < len) {
    const size_t n = wire::write(data + sent, len - sent);
    if (n > 0) {
      sent += n;
      lastProgressMs = millis();
      continue;
    }
    if (millis() - lastProgressMs > stallMs) {
      wire::cut();
      return false;
    }
    if (waiting) waiting();
    delay(1);
  }
  return true;
}

namespace {

bool writeText(const std::string_view text, const unsigned long stallMs) {
  return writeAll(reinterpret_cast<const uint8_t*>(text.data()), text.size(), stallMs);
}

}  // namespace

// Begins a line written in pieces (PAGE's): first ends one that was cut. False when even that cannot go out.
bool startLine(const unsigned long stallMs) {
  if (!wire::takeCut()) return true;
  return writeText("\n", stallMs);
}

// One reply line: `head`, then `tail` (an argument echoed back), then the line end, after a "\n" when the wire's
// last line was cut. Put together first and written in one write: HWCDC writes one call under its own lock, so no
// other task's log line lands inside it, unless the host lags long enough for the write to come back short. Nothing
// here holds the logger up. Most replies fit the stack buffer; a longer one (a STATE line) takes a heap one for the
// moment. False when the line did not go out whole (it is then marked cut).
bool reply(const std::string_view head, const std::string_view tail, const unsigned long stallMs) {
  const bool cut = wire::takeCut();
  const size_t length = (cut ? 1 : 0) + head.size() + tail.size() + 1;
  char small[160];
  std::string large;
  char* line = small;
  if (length > sizeof(small)) {
    large.resize(length);
    line = large.data();
  }
  size_t at = 0;
  if (cut) line[at++] = '\n';
  memcpy(line + at, head.data(), head.size());
  at += head.size();
  memcpy(line + at, tail.data(), tail.size());
  at += tail.size();
  line[at++] = '\n';
  return writeAll(reinterpret_cast<const uint8_t*>(line), at, stallMs);
}

bool replyf(const char* format, ...) {
  char line[96];
  va_list args;
  va_start(args, format);
  const int n = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  return n > 0 && reply(std::string_view(line, std::min(static_cast<size_t>(n), sizeof(line) - 1)));
}

// "NAME" and "rest" of "NAME:rest".
void splitHead(const std::string_view text, std::string_view& head, std::string_view& rest) {
  const size_t colon = text.find(':');
  head = text.substr(0, colon);
  rest = colon == std::string_view::npos ? std::string_view() : text.substr(colon + 1);
}

#if SERIAL_TEST_API
GfxRenderer* testRenderer = nullptr;

namespace {

// BTN's and KEY's presses. The loop task queues them and the input sampler plays them, so a key comes up on time
// also while a loop pass stalls.
ButtonPressQueue presses;
portMUX_TYPE pressMux = portMUX_INITIALIZER_UNLOCKED;
bool tapUnderway = false;  // a tap was queued that the loop has not taken in; the loop task's own

uint8_t playPresses(const uint32_t nowMs, const uint8_t committed) {
  portENTER_CRITICAL(&pressMux);
  const uint8_t held = presses.step(nowMs, committed);
  portEXIT_CRITICAL(&pressMux);
  return held;
}

bool queuePresses(const uint8_t button, const uint16_t holdMs, const uint8_t times) {
  portENTER_CRITICAL(&pressMux);
  const bool room = presses.freeSlots() >= times;
  for (uint8_t i = 0; room && i < times; ++i) presses.push(button, holdMs);
  portEXIT_CRITICAL(&pressMux);
  return room;
}

bool pressesPlaying() {
  portENTER_CRITICAL(&pressMux);
  const bool playing = !presses.idle();
  portEXIT_CRITICAL(&pressMux);
  return playing;
}

uint32_t droppedPresses() {
  portENTER_CRITICAL(&pressMux);
  const uint32_t dropped = presses.droppedPresses();
  portEXIT_CRITICAL(&pressMux);
  return dropped;
}

// The loop has every press played so far, its release too. In this order: the sampler latches a release before it
// steps the queue to idle.
bool pressesTakenIn() { return !pressesPlaying() && !gpio.injectedInputPending(); }

// ---- Probes ---------------------------------------------------------------------------------

// Filled from whichever task draws (render task, loop task), read on the loop task. The critical
// section covers a copy of a few dozen bytes. `activity` is ActivityManager::activityChangeCount()
// when noted: what is noted on one screen is never reported for the next. `renderPass` is
// ActivityManager::renderPassCount(): a popup is on screen until the next pass redraws it.
portMUX_TYPE probeMux = portMUX_INITIALIZER_UNLOCKED;
constexpr size_t kProbeText = 64;  // a popup message or a row label; longer ones are cut

struct TextProbe {
  char text[kProbeText] = {};
  int index = -1;
  uint32_t activity = 0;
  uint32_t renderPass = 0;
  uint32_t atMs = 0;
  uint32_t frames = 0;    // HalDisplay::framesShipped() when noted (PopupProbe)
  uint32_t sequence = 0;  // counts notes, so a host-side change detector sees a repeat too
  bool set = false;
};
TextProbe popupProbe;
TextProbe selectionProbe;

void noteText(TextProbe& probe, const int index, const char* text) {
  const uint32_t activity = activityManager.activityChangeCount();
  const uint32_t renderPass = activityManager.renderPassCount();
  const uint32_t frames = display.framesShipped();
  const uint32_t now = millis();
  portENTER_CRITICAL(&probeMux);
  size_t i = 0;
  // One line on the wire: control characters (a popup's line breaks) become spaces.
  for (; text && text[i] != '\0' && i + 1 < kProbeText; ++i) {
    probe.text[i] = static_cast<unsigned char>(text[i]) < 0x20 ? ' ' : text[i];
  }
  // A text cut short must not end in half a UTF-8 character: drop its continuation bytes and lead.
  if (text && text[i] != '\0') {
    while (i > 0 && (static_cast<unsigned char>(probe.text[i - 1]) & 0xC0) == 0x80) --i;
    if (i > 0 && static_cast<unsigned char>(probe.text[i - 1]) >= 0xC0) --i;
  }
  probe.text[i] = '\0';
  probe.index = index;
  probe.activity = activity;
  probe.renderPass = renderPass;
  probe.atMs = now;
  probe.frames = frames;
  probe.sequence++;
  probe.set = true;
  portEXIT_CRITICAL(&probeMux);
}

TextProbe readProbe(const TextProbe& probe) {
  portENTER_CRITICAL(&probeMux);
  const TextProbe copy = probe;
  portEXIT_CRITICAL(&probeMux);
  return copy;
}

// Section builds finished since service() last looked. Four, as with the touch ring: a backlog
// deeper than that means nobody is reading the events anyway.
struct BuildDone {
  int16_t spine;
  uint16_t pages;
};
constexpr int kBuildRing = 4;
BuildDone buildRing[kBuildRing] = {};
uint8_t buildHead = 0;
uint8_t buildTail = 0;

// Font downloads that ended, for EVT:FONT_INSTALLED.
struct FontInstalled {
  char family[32];
  bool ok;
};
constexpr int kFontRing = 4;
FontInstalled fontRing[kFontRing] = {};
uint8_t fontHead = 0;
uint8_t fontTail = 0;

// ---- State shared by the commands and service() ---------------------------------------------

bool eventsOn = false;
uint32_t reportedActivity = 0;
uint32_t reportedPopup = 0;
uint32_t reportedFills = 0;
uint32_t reportedWipes = 0;
uint32_t reportedRooms = 0;
// An event line (sent unasked once EVENTS:ON) waits only 50 ms, so a host that enabled events and
// went away cannot hold the loop up.
constexpr unsigned long kEventStallMs = 50;

IdleGate idleGate;
bool idleScreenOnly = false;
constexpr uint32_t kIdleDefaultTimeoutMs = 10000;
constexpr uint32_t kIdleMaxTimeoutMs = 600000;

Effect effect = Effect::Input;
uint32_t effectActivityBase = 0;

// The "page complete" stamp: every such command starts a screen-only wait of its own, answered in the log instead of
// on the line, so a bench reads the time from a press or an open to the complete frame without an IDLE between its
// presses. A command that follows before the frame was complete starts it again: that frame gets no stamp.
IdleGate pageGate;
constexpr uint32_t kPageStampTimeoutMs = 60000;

bool effectHandled() {
  switch (effect) {
    case Effect::Input:
      return pressesTakenIn() && !globalButtonEvents().isMidGesture();
    case Effect::Screen:
      return activityManager.activityChangeCount() != effectActivityBase;
  }
  return true;
}

void startPageStamp() {
  pageGate = IdleGate();
  pageGate.noteEffect();
  (void)pageGate.begin(millis(), kPageStampTimeoutMs);  // a gate just made is not waiting
}

}  // namespace

void noteEffect(const Effect kind) {
  effect = kind;
  effectActivityBase = activityManager.activityChangeCount();
  idleGate.noteEffect();
  startPageStamp();
}

bool playTap(const uint8_t button, const uint16_t holdMs, const uint8_t times) {
  if (pressesPlaying() || !queuePresses(button, holdMs, times)) return false;
  tapUnderway = true;
  noteEffect(Effect::Input);
  return true;
}

bool playHold(const uint8_t button, const uint16_t holdMs) {
  if (!queuePresses(button, holdMs, 1)) return false;
  noteEffect(Effect::Input);
  return true;
}

#endif  // SERIAL_TEST_API

namespace {

// ---- STATE ----------------------------------------------------------------------------------

// `boot=`: a random number drawn once per boot, in STATE and VERSION. A host that sees it change knows the device
// restarted in between, which the port does not show on the ESP32-C3 (it stays open through a reset). Our
// implementation of the boot= in crosspoint-reader PR #3510 ("feat: add serial device control for hardware testing",
// Sung-jin Brian Hong / @serialx); the idea is theirs.
void appendBootId(std::string& line) {
  static uint32_t bootId = 0;
  while (bootId == 0) bootId = esp_random();
  char text[9];
  snprintf(text, sizeof(text), "%08lx", static_cast<unsigned long>(bootId));
  appendField(line, "boot", text);
}

#if SERIAL_TEST_API
const char* orientationName(const GfxRenderer::Orientation orientation) {
  switch (orientation) {
    case GfxRenderer::Portrait:
      return "portrait";
    case GfxRenderer::LandscapeClockwise:
      return "landscape_cw";
    case GfxRenderer::PortraitInverted:
      return "portrait_inverted";
    case GfxRenderer::LandscapeCounterClockwise:
      return "landscape_ccw";
  }
  return "unknown";
}
#endif

void cmdState(std::string_view /*arg*/) {
  std::string state = "STATE:";
  state.reserve(320);
  {
    RenderLock lock;  // the activity's state is also read by the render task
    activityManager.describeState(state);
  }
  appendBootId(state);
#if SERIAL_TEST_API
  if (testRenderer) appendField(state, "orientation", orientationName(testRenderer->getHeldOrientation()));
  const uint32_t activity = activityManager.activityChangeCount();
  const TextProbe selection = readProbe(selectionProbe);
  // Screens that know their own selection (Home) wrote sel= already.
  if (selection.set && selection.activity == activity && state.find(" sel=") == std::string::npos) {
    appendField(state, "sel", static_cast<long>(selection.index));
    if (selection.text[0] != '\0') appendField(state, "label", selection.text);
  }
  const TextProbe popup = readProbe(popupProbe);
  if (popup.set && PopupProbe::onScreen({popup.activity, popup.renderPass, popup.frames},
                                        {activity, activityManager.renderPassCount(), display.framesShipped()})) {
    appendField(state, "popup", popup.text);
    appendField(state, "popup_ms", static_cast<long>(millis() - popup.atMs));
  }
  // The TrueType family behind the UI faces (CjkUiFonts::setReaderFont), when one is.
  if (CjkUiFonts::hasReaderFont()) appendField(state, "ui_font", sdFontSystem.loadedFamily().c_str());
  // Presses that failed, the press or its release not taken in (ButtonPressQueue): only when there were any.
  if (const uint32_t dropped = droppedPresses(); dropped != 0) {
    appendField(state, "btn_dropped", static_cast<long>(dropped));
  }
  appendField(state, "heap", static_cast<long>(ESP.getFreeHeap()));
  // As PR #4111's STATE (minfree=): a dip between two STATEs shows here alone.
  appendField(state, "minheap", static_cast<long>(ESP.getMinFreeHeap()));
  appendField(state, "maxblock",
              static_cast<long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  // On a PSRAM board maxblock is a PSRAM block; the internal pool is the one a Wi-Fi session narrows (heap already
  // counts it alone: ESP.getFreeHeap() is the internal free size).
  if (HalCapabilities::keepsSecondaryBuffer()) {
    appendField(state, "imaxblock",
                static_cast<long>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
  }
#endif
  reply(state);
}

#if SERIAL_TEST_API
// ---- IDLE / EVENTS --------------------------------------------------------------------------

void cmdIdle(const std::string_view arg) {
  // [<timeout_ms>][:SCREEN]
  std::string_view first;
  std::string_view second;
  splitHead(arg, first, second);
  int timeout = static_cast<int>(kIdleDefaultTimeoutMs);
  if (first == "SCREEN") {
    second = first;
  } else if (!first.empty() && (!SerialCommandGrammar::parseInt(first, timeout) || timeout <= 0)) {
    reply("IDLE_ERROR:bad timeout ", first);
    return;
  }
  if (!second.empty() && second != "SCREEN") {
    reply("IDLE_ERROR:bad mode ", second);
    return;
  }
  // One wait at a time, so every IDLE gets its own reply: a second one while the first waits is
  // refused, and the first goes on with its own timeout and mode.
  if (!idleGate.begin(millis(), std::min(static_cast<uint32_t>(timeout), kIdleMaxTimeoutMs))) {
    reply("IDLE_ERROR:busy");
    return;
  }
  idleScreenOnly = !second.empty();
}

void cmdEvents(const std::string_view arg) {
  if (arg == "ON" || arg == "OFF") {
    eventsOn = arg == "ON";
  } else if (!arg.empty()) {
    reply("EVENTS_ERROR:expected ON or OFF, got ", arg);
    return;
  }
  replyf("EVENTS_OK:%s", eventsOn ? "on" : "off");
}
#endif  // SERIAL_TEST_API

// Answered by sendScreenshot() once ScreenshotUtil serves the request. One at a time, so each gets its reply.
void cmdScreenshot(std::string_view /*arg*/) {
  if (!ScreenshotUtil::request(ScreenshotUtil::Target::Host)) reply("SCREENSHOT_ERROR:busy");
}

// Which build this is, for a script or a session that has to tell two images apart: a dev build's version names only
// its branch, so the commit stands beside it, and the slot says which of two flashed images booted.
void cmdVersion(std::string_view /*arg*/) {
  std::string line = "VERSION:version=";
  line.reserve(128);
  SerialCommandGrammar::appendValue(line, SystemStatus::firmwareVersion());
  appendField(line, "commit", SystemStatus::gitCommit());
  appendField(line, "sdk", SystemStatus::displaySdkVersion());
  appendField(line, "board", BoardConfig::ACTIVE.name);
  const esp_partition_t* const running = esp_ota_get_running_partition();
  appendField(line, "slot", running ? running->label : "unknown");
  appendBootId(line);
  reply(line);
}

void cmdHelp(std::string_view arg);

using Handler = void (*)(std::string_view arg);
struct Command {
  const char* name;
  Handler run;
};
constexpr Command kCommands[] = {
    {"BTN", &cmdButton},
    {"ACT", &cmdActivity},
    {"STATE", &cmdState},
    {"SCREENSHOT", &cmdScreenshot},
    {"BOOTLOG", &cmdBootLog},
    {"WEB", &cmdWeb},
    {"HELP", &cmdHelp},
    {"VERSION", &cmdVersion},
#if SERIAL_TEST_API
    {"IDLE", &cmdIdle},
    {"EVENTS", &cmdEvents},
    {"GET", &cmdGet},
    {"SET", &cmdSet},
    {"LOG", &cmdLog},
    {"TOUCH", &cmdTouch},
    {"SWIPE", &cmdSwipe},
    {"SLEEP", &cmdSleep},
    {"REBOOT", &cmdReboot},
    {"HEAP", &cmdHeap},
    {"TTF", &cmdTtf},
    {"FS", &cmdFs},
    {"PAGE", &cmdPage},
    {"LAB", &cmdLab},
    {"IMU", &cmdImu},
    {"LEND", &cmdLend},
    {"KEY", &cmdKey},
    {"TAP", &cmdTap},
    {"LIGHT", &cmdLight},
    {"LSLEEP", &cmdLightSleep},
    {"CPU", &cmdCpu},
    {"CARDFAULT", &cmdCardFault},
#if FREEINK_CAP_BLE_HID_HOST
    {"BLE", &cmdBle},
#endif
    {"BATTSIM", &cmdBatterySim},
#endif
};

// The commands this build has: with SERIAL_TEST_API or without.
void cmdHelp(std::string_view /*arg*/) {
  std::string line = "HELP:";
  for (const Command& command : kCommands) {
    line += ' ';
    line += command.name;
  }
  reply(line);
}

#if SERIAL_TEST_API
// ---- service() helpers ----------------------------------------------------------------------

void serviceEvents() {
  const uint32_t activity = activityManager.activityChangeCount();
  const TextProbe popup = readProbe(popupProbe);
  BuildDone builds[kBuildRing];
  int buildCount = 0;
  FontInstalled fonts[kFontRing];
  int fontCount = 0;
  portENTER_CRITICAL(&probeMux);
  while (buildHead != buildTail) {
    builds[buildCount++] = buildRing[buildHead];
    buildHead = static_cast<uint8_t>((buildHead + 1) % kBuildRing);
  }
  while (fontHead != fontTail) {
    fonts[fontCount++] = fontRing[fontHead];
    fontHead = static_cast<uint8_t>((fontHead + 1) % kFontRing);
  }
  portEXIT_CRITICAL(&probeMux);
  const TtfFontSet::StoreEvents store = TtfFontSet::storeEvents();
  // Nothing is written, and nothing piles up, while no host asked for events.
  if (!eventsOn) {
    reportedActivity = activity;
    reportedPopup = popup.sequence;
    reportedFills = store.fills;
    reportedWipes = store.wipes;
    reportedRooms = store.rooms;
    return;
  }
  if (activity != reportedActivity) {
    reportedActivity = activity;
    reply("EVT:ACT ", activityManager.currentActivityName(), kEventStallMs);
  }
  if (popup.sequence != reportedPopup) {
    reportedPopup = popup.sequence;
    reply("EVT:POPUP ", popup.text, kEventStallMs);
  }
  for (int i = 0; i < buildCount; ++i) {
    char line[48];
    snprintf(line, sizeof(line), "EVT:BUILD_DONE spine=%d pages=%u", builds[i].spine + 1,
             static_cast<unsigned>(builds[i].pages));
    reply(line, {}, kEventStallMs);
  }
  if (store.fills != reportedFills) {
    reportedFills = store.fills;
    char line[40];
    snprintf(line, sizeof(line), "EVT:TTF_FULL fills=%lu", static_cast<unsigned long>(store.fills));
    reply(line, {}, kEventStallMs);
  }
  if (store.wipes != reportedWipes) {
    reportedWipes = store.wipes;
    char line[56];
    snprintf(line, sizeof(line), "EVT:TTF_WIPE ms=%lu wipes=%lu", static_cast<unsigned long>(store.lastWipeMs),
             static_cast<unsigned long>(store.wipes));
    reply(line, {}, kEventStallMs);
  }
  if (store.rooms != reportedRooms) {
    reportedRooms = store.rooms;
    char line[72];
    snprintf(line, sizeof(line), "EVT:TTF_ROOM ms=%lu rooms=%lu dropped=%lu",
             static_cast<unsigned long>(store.lastRoomMs), static_cast<unsigned long>(store.rooms),
             static_cast<unsigned long>(store.dropped));
    reply(line, {}, kEventStallMs);
  }
  for (int i = 0; i < fontCount; ++i) {
    std::string line = "EVT:FONT_INSTALLED";
    appendField(line, "family", fonts[i].family);
    appendField(line, "ok", fonts[i].ok ? 1L : 0L);
    reply(line, {}, kEventStallMs);
  }
}

// The loop has the tap: the next command may come. The page stamp counts from here, as it did when a tap reached the
// loop whole, not from the command, which came a hold and two debounces earlier.
void serviceTap() {
  if (!tapUnderway || !pressesTakenIn()) return;
  tapUnderway = false;
  if (effect == Effect::Input) startPageStamp();
}

void serviceIdle() {
  // Nothing to follow most of the time: then the device is not sampled at all, which keeps the
  // reader's lock attempt in hasPendingBackgroundWork() off the ordinary loop pass.
  if (!idleGate.active() && !pageGate.waiting()) return;
  // The host is cut off while a chapter is laid out, and is back by itself: it would not get the answer.
  if (wire::onNetwork() && NetworkTestPort::aside()) return;
  IdleGate::Sample sample;
  sample.nowMs = millis();
  sample.effectHandled = effectHandled();
  sample.renderPasses = activityManager.renderPassCount();
  if (pageGate.waiting()) {
    // Without the dropped presses: a press that failed is CMD:IDLE's to report, and this gate has answered none.
    sample.busy = activityManager.busyReason(/*includeBackground=*/false);
    if (pageGate.step(sample) == IdleGate::Verdict::Idle) {
      LOG_INF("SER", "page complete: %lu ms after the %s", static_cast<unsigned long>(pageGate.quietAfterMs()),
              effect == Effect::Screen ? "screen change" : "press");
    }
  }
  if (!idleGate.active()) return;
  sample.busy = activityManager.busyReason(/*includeBackground=*/idleGate.waiting() && !idleScreenOnly);
  sample.droppedPresses = droppedPresses();
  switch (idleGate.step(sample)) {
    case IdleGate::Verdict::Waiting:
      break;
    case IdleGate::Verdict::Idle:
      replyf("IDLE:%lu", static_cast<unsigned long>(idleGate.elapsedMs(sample.nowMs)));
      break;
    case IdleGate::Verdict::TimedOut:
      reply("IDLE_TIMEOUT:", idleGate.reason());
      break;
    case IdleGate::Verdict::PressDropped:
      reply("IDLE_ERROR:press dropped");
      break;
  }
}
#endif  // SERIAL_TEST_API

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
  return text;
}

}  // namespace

bool handleLine(const std::string_view line) {
  constexpr std::string_view kPrefix = "CMD:";
  if (line.substr(0, kPrefix.size()) != kPrefix) return false;
  // A command can arrive with the CPU at the low clock (10 MHz on the C3s), and main.cpp raises it only after this
  // returns. At that clock the USB link can drop reply bytes unseen (lib/Logging/Logging.cpp says how), and the
  // command's own work (a card copy, a dictionary lookup) would run at it too. The Lock lifts the idle
  // governor's drop and a refresh's, and keeps either from lowering the clock meanwhile; ensureFullSpeed()
  // reads the clock itself and logs when it still had to raise it.
  const HalPowerManager::Lock fullSpeed;
  powerManager.ensureFullSpeed();
  const std::string_view command = trim(line.substr(kPrefix.size()));
  // A name ends at ':' or, as CrossPoint's bench commands write it (CMD:KEY NEXT), at a space.
  const size_t end = command.find_first_of(": \t");
  const std::string_view name = command.substr(0, end);
  std::string_view arg = end == std::string_view::npos ? std::string_view() : command.substr(end + 1);
  if (end != std::string_view::npos && command[end] != ':') arg = trim(arg);
  for (const Command& entry : kCommands) {
    if (name == entry.name) {
      entry.run(arg);
      return true;
    }
  }
  reply("CMD_ERROR:unknown command ", command);
  return false;
}

void sendScreenshot(const uint8_t* frame, const uint32_t size, const int width, const int height, const bool busy) {
  // CMD:SCREENSHOT is answered here, on a later loop pass when a render held the frame, after the
  // idle governor may have lowered the clock again: a frame is the longest reply, where a lost byte shows.
  const HalPowerManager::Lock fullSpeed;
  if (busy) {
    reply("SCREENSHOT_ERROR:busy");
    return;
  }
  if (!frame) {
    // Framebuffers are released during the web server session — nothing to send.
    reply("SCREENSHOT_ERROR:framebuffer released");
    return;
  }
  // No log line may land inside the frame: the host reads exactly `size` bytes after START, as PAGE and FS hold them.
  const LogHold hold;
  // A START that did not go out whole leaves the host without the frame's size: no frame then, only the cut line
  // (ended by the next reply's line break).
  if (!replyf("SCREENSHOT_START:%d:%d:%lu", width, height, static_cast<unsigned long>(size))) return;
  // ~48 KB in one go is exactly the sustained write that trips the short-write behaviour, so the
  // END marker must not be sent if the payload was cut short: a truncated frame with a valid
  // trailer looks complete to the host. 15 s without progress matches SerialTransferDevice.
  if (writeAll(frame, size, 15000)) {
    reply("SCREENSHOT_END");
  } else {
    reply("SCREENSHOT_ERROR:transfer stalled");
  }
}

#if SERIAL_TEST_API
void begin(GfxRenderer& renderer) {
  testRenderer = &renderer;
  HalGPIO::setSyntheticButtons(&playPresses);
}

void service() {
  lightsleeptest::service();
  serviceTap();
  serviceEvents();
  serviceIdle();
}

bool commandPending() { return idleGate.active() || lightsleeptest::keepsAwake(); }

bool owesNetworkAnswer() { return idleGate.waiting() && wire::onNetwork(); }

bool readyForCommand() { return !tapUnderway; }

void notePopup(const char* text) { noteText(popupProbe, -1, text); }

void notePopupContinued() {
  const uint32_t frames = display.framesShipped();
  portENTER_CRITICAL(&probeMux);
  if (popupProbe.set && frames > 0) popupProbe.frames = frames - 1;  // the frame just shipped is the popup's own
  portEXIT_CRITICAL(&probeMux);
}

void noteSelection(const int index, const char* label) { noteText(selectionProbe, index, label); }

void noteBuildDone(const int spineIndex, const int pageCount) {
  portENTER_CRITICAL(&probeMux);
  const uint8_t next = static_cast<uint8_t>((buildTail + 1) % kBuildRing);
  if (next != buildHead) {
    buildRing[buildTail] = BuildDone{static_cast<int16_t>(spineIndex), static_cast<uint16_t>(pageCount)};
    buildTail = next;
  }
  portEXIT_CRITICAL(&probeMux);
}

void noteFontInstalled(const char* family, const bool ok) {
  portENTER_CRITICAL(&probeMux);
  const uint8_t next = static_cast<uint8_t>((fontTail + 1) % kFontRing);
  if (next != fontHead) {
    FontInstalled& entry = fontRing[fontTail];
    snprintf(entry.family, sizeof(entry.family), "%s", family ? family : "");
    entry.ok = ok;
    fontTail = next;
  }
  portEXIT_CRITICAL(&probeMux);
}

bool isTestBook(const std::string_view path) {
  // In any case: FAT folds it, and the file browser opens the folder a test names /test/ as /TEST/.
  constexpr std::string_view kFolder = "/test/";
  return path.size() >= kFolder.size() &&
         std::equal(kFolder.begin(), kFolder.end(), path.begin(), [](const char want, const char got) {
           return want == std::tolower(static_cast<unsigned char>(got));
         });
}

#endif  // SERIAL_TEST_API

}  // namespace SerialTestApi
