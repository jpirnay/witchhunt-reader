#include <Arduino.h>
#include <BitmapHelpers.h>
#include <BoardConfig.h>
#include <CacheAtRest.h>
#include <CooperativeAbort.h>
#include <Epub.h>
#include <Epub/BookFonts.h>
#include <Epub/BookMetadataCache.h>
#include <Epub/CjkLineBreak.h>
#include <Epub/Section.h>
#include <Epub/WordShapeCache.h>
#include <FailedSaves.h>
#include <FileReplace.h>
#include <FirmwareFiles.h>
#include <FlashArea.h>
#include <FontCacheManager.h>
#include <FontDecompressor.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalI2cBus.h>
#include <HalPowerManager.h>
#include <HalSpiBus.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
// Board-support layer, linked only into the LilyGo env (see its lib_deps).
#if defined(FREEINK_DEVICE_LILYGO) && FREEINK_DEVICE_LILYGO
#include <BoardT5S3.h>
#endif
#include <I18n.h>
#include <JsonFile.h>
#include <Logging.h>
#include <Memory.h>
#include <PowerWatch.h>
#include <SPI.h>
#include <WiFi.h>
#include <builtinFonts/all.h>
#include <esp_heap_caps.h>
#include <esp_private/esp_clk.h>
#include <esp_wifi.h>
#include <soc/rtc.h>

#include <algorithm>
#include <cstring>
#include <iterator>

#include "BleRadio.h"
#include "BookCacheReset.h"
#include "BookReaderSettings.h"
#include "BookmarkStore.h"
#include "BootDiagnostics.h"
#include "BootloaderCopy.h"
#include "ButtonActionCaps.h"
#include "ButtonEventManager.h"
#include "CardLog.h"
#include "CjkUiFonts.h"
#include "CjkUiPack.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DarkMode.h"
#include "DarkModeNow.h"
#include "GestureEventManager.h"
#include "GlobalBookmarkIndex.h"
#include "HyphenationPacks.h"
#include "KOReaderCredentialStore.h"
#include "LowBattery.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "PanelRest.h"
#include "ReadingSessionTracker.h"
#include "ReadingStats.h"
#include "RecentBooksStore.h"
#include "SdCardFontSystem.h"
#include "SerialBuffers.h"
#include "SerialTestApi.h"
#include "SerialTestWire.h"
#include "SilentRestart.h"
#include "TouchGate.h"
#include "UiFontScale.h"
#include "UpdateTrial.h"
#include "WeatherSettingsStore.h"
#include "WifiCredentialStore.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/boot_sleep/SleepActivity.h"
#include "activities/boot_sleep/SleepPictureDrive.h"
#include "activities/reader/KOReaderAutoSync.h"
#include "activities/reader/KOReaderSyncWorker.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/settings/SdFirmwareUpdateActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "images/LoadingIcon.h"
#include "network/OtaBootSwitch.h"
#include "network/TcpDontFragment.h"
#include "network/WifiFallback.h"
#include "network/WifiJoinTally.h"
#include "network/WifiJoinWatch.h"
#include "network/WifiScanRetry.h"
#include "network/WifiSessionEnd.h"
#include "platform/UsbSerialJtagHandoff.h"
#include "util/ButtonNavigator.h"
#include "util/PluginEvents.h"
#include "util/PluginReaderEvents.h"
#include "util/ScreenshotUtil.h"
#include "util/SerialLineBuffer.h"
#include "util/Timezones.h"
#include "util/ToggleNotice.h"
#include "util/WakeTrace.h"

#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
#include <BootHeapProbe.h>
// Static-init heap probes bracketing this TU's globals (slots 4/5); see BootHeapProbe.h.
static BootHeapProbe s_probeMainFirst(4);
#endif
// Declared before mappedInputManager: the mapper holds a renderer reference for
// the live-orientation touch transform, and globals in one TU are constructed in
// declaration order.
GfxRenderer renderer(display);
MappedInputManager mappedInputManager(gpio, renderer);
ButtonEventManager buttonEventManager(mappedInputManager);
GestureEventManager gestureEventManager(mappedInputManager, renderer);

// Lets lib-layer long tasks (image decoders) bail out mid-work so a queued button
// press is serviced on the next main-loop pass. Installed once in setup(). A tap stops
// only what is taken up again by itself (CooperativeAbort::TapStopsJob).
static bool hasPendingKeyInput() { return mappedInputManager.hasPendingKey(); }
static bool hasPendingTapInput() { return mappedInputManager.hasPendingInput(); }

ButtonEventManager& globalButtonEvents() { return buttonEventManager; }
ActivityManager activityManager(renderer, mappedInputManager);
FontDecompressor fontDecompressor;
SdCardFontSystem sdFontSystem;
FontCacheManager fontCacheManager(renderer.getFontMap(), renderer.getSdCardFonts(), renderer.getSdCardFontAliases());

// Fonts
EpdFont serif14RegularFont(&serif_14_regular);
EpdFont serif14BoldFont(&serif_14_bold);
EpdFont serif14ItalicFont(&serif_14_italic);
EpdFont serif14BoldItalicFont(&serif_14_bolditalic);
EpdFontFamily serif14FontFamily(&serif14RegularFont, &serif14BoldFont, &serif14ItalicFont, &serif14BoldItalicFont);
EpdFont serif10RegularFont(&serif_10_regular);
EpdFont serif10BoldFont(&serif_10_bold);
EpdFont serif10ItalicFont(&serif_10_italic);
EpdFont serif10BoldItalicFont(&serif_10_bolditalic);
EpdFontFamily serif10FontFamily(&serif10RegularFont, &serif10BoldFont, &serif10ItalicFont, &serif10BoldItalicFont);
EpdFont serif12RegularFont(&serif_12_regular);
EpdFont serif12BoldFont(&serif_12_bold);
EpdFont serif12ItalicFont(&serif_12_italic);
EpdFont serif12BoldItalicFont(&serif_12_bolditalic);
EpdFontFamily serif12FontFamily(&serif12RegularFont, &serif12BoldFont, &serif12ItalicFont, &serif12BoldItalicFont);
EpdFont serif16RegularFont(&serif_16_regular);
EpdFont serif16BoldFont(&serif_16_bold);
EpdFont serif16ItalicFont(&serif_16_italic);
EpdFont serif16BoldItalicFont(&serif_16_bolditalic);
EpdFontFamily serif16FontFamily(&serif16RegularFont, &serif16BoldFont, &serif16ItalicFont, &serif16BoldItalicFont);
EpdFont serif18RegularFont(&serif_18_regular);
EpdFont serif18BoldFont(&serif_18_bold);
EpdFont serif18ItalicFont(&serif_18_italic);
EpdFont serif18BoldItalicFont(&serif_18_bolditalic);
EpdFontFamily serif18FontFamily(&serif18RegularFont, &serif18BoldFont, &serif18ItalicFont, &serif18BoldItalicFont);

EpdFont notosans10RegularFont(&notosans_10_regular);
EpdFont notosans10BoldFont(&notosans_10_bold);
EpdFont notosans10ItalicFont(&notosans_10_italic);
EpdFont notosans10BoldItalicFont(&notosans_10_bolditalic);
EpdFontFamily notosans10FontFamily(&notosans10RegularFont, &notosans10BoldFont, &notosans10ItalicFont,
                                   &notosans10BoldItalicFont);
EpdFont notosans12RegularFont(&notosans_12_regular);
EpdFont notosans12BoldFont(&notosans_12_bold);
EpdFont notosans12ItalicFont(&notosans_12_italic);
EpdFont notosans12BoldItalicFont(&notosans_12_bolditalic);
EpdFontFamily notosans12FontFamily(&notosans12RegularFont, &notosans12BoldFont, &notosans12ItalicFont,
                                   &notosans12BoldItalicFont);
EpdFont notosans14RegularFont(&notosans_14_regular);
EpdFont notosans14BoldFont(&notosans_14_bold);
EpdFont notosans14ItalicFont(&notosans_14_italic);
EpdFont notosans14BoldItalicFont(&notosans_14_bolditalic);
EpdFontFamily notosans14FontFamily(&notosans14RegularFont, &notosans14BoldFont, &notosans14ItalicFont,
                                   &notosans14BoldItalicFont);
EpdFont notosans16RegularFont(&notosans_16_regular);
EpdFont notosans16BoldFont(&notosans_16_bold);
EpdFont notosans16ItalicFont(&notosans_16_italic);
EpdFont notosans16BoldItalicFont(&notosans_16_bolditalic);
EpdFontFamily notosans16FontFamily(&notosans16RegularFont, &notosans16BoldFont, &notosans16ItalicFont,
                                   &notosans16BoldItalicFont);
EpdFont notosans18RegularFont(&notosans_18_regular);
EpdFont notosans18BoldFont(&notosans_18_bold);
EpdFont notosans18ItalicFont(&notosans_18_italic);
EpdFont notosans18BoldItalicFont(&notosans_18_bolditalic);
EpdFontFamily notosans18FontFamily(&notosans18RegularFont, &notosans18BoldFont, &notosans18ItalicFont,
                                   &notosans18BoldItalicFont);

EpdFont smallFont(&notosans_8_regular);
EpdFontFamily smallFontFamily(&smallFont);

#if FREEINK_DEVICE_MURPHY
EpdFont murphySmall6Font(&notosans_6_regular);
EpdFontFamily murphySmall6FontFamily(&murphySmall6Font);

EpdFont ui8RegularFont(&inter_ui_8_regular);
EpdFont ui8BoldFont(&inter_ui_8_bold);
EpdFontFamily ui8FontFamily(&ui8RegularFont, &ui8BoldFont);
#endif

EpdFont ui10RegularFont(&inter_ui_10_regular);
EpdFont ui10BoldFont(&inter_ui_10_bold);
EpdFontFamily ui10FontFamily(&ui10RegularFont, &ui10BoldFont);

EpdFont ui12RegularFont(&inter_ui_12_regular);
EpdFont ui12BoldFont(&inter_ui_12_bold);
EpdFontFamily ui12FontFamily(&ui12RegularFont, &ui12BoldFont);

// Only reachable through the LARGE step of the UI font ladder (see applyUiFontScale()).
EpdFont ui14RegularFont(&inter_ui_14_regular);
EpdFont ui14BoldFont(&inter_ui_14_bold);
EpdFontFamily ui14FontFamily(&ui14RegularFont, &ui14BoldFont);

// SilentRestart.h definitions. RTC_NOINIT survives ESP.restart() but not power loss.
RTC_NOINIT_ATTR uint32_t silentRebootMagic;
RTC_NOINIT_ATTR uint32_t silentRebootTarget;
// Whether the light was actually lit when a silent reboot was armed.
//
// A silent reboot is the firmware's own decision, so the device must come back looking
// exactly as it left -- and "was the light on" is a question only the hardware can answer.
// SETTINGS.frontlightOn cannot: JsonSettingsIO saves it as a stored PREFERENCE that
// deliberately survives a trip to a board with no light, so after a wake that left the light
// off (Restore Light on Wake disabled) it still reads 1 while the panel is dark. Reading it
// on the silent path turned the light on unasked at the next maintenance reboot.
RTC_NOINIT_ATTR uint32_t silentRebootLightOn;
// The slide switch position last applied when a silent reboot was armed (applySlideSwitch()): the switch has not moved
// since, so what it is bound to stays as the reader left it on the screen. Any other value: none applied yet.
RTC_NOINIT_ATTR uint32_t silentRebootSlideSwitch;
constexpr uint32_t SLIDE_SWITCH_APPLIED_OFF = 0x511DE000;
constexpr uint32_t SLIDE_SWITCH_APPLIED_ON = 0x511DE001;
RTC_NOINIT_ATTR uint32_t heapRecoveryRestartLatch;
// Single-shot latch for the boot-time heap integrity recovery restart.
// Prevents an infinite reset loop if the heap is still corrupt after one clean restart.
RTC_NOINIT_ATTR uint32_t heapCorruptionBootLatch;
constexpr uint32_t SILENT_REBOOT_MAGIC = 0xC1EAB007;
constexpr uint32_t SILENT_REBOOT_TARGET_HOME = 0;
constexpr uint32_t SILENT_REBOOT_TARGET_READER = 1;
// Boot straight back into the USB serial file-transfer activity. Armed (without
// restarting) while that activity is open, so the unavoidable C3 USB-Serial/JTAG
// reset that fires when a host opens the port lands back in the activity instead
// of Home — making the transfer reset-tolerant. See armSerialTransferReboot().
constexpr uint32_t SILENT_REBOOT_TARGET_SERIAL_TRANSFER = 2;
// Boot into the clock settings screen after a timezone-detection WiFi session
// (WiFi teardown fragments the heap; need a clean reboot before re-entering the UI).
constexpr uint32_t SILENT_REBOOT_TARGET_CLOCK_SETTINGS = 3;
// Sleep was requested while the display framebuffers were released (web server
// session frees both for WiFi heap). SleepActivity cannot render without a
// framebuffer, so reboot to reestablish it and finish the sleep transition right
// after setup(). Two targets so fromTimeout survives the reboot (it gates
// "Quick Resume on Timeout").
constexpr uint32_t SILENT_REBOOT_TARGET_SLEEP = 4;
constexpr uint32_t SILENT_REBOOT_TARGET_SLEEP_TIMEOUT = 5;
// Boot into the KOReader settings screen after an auth/register WiFi session, so
// the user lands back where they started instead of on Home.
constexpr uint32_t SILENT_REBOOT_TARGET_KOREADER_SETTINGS = 6;
// Boot into Settings after a settings action left the radio up on its way out
// (the WiFi Networks picker, Weather's city search), so the user lands back where
// they started instead of on Home.
constexpr uint32_t SILENT_REBOOT_TARGET_SETTINGS = 7;
// Boot into File Transfer, on its OPDS Browser row, after Back left an OPDS catalog
// session, so the user lands where they opened the browser instead of on Home.
constexpr uint32_t SILENT_REBOOT_TARGET_FILE_TRANSFER_OPDS = 8;
// Boot into the OPDS browser or USB Drive, picked in File Transfer while the radio was
// up (a Join Network the user backed out of), so the choice survives the restart that
// ends the WiFi session. USB Transfer uses SILENT_REBOOT_TARGET_SERIAL_TRANSFER.
constexpr uint32_t SILENT_REBOOT_TARGET_OPDS_BROWSER = 9;
constexpr uint32_t SILENT_REBOOT_TARGET_USB_DRIVE = 10;
// Boot into File Transfer, on its Calibre Wireless row, after Back left a Calibre
// session (or the join it starts with), as SILENT_REBOOT_TARGET_FILE_TRANSFER_OPDS does
// for the OPDS browser.
constexpr uint32_t SILENT_REBOOT_TARGET_FILE_TRANSFER_CALIBRE = 11;
// Sleep was entered with plugin events waiting for a connection on a board that sends them from a clean boot
// (HalCapabilities::sendsSleepEventsFromCleanBoot): the sleep screen is up, and this boot sends the queue before the
// display takes its framebuffers, then restarts into SILENT_REBOOT_TARGET_SLEEP(_TIMEOUT) with sleepEventsSent set.
// Two targets so fromTimeout survives, as for those.
constexpr uint32_t SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS = 12;
constexpr uint32_t SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS_TIMEOUT = 13;
// Upper bound for the cold-boot sanity check on silentRebootTarget (RTC_NOINIT is
// uninitialized on power-up). Must equal the highest target above — keep it in
// sync when adding one, or the new target silently reads as HOME.
constexpr uint32_t SILENT_REBOOT_TARGET_MAX = SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS_TIMEOUT;
// Set by the sleep-events boot for the sleep it restarts into, read and cleared by that boot's setup(): the events went
// (or were tried) already, so that sleep neither queues sleep.enter again nor connects, and the screen painted before
// the first restart stays unless a download replaced a file. Any other value (a cold boot's garbage) means neither.
RTC_NOINIT_ATTR uint32_t sleepEventsSent;
constexpr uint32_t SLEEP_EVENTS_SENT_NO_DOWNLOAD = 0x5E0E5E01;
constexpr uint32_t SLEEP_EVENTS_SENT_DOWNLOADED = 0x5E0E5E02;
// Set by the first pass of a sleep that sends its events from a clean boot, just before it restarts into
// SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS, and read and cleared by that boot's setup(): the power button was up then,
// so any press the events boot sees is a new one. Any other value means the sleep's own hold may still be down, and a
// press counts only after a release (PowerWatch::start()'s releasedAtStart).
RTC_NOINIT_ATTR uint32_t sleepEventsPowerReleased;
constexpr uint32_t SLEEP_EVENTS_POWER_RELEASED = 0x5E0E5E10;
// The sleep under way ends in a power-off. Written by every enterDeepSleep() and read by the one a restart on the way
// into the sleep leads to (silentRestartToSleep(), the sleep-events boot), so those targets need no second set.
RTC_NOINIT_ATTR uint32_t sleepPowersOff;
constexpr uint32_t SLEEP_POWERS_OFF = 0x5E0E5E20;
// What this boot's sleep does about plugin events: the ordinary sleep sends them; the sleep a sleep-events boot
// restarted into has sent them, and knows whether a download replaced a file (a sleep image to draw again).
enum class SleepEventsPass : uint8_t { Send, SentNoDownload, SentDownloaded };
static SleepEventsPass sleepEventsPass = SleepEventsPass::Send;
constexpr uint32_t HEAP_RECOVERY_RESTART_LATCH_MAGIC = 0x48EA9C01;

// How the device is coming back to life, resolved once at boot. Both resume
// flows suppress the splash and leave the panel holding its pre-boot frame; a
// plain boot shows the splash. See setup() for the resolution.
enum class BootResume : uint8_t {
  Splash,       // cold boot, flash, panic, or plain reboot
  Silent,       // heap-defrag ESP.restart() (RTC flag; lost on power loss)
  QuickResume,  // wake from a quick-resume deep sleep (SD flag; survives power loss)
  // Wake from a plain deep sleep that is heading straight back into the reader. Distinct from
  // QuickResume because it paints NOTHING at boot: the X3's one mandatory post-begin() full
  // sync (~2.3 s) is reserved for the page itself rather than spent on an interstitial. There
  // is no saved frame on this path — enterDeepSleep() only persists one for Quick Resume.
  ReaderResume,
};

// Latched true once enterDeepSleep() commits to sleeping, before it tears down
// the current activity. WiFi activities call silentRestart() in onExit() to
// clear heap fragmentation on the way out, but deep sleep is a full chip reset
// on wake and already clears the heap, so rebooting here would just power the
// device back up against the user's sleep gesture. Never cleared:
// startDeepSleep() does not return, so a set latch only ends at the wakeup reset.
static bool deepSleepInProgress = false;

bool deepSleepSupersedesRestart() { return deepSleepInProgress; }

// What applySlideSwitch() last applied: the binding and the position, -1 before its first pass.
static int slideSwitchAppliedAction = -1;
static int slideSwitchAppliedOn = -1;

// Arms the RTC flags setup() reads back after a silent reboot. Single entry point so a new
// restart target cannot forget to capture the live light state along with the destination.
static void armSilentReboot(const uint32_t target) {
  silentRebootTarget = target;
  silentRebootLightOn = Frontlight.isOn() ? 1u : 0u;
  silentRebootSlideSwitch = slideSwitchAppliedOn < 0    ? 0u
                            : slideSwitchAppliedOn == 0 ? SLIDE_SWITCH_APPLIED_OFF
                                                        : SLIDE_SWITCH_APPLIED_ON;
  silentRebootMagic = SILENT_REBOOT_MAGIC;
}

// The last step before every planned ESP.restart() whose card is still ours: a flash area held in PSRAM (a board
// without a usable `spiffs` partition) writes what changed to its card file, as before deep sleep, so the language
// slot, the font cache and the glyphs rendered so far outlive the restart. Nothing is written when nothing changed;
// on the partition this does nothing.
void restartKeepingFlashArea() {
  FlashArea::sync();
  card_log::flush();
  delay(50);
  ESP.restart();
}

void silentRestart() {
  if (deepSleepInProgress) return;  // sleeping supersedes the heap-defrag reboot
  // ESP.restart() bypasses activity onExit(), so flush any in-flight reading
  // session manually — otherwise a heap-defrag reboot mid-read loses the session.
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_HOME);
  LOG_DBG("MAIN", "Silent restart (target=home)");
  restartKeepingFlashArea();
}

void silentRestartToReader() {
  if (deepSleepInProgress) return;  // sleeping supersedes the heap-defrag reboot
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_READER);
  LOG_DBG("MAIN", "Silent restart (target=reader)");
  restartKeepingFlashArea();
}

void silentRestartToClockSettings() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_CLOCK_SETTINGS);
  LOG_DBG("MAIN", "Silent restart (target=clock-settings)");
  restartKeepingFlashArea();
}

void silentRestartToKOReaderSettings() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_KOREADER_SETTINGS);
  LOG_DBG("MAIN", "Silent restart (target=koreader-settings)");
  restartKeepingFlashArea();
}

void silentRestartToSettings() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_SETTINGS);
  LOG_DBG("MAIN", "Silent restart (target=settings)");
  restartKeepingFlashArea();
}

void silentRestartToFileTransferOpds() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_FILE_TRANSFER_OPDS);
  LOG_DBG("MAIN", "Silent restart (target=file-transfer-opds)");
  restartKeepingFlashArea();
}

void silentRestartToFileTransferCalibre() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_FILE_TRANSFER_CALIBRE);
  LOG_DBG("MAIN", "Silent restart (target=file-transfer-calibre)");
  restartKeepingFlashArea();
}

void silentRestartToOpdsBrowser() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_OPDS_BROWSER);
  LOG_DBG("MAIN", "Silent restart (target=opds-browser)");
  restartKeepingFlashArea();
}

void silentRestartToSerialTransfer() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_SERIAL_TRANSFER);
  LOG_DBG("MAIN", "Silent restart (target=serial-transfer)");
  restartKeepingFlashArea();
}

void silentRestartToUsbDrive() {
  if (deepSleepInProgress) return;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_USB_DRIVE);
  LOG_DBG("MAIN", "Silent restart (target=usb-drive)");
  restartKeepingFlashArea();
}

bool heapRecoveryRestartAvailable() {
  if (deepSleepInProgress) return false;  // sleeping supersedes the heap-defrag reboot
  // The buffer is kept away for the network test port's sake, and would be after a restart too.
  if (display.secondaryStaysReleased()) return false;
  if (heapRecoveryRestartLatch == HEAP_RECOVERY_RESTART_LATCH_MAGIC) {
    LOG_ERR("MAIN", "Heap-recovery restart suppressed by safety latch");
    return false;
  }
  return true;
}

bool trySilentRestartToReaderForHeapRecovery() {
  if (!heapRecoveryRestartAvailable()) return false;
  heapRecoveryRestartLatch = HEAP_RECOVERY_RESTART_LATCH_MAGIC;
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_READER);
  LOG_ERR("MAIN", "Silent restart (target=reader, heap recovery)");
  restartKeepingFlashArea();
  return true;
}

// Restart as part of an in-progress sleep transition: setup() reestablishes the
// framebuffers, then routes straight back into enterDeepSleep(). No
// deepSleepInProgress guard — this restart IS the sleep path, not a competing
// heap-defrag reboot.
static void silentRestartToSleep(bool fromTimeout) {
  globalReadingSessionTracker().end();
  armSilentReboot(fromTimeout ? SILENT_REBOOT_TARGET_SLEEP_TIMEOUT : SILENT_REBOOT_TARGET_SLEEP);
  LOG_INF("MAIN", "Silent restart (target=sleep, framebuffers released, fromTimeout=%d)", fromTimeout ? 1 : 0);
  restartKeepingFlashArea();
}

void restartToHomeAfterStorageHandoff() {
  if (deepSleepInProgress) return;  // sleeping supersedes the storage-handoff reboot
  globalReadingSessionTracker().end();
  armSilentReboot(SILENT_REBOOT_TARGET_HOME);
  LOG_DBG("MAIN", "Restart after storage handoff (target=home)");
  // Held to the restart: Back can come while the screen that offers it is still being refreshed.
  RenderLock lock;
  GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
  delay(50);
  // Give the shared USB PHY back to Serial/JTAG before resetting, or the host
  // is left enumerating an OTG device that the reboot destroys.
  handoffUsbOtgToSerialJtag();
  // flash-area: no sync here. The card was the USB host's, and this mount's view of it is stale. The area was synced
  // before the card went to the host (UsbDriveActivity), and nothing writes it in USB Drive.
  ESP.restart();
}

void armSerialTransferReboot() {
  // Does NOT restart — just arms the RTC target so that *if* the device resets
  // (the C3 hardware reset that fires when a host opens the USB serial port),
  // setup() routes straight back into the serial-transfer activity. Re-armed on
  // every entry into that activity (setup() read-and-clears the magic).
  armSilentReboot(SILENT_REBOOT_TARGET_SERIAL_TRANSFER);
}

void disarmSerialTransferReboot() {
  // Clear the arm on a clean exit so the next plain reboot shows Home as usual.
  if (silentRebootMagic == SILENT_REBOOT_MAGIC && silentRebootTarget == SILENT_REBOOT_TARGET_SERIAL_TRANSFER) {
    silentRebootMagic = 0;
    silentRebootTarget = 0;
  }
}

// ---- Retained-frame persistence across deep sleep ----
//
// Deep sleep loses the framebuffer (and the SDK's previous-frame copy) with the power domain, so
// anything the wake path wants to composite onto must be persisted to SD first.
//
// Two sleeps save one, and the wake paints it before the book opens (setup(), BootResume::QuickResume):
// - Quick Resume keeps the last page on screen during deep sleep (just overlaid with a moon icon), and saves it after
//   the moon is up (saveSleepFrameBuffer).
// - Every other sleep screen, sleeping from the reader, saves the page before the sleep screen draws over it
//   (saveWakePage), where that paint can run while the book opens.
// Otherwise nothing is saved and the wake paints nothing before the reader's own page, because a frame painted first
// would spend the X3's one mandatory post-wake full sync and hold the page behind it (see enterDeepSleep). The
// presence of this file is therefore also what setup() uses to tell the resume flows apart.
constexpr char SLEEP_FRAME_FILE[] = "/.crosspoint/sleep_frame.bin";

// Writes the write buffer as it is on the glass; loadSleepFrameBuffer() converts back for the wake's polarity. With
// `drawnIn`, one more byte follows the frame: the orientation the page was drawn in. A frame without it was drawn in
// portrait (Quick Resume's moon, drawn after the reader put portrait back). False, and no file, when it could not be
// written whole.
static bool writeSleepFrame(const GfxRenderer::Orientation* drawnIn = nullptr) {
  FsFile file;
  if (!Storage.openFileForWrite("SLP", SLEEP_FRAME_FILE, file)) {
    return false;
  }
  const size_t bufferSize = renderer.getBufferSize();
  const bool invert = DarkMode::glassDiffersFromBuffer(renderer.isOutputInverted());
  if (invert) renderer.invertScreen();
  size_t written = file.write(renderer.getFrameBuffer(), bufferSize);
  if (invert) renderer.invertScreen();
  if (drawnIn != nullptr && written == bufferSize) {
    const uint8_t orientation = static_cast<uint8_t>(*drawnIn);
    written += file.write(&orientation, 1);
  }
  file.close();
  const size_t expected = bufferSize + (drawnIn != nullptr ? 1 : 0);
  if (written == expected) return true;
  LOG_DBG("MAIN", "Sleep frame save short write: %u/%u", static_cast<unsigned>(written),
          static_cast<unsigned>(expected));
  Storage.remove(SLEEP_FRAME_FILE);
  return false;
}

// Quick Resume. Runs after the sleep screen's moon refresh, whose displayBuffer() ended in a swap: the write buffer is
// now the frame displayed BEFORE it, the reader page without the moon. That is the frame to restore. The wake draws
// its loading icon where the moon was (both opaque, same size and place), so the missing moon changes nothing. Do NOT
// syncWriteBufferFromDisplayed() first: that saves the moon frame, and where the moon was drawn onto a stale write
// buffer (docs/future_work/display-and-refresh.md, D3) it saves the stale page instead of this one. With the secondary
// released there is no swap, and this buffer holds the moon frame itself.
static void saveSleepFrameBuffer() { writeSleepFrame(); }

// Any other sleep screen, sleeping from the reader: the page on the glass, before the sleep screen draws over it. Only
// where the wake's paint of it runs while the book opens (HalDisplay::cardReadableDuringRefresh()): elsewhere a page
// painted before the book opens holds the wake for a whole refresh first. And only while the displayed frame is known:
// the secondary holds something else after a lend came back or a reallocation, and is not the glass under Dark Mode's
// inversion (secondaryHoldsFrameOnScreen()). The wake then paints nothing before the reader's page, as before. A
// protected book's page is saved like any other, in the clear as Quick Resume's frame is (docs/design/cache-cipher.md,
// "What stays plain": the owner's decision).
static bool saveWakePage() {
  if (!display.cardReadableDuringRefresh()) return false;
  RenderLock lock{RenderLock::ExclusiveActivityAccess{}};
  if (!renderer.secondaryHoldsFrameOnScreen()) return false;
  renderer.syncWriteBufferFromDisplayed();
  // The reader's, still current: the reader has not exited yet (goToSleep() is next).
  const GfxRenderer::Orientation drawnIn = renderer.getOrientation();
  return writeSleepFrame(&drawnIn);
}

// Restores the previously saved framebuffer into the display buffer, and the orientation its page was drawn in
// (portrait when the file does not say). Returns false if the file is missing or the size does not match — in that
// case the caller should fall back to a boot screen. The file is always removed (success or failure) so a future cold
// boot does not see a stale frame.
static bool loadSleepFrameBuffer(GfxRenderer::Orientation& drawnIn) {
  drawnIn = GfxRenderer::Portrait;
  FsFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) {
    return false;
  }
  const size_t bufferSize = display.getBufferSize();
  const size_t fileSize = file.size();
  const int bytesRead = file.read(display.getFrameBuffer(), bufferSize);
  uint8_t orientation = GfxRenderer::Portrait;
  const bool hasOrientation = fileSize == bufferSize + 1 && file.read(&orientation, 1) == 1 &&
                              orientation <= GfxRenderer::LandscapeCounterClockwise;
  file.close();
  Storage.remove(SLEEP_FRAME_FILE);
  if (hasOrientation) drawnIn = static_cast<GfxRenderer::Orientation>(orientation);
  if ((fileSize != bufferSize && !hasOrientation) || bytesRead < 0 || static_cast<size_t>(bytesRead) != bufferSize) {
    LOG_DBG("MAIN", "Quick Resume frame size mismatch (file=%u, read=%d, expected=%u)", static_cast<unsigned>(fileSize),
            bytesRead, static_cast<unsigned>(bufferSize));
    return false;
  }
  // The file holds the glass (saveSleepFrameBuffer); boot has set this wake's polarity already (setupDisplayAndFonts).
  if (DarkMode::glassDiffersFromBuffer(renderer.isOutputInverted())) renderer.invertScreen();
  return true;
}

// Earliest millis() value at which a held-power-button press is allowed to trigger sleep.
// Set near the end of setup() so a wake-press held a bit too long does not bounce straight
// back into deep sleep before the user sees the page.
static unsigned long allowSleepAt = 0;

// ---- Leftover wake-press guard ---------------------------------------------------------
// The wake press is usually STILL HELD when setup() finishes. Nothing on screen confirms
// that the gesture was accepted (a reader resume deliberately paints nothing until the page
// lands — see BootResume::ReaderResume), so the user keeps holding "to be sure".
//
// setup() used to answer that by blocking on gpio.waitForStablePowerRelease(). That charged
// the user's finger straight to the boot: measured on X4, the `rel` phase cost 1290 ms and
// 3050 ms on two long-hold wakes, against 200 ms — the stability tail alone — on a wake the
// user had already released. Same firmware, same book: 6.8 s to the page versus 3.9 s. The
// hold was not slow to *register*, it was slow because holding is what stalled the boot.
//
// So boot no longer waits. This latch swallows the leftover press from the main loop
// instead, which preserves the one thing the wait was for: the release bounce (10-50 ms on
// these switches, well past InputManager's 5 ms debounce) must not reach the press-type FSM
// as a second click, which on a device with double-click-to-sleep configured would put it
// straight back to sleep.
//
// Serviced by serviceBootPowerRelease(), defined below BootDiag::markPhase().
static bool bootPowerReleasePending = false;
static unsigned long bootPowerReleasedSince = 0;

// The render passes before setup() chose the first screen; see confirmUpdateOnFirstScreen().
static uint32_t renderPassesBeforeFirstScreen = 0;

static void logStartupMemory(const char* stage) {
  const uint32_t freeHeap = esp_get_free_heap_size();
  const uint32_t minFree = esp_get_minimum_free_heap_size();
  const uint32_t free8bit = heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  const uint32_t largest8bit = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  const uint32_t freeInternal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t largestInternal = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);

  LOG_INF("MEM", "Startup[%s] free=%lu min=%lu 8bit=%lu largest8=%lu internal=%lu largestInternal=%lu", stage,
          static_cast<unsigned long>(freeHeap), static_cast<unsigned long>(minFree),
          static_cast<unsigned long>(free8bit), static_cast<unsigned long>(largest8bit),
          static_cast<unsigned long>(freeInternal), static_cast<unsigned long>(largestInternal));
}

// The boot phase trace, the wake-gate verdict and the sleep breadcrumb all live in
// BootDiagnostics now, so BootDiagnosticsActivity can render them on device — a reporter
// without a serial monitor could not read any of it before, and a battery-powered device
// never even opens the log wire. Only the BootPhase name is pulled in unqualified: it
// appears at fourteen call sites through setup() and reads better unqualified there.
using BootDiag::BootPhase;

// One full sync on the X3 once it has come to rest after heavy use (PanelRest.h, #1180). loop() notes the refreshes on
// every pass; this runs in its idle branch only, so never under a held key or while a screen counts as busy
// (Activity::preventAutoSleep: a chapter being laid out for the reader to wait on, a web server). It follows the
// Thorough full refresh setting: who turned the long refresh off gets none here either.
static PanelRest panelRest;

static void refreshRestedPanel() {
  if (!HalCapabilities::panelNeedsHalfRefreshSettle() || SETTINGS.thoroughFullRefresh == 0) return;
  if (!panelRest.due(millis())) return;
  if (renderer.getFrameBuffer() == nullptr || activityManager.busyReason(false) != nullptr) return;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) return;
    renderer.requestPanelSync();
  }
  panelRest.restart();
  LOG_INF("MAIN", "Panel at rest after heavy use: one full sync (%s)", activityManager.currentActivityName());
  // As Force Refresh does it: a reader draws its page again, everything else shows its frame again.
  if (activityManager.handleForcedRefresh(HalDisplay::HALF_REFRESH)) return;
  {
    RenderLock lock;
    if (activityManager.ensureWriteBufferShowsPanel("Rested panel")) {
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      return;
    }
  }
  // The frame on the panel is not known (a buffer back from a lend, Home after loading its covers), and nobody asked
  // for this refresh, so it must not flash an older screen: the screen draws itself.
  renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
  activityManager.requestUpdate();
}

// The panel's booster powered down once the device has gone idle (for the board's
// HalCapabilities::panelIdlePowerOffAfterMs), and again after each render pass drawn while it stays
// idle (the minute clock, a cover that finished loading), on the boards whose driver keeps it up
// after a refresh (HalCapabilities::powersPanelOffWhenIdle). A frame that is
// still on its way out, or a pass in flight, waits for a later idle tick: the loop never stalls
// behind a render for this. A frame painted outside render() follows input, which starts a new
// idle period, but for refreshRestedPanel()'s: so the frames shipped are asked too. Loop task only.
static void powerOffPanelWhenIdle(const unsigned long lastActivityMs) {
  if (!HalCapabilities::powersPanelOffWhenIdle()) return;
  if (millis() - lastActivityMs < HalCapabilities::panelIdlePowerOffAfterMs()) return;
  static unsigned long offAfterActivityAt = 0;
  static uint32_t offAfterPass = 0;
  static uint32_t offAfterFrame = 0;
  static bool off = false;
  const uint32_t passes = activityManager.renderPassCount();
  const uint32_t frames = display.framesShipped();
  if (off && offAfterActivityAt == lastActivityMs && offAfterPass == passes && offAfterFrame == frames) return;
  if (activityManager.busyReason(false) != nullptr) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  display.powerOffPanelBetweenFrames();
  // The T5S3's panel rests for half a second after some refreshes; the call leaves it alone then.
  if (display.panelNeedsChip()) return;
  offAfterActivityAt = lastActivityMs;
  offAfterPass = passes;
  offAfterFrame = frames;
  off = true;
}

// The EEGO A4's panel goes down after every refresh, not only once the device idles (HalCapabilities::
// panelRestsPoweredOff): a screen that holds the loop awake, such as a web server or the USB drive, leaves it powered
// for as long as it is up. Called on every pass of the loop, whatever it is doing; the driver keeps the time, so
// the calls only have to come often enough. As above, a frame on its way out waits for a later pass. Loop task only.
static void restPanelAfterRefresh() {
  if (!HalCapabilities::panelRestsPoweredOff()) return;
  constexpr unsigned long CHECK_EVERY_MS = 100;
  static unsigned long lastCheckMs = 0;
  if (millis() - lastCheckMs < CHECK_EVERY_MS) return;
  lastCheckMs = millis();
  if (activityManager.busyReason(false) != nullptr) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  display.restPanel();
}

// Poll the raw power pin and keep the boot press away from the event system until it has
// been released for RELEASE_STABLE_MS. See the latch's declaration for why boot no longer
// blocks on this. Call once per loop tick, after ButtonEventManager has drained the sampler
// queue and before any power handling.
static void serviceBootPowerRelease() {
  if (!bootPowerReleasePending) return;
  // Same window waitForStablePowerRelease() used; the raw pin is read directly for the same
  // reason it did — the 5 ms debounce is too short for mechanical release bounce.
  constexpr unsigned long RELEASE_STABLE_MS = 200;
  const unsigned long now = millis();
  if (!HalGPIO::powerPinPressed()) {
    if (bootPowerReleasedSince == 0) bootPowerReleasedSince = now;
  } else {
    bootPowerReleasedSince = 0;
  }
  // Unconditional, including on the tick that clears the latch: drain() resets every FSM and
  // flushes the sampler's edge queue plus the pending press/release bits, so neither the boot
  // press, its release, nor the bounce that follows can be seen by loop() or by an activity.
  // It also keeps gpio.wasPressed(BTN_POWER) false, which is what stops the hold-to-sleep
  // timer in loop() from ever starting on the wake press.
  buttonEventManager.drain();
  if (bootPowerReleasedSince != 0 && now - bootPowerReleasedSince >= RELEASE_STABLE_MS) {
    bootPowerReleasePending = false;
    // Stamped here rather than in setup(), so `rel` in the boot trace still reports how long
    // the user kept holding past the point the device was ready — it just no longer costs
    // that time. Read it back with CMD:BOOTLOG, which now prints it after the fact.
    BootDiag::markPhase(BootPhase::PowerRelease);
    LOG_DBG("MAIN", "Wake press released at %lu ms (boot was not blocked on it)", now);
  }
}

// Whether GPIO13 (the X4 battery latch) stays HIGH through deep sleep, keeping the MCU
// powered at ~3-4 mA so the LP timer keeps running and RTC memory survives.
//
// Every path that sleeps must agree on this. It used to be computed only inside
// enterDeepSleep(), so the two early-boot "go straight back to sleep" paths took
// startDeepSleep()'s keepClockAlive=false default instead: one short tap on a sleeping
// device (or any spurious wake) was enough to have the wake gate reject the press and put
// the device back down with the battery latch CUT, converting "asleep, wakes on a tap"
// into "powered off, needs a hold long enough to carry the whole boot" — and losing the
// clock with it, because those paths also never called HalClock::saveBeforeSleep().
//
// Any board with a battery-backed RTC is excluded: it keeps time independently, so it
// never needs the LP timer held alive, and paying deep-sleep current to preserve one is
// pure waste. This was `!gpio.deviceIsX3()`, i.e. "the X3 is the only board with an RTC"
// — true while the X3 and X4 were the only two, and wrong the moment a third arrived.
// The X4 Pro's BM8563 and the T5S3's PCF8563 both answer yes here; on the X3 the answer
// is unchanged (DS3231), so the C3 keeps its existing behaviour byte for byte.
static bool keepClockAliveForSleep() { return SETTINGS.useClock && !HalCapabilities::hasHardwareRtc(); }

// Every deep sleep goes through here. Does not return.
static void startDeepSleep(const bool keepLpAlive, const bool cutBattery = false) {
  update_trial::beforeSleep();
  powerManager.startDeepSleep(gpio, keepLpAlive, cutBattery);
}

// Translate HalPowerManager's report of its own last steps into breadcrumb stages. The
// HAL cannot call BootDiag directly (it must not depend on app code), and startDeepSleep()
// does not return, so this is the only point at which "we got as far as arming the wake
// source" can be recorded at all.
static void onSleepStep(HalPowerManager::SleepStep step, unsigned long waitedMs, bool timedOut, bool storageLive) {
  using Step = HalPowerManager::SleepStep;
  switch (step) {
    case Step::RailsConfigured:
      BootDiag::markSleepStage(BootDiag::SleepStage::RailsConfigured);
      break;
    case Step::AwaitingRelease:
      BootDiag::markSleepStage(BootDiag::SleepStage::AwaitingRelease);
      break;
    case Step::ReleaseDone:
      BootDiag::noteReleaseWait(waitedMs, timedOut);
      // Persist ONLY on a timeout. The breadcrumb cannot carry this: on an X4 sleeping
      // with the latch cut the rail is gone before the next boot, and the C3 cannot tell a
      // reset press from a power-on, so without this the pathological case leaves no trace
      // at all. A timeout is also the one safe moment to write — the device is provably
      // still executing, whereas a clean release drops the rail immediately and a write
      // into a collapsing rail is how SD cards lose their FAT.
      if (timedOut) {
        BootDiag::persistReleaseTimeout(storageLive);
      }
      break;
    case Step::WakeArmed:
      BootDiag::markSleepStage(BootDiag::SleepStage::WakeArmed);
      break;
  }
}

// Maps the user's configured power-button sleep gesture(s) to the matching wake
// gesture(s), so waking mirrors however the device was put to sleep: a long hold
// wakes from a long-hold sleep, a double click wakes from a double-click sleep, and
// so on. Several can be configured at once (e.g. short AND long both power off), in
// which case any one of them wakes it. Relies on SETTINGS already having been loaded
// via loadStartupFromNvs() — btnShortPower/btnDoublePower/btnLongPower are NVS-backed
// specifically so this decision doesn't need the full settings file loaded from SD.
static HalGPIO::WakeGestures wakeGestureFromSettings() {
  using BA = CrossPointSettings::BUTTON_ACTION;
  HalGPIO::WakeGestures gestures;
  gestures.shortAllowed = SETTINGS.btnShortPower == BA::BTN_SLEEP;
  gestures.doubleClick = SETTINGS.btnDoublePower == BA::BTN_SLEEP;
  // Long-press-to-sleep is not user-remappable (loop()'s power-hold timer always owns
  // it, independent of btnLongPower's value — see the "not user-remappable" comment at
  // its call site), so long-hold-to-wake is unconditionally enabled to match.
  gestures.longHold = true;
  return gestures;
}

// Plugin events at sleep entry (util/PluginEvents.h): what was read is queued as reader.session and sleep.enter with
// the open book, then the queue goes out when that is worth a connection: Wi-Fi already up, or a queued event whose
// handler asks to connect ("connect", and sleep.enter always). The join is bounded (SLEEP_JOIN_TOTAL_MS), needs 20 %
// battery and a saved network, and never holds sleep up: a failed join or request just sleeps, and the queue goes on
// the next drain. Upstream CrossPoint's sleep delivery (PR #3114, Justin Mitchell).

// One network's share of a sleep join, and the whole of it: the last network, the scan and the other saved ones.
constexpr unsigned long SLEEP_JOIN_NETWORK_MS = 10000;
constexpr unsigned long SLEEP_JOIN_TOTAL_MS = 20000;

// Whether this sleep joins Wi-Fi to send queued events. Not when nothing queued wants a connection, the battery is
// under 20 %, no network is saved, or `backOff` and the sleep joins are backed off after failing
// (plugin_events::sleepJoinDue()), which counts this sleep as passed over. The X3/X4 events boot passes false: the
// first pass judged it, and the restart is paid for.
static bool sleepEventsWantJoin(const bool backOff) {
  if (!plugin_events::wantsConnectAny()) return false;
  if (powerManager.getBatteryPercentage() < 20) {
    LOG_INF("PEVT", "battery under 20 %%: events wait for the next connection");
    return false;
  }
  WIFI_STORE.loadFromFile();
  if (WIFI_STORE.getCredentials().empty()) {
    LOG_INF("PEVT", "no saved network to send events on");
    return false;
  }
  if (backOff && !plugin_events::sleepJoinDue()) {
    plugin_events::noteSleepJoinSkipped();
    return false;
  }
  return true;
}

// How a sleep join ended. Woken: `wakePressed` saw a press that wakes the device (sleepEventsWakePress()).
enum class SleepJoin : uint8_t { Connected, Failed, Woken };

static bool beforeDeadline(const unsigned long deadline) { return static_cast<long>(deadline - millis()) > 0; }

// Joins `cred` for SLEEP_JOIN_NETWORK_MS at most, and not past `deadline`. It gives up at the third report in a row
// that the network is missing (WifiJoinWatch): on the X3 an absent network reports at 2.4, 4.8 and 7.3 s, and a present
// one can miss a sweep or two first. The waits ask at the wake gate's own interval: PowerWatch's timer judges the
// press, but without one the asking is the reading, and each click of a double click, which can be shorter than 100 ms,
// must be seen. `wasMissing` is set to whether those reports ended it.
static SleepJoin joinForSleepEvents(const WifiCredential& cred, const unsigned long deadline, bool (*wakePressed)(),
                                    bool* wasMissing = nullptr) {
  LOG_INF("PEVT", "joining %s for plugin events (heap %u, largest %u)", cred.ssid.c_str(),
          static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getMaxAllocHeap()));
  WiFi.mode(WIFI_STA);
  WifiJoinWatch watch;
  watch.start();
  const unsigned long began = millis();
  WiFi.begin(cred.ssid.c_str(), cred.password.c_str());
  SleepJoin result = SleepJoin::Failed;
  while (beforeDeadline(deadline) && millis() - began < SLEEP_JOIN_NETWORK_MS) {
    HalSystem::feedWatchdog();
    if (WiFi.status() == WL_CONNECTED) {
      result = SleepJoin::Connected;
      break;
    }
    if (watch.networkMissing()) break;
    if (wakePressed()) {
      result = SleepJoin::Woken;
      break;
    }
    delay(WakeGate::POLL_INTERVAL_MS);
  }
  const bool missing = watch.networkMissing();
  if (wasMissing) *wasMissing = missing;
  watch.stop();
  if (result == SleepJoin::Failed && WiFi.status() == WL_CONNECTED) result = SleepJoin::Connected;
  if (result != SleepJoin::Failed) return result;
  if (missing) {
    LOG_INF("PEVT", "%s not found after %u sweeps (+%lu ms)", cred.ssid.c_str(),
            static_cast<unsigned>(wifi_join::MISSING_AFTER_REPORTS), millis() - began);
  } else {
    LOG_INF("PEVT", "%s: join timed out (+%lu ms)", cred.ssid.c_str(), millis() - began);
  }
  return SleepJoin::Failed;
}

// Stops a failed join for good, so that the scan gets the radio. Twice, because the core reconnects once after the
// first disconnect since boot whatever setAutoReconnect() says: WifiSelectionActivity::startWifiScan().
// The caller turns automatic reconnection on again: the next join's watch counts the sweeps of the core's retries, and
// KOReader's sync worker joins without setting it.
static void abandonSleepJoin() {
  WiFi.setAutoReconnect(false);
  for (int i = 0; i < 2; i++) {
    WiFi.disconnect();
    delay(100);
  }
}

// Scans and hands every access point heard to `fallback`. False when `wakePressed` ended it. A scan that is refused or
// hears nothing is asked for again (WifiScanRetry.h).
static bool scanForSleepEvents(WifiFallback& fallback, const unsigned long deadline, bool (*wakePressed)()) {
  const unsigned long began = millis();
  const auto wokenWhileWaiting = [wakePressed] {
    HalSystem::feedWatchdog();
    if (wakePressed()) return true;
    delay(WakeGate::POLL_INTERVAL_MS);
    return false;
  };
  wifi_join::ScanRetry retry;
  int16_t found = WIFI_SCAN_FAILED;
  for (bool again = true; again && beforeDeadline(deadline);) {
    const unsigned long askedAt = millis();
    found = WiFi.scanNetworks(/*async=*/true);
    while (found == WIFI_SCAN_RUNNING && beforeDeadline(deadline)) {
      if (wokenWhileWaiting()) return false;
      found = WiFi.scanComplete();
    }
    again = retry.askAgain(found, millis() - askedAt);
    const unsigned long pauseEnd = millis() + wifi_join::SCAN_RETRY_MS;
    while (again && beforeDeadline(pauseEnd) && beforeDeadline(deadline)) {
      if (wokenWhileWaiting()) return false;
    }
  }
  for (int i = 0; i < found; i++) {
    const std::string ssid = WiFi.SSID(i).c_str();
    fallback.hear(ssid, WiFi.RSSI(i), WIFI_STORE.hasSavedCredential(ssid));
  }
  WiFi.scanDelete();
  WiFi.setAutoReconnect(true);
  LOG_INF("PEVT", "scan for other saved networks: %d access points (+%lu ms)", static_cast<int>(found),
          millis() - began);
  return true;
}

// Joins the last network, and when that fails the other saved ones a scan hears, strongest first. The last one goes
// first, without a scan: it costs nothing while the reader stays in one place, and a scan names no hidden network. A
// network joined this way becomes the last one, so only the first sleep in a new place takes the detour. A last network
// that three sweeps missed and the scan hears gets what time is left. One that answered and failed does not: that can
// be 10 s more of radio for nothing. Nor is there a scan for it alone, which every sleep away from it would pay for.
//
// Upstream CrossPoint's idea (PR #4531, Justin Mitchell), which scans first.
static SleepJoin joinSavedNetworkForSleepEvents(bool (*wakePressed)()) {
  const unsigned long deadline = millis() + SLEEP_JOIN_TOTAL_MS;
  const WifiCredential* last = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  bool lastWasMissing = false;
  if (last != nullptr) {
    const SleepJoin joined = joinForSleepEvents(*last, deadline, wakePressed, &lastWasMissing);
    if (joined != SleepJoin::Failed) return joined;
  }
  if (WIFI_STORE.getCredentials().size() > (last != nullptr ? 1u : 0u)) {
    WiFi.mode(WIFI_STA);
    abandonSleepJoin();
    WifiFallback fallback(last != nullptr ? last->ssid : std::string(),
                          lastWasMissing ? WifiFallback::Again::AfterOthers : WifiFallback::Again::No);
    if (!scanForSleepEvents(fallback, deadline, wakePressed)) return SleepJoin::Woken;
    for (const std::string& ssid : fallback.candidates()) {
      if (!beforeDeadline(deadline)) break;
      const WifiCredential* cred = WIFI_STORE.findCredential(ssid);
      if (cred == nullptr) continue;
      const SleepJoin joined = joinForSleepEvents(*cred, deadline, wakePressed);
      if (joined == SleepJoin::Connected) WIFI_STORE.setLastConnectedSsid(ssid);
      if (joined != SleepJoin::Failed) return joined;
      abandonSleepJoin();
      WiFi.setAutoReconnect(true);
    }
  }
  LOG_INF("PEVT", "no saved network joined: events wait for the next connection");
  return SleepJoin::Failed;
}

// The refused presses the power watch has logged.
static unsigned sleepEventsRefusalsLogged = 0;

// Whether the power watch saw a press the wake gesture accepts. Asked by the join, and by the drain before each
// request and at every wait of one. PowerWatch's timer judges the press as it happens, so one made while a request
// blocks is not lost; a refused one is logged here, on the asking task.
static bool sleepEventsWakePress() {
  if (const unsigned refusals = PowerWatch::refusals(); refusals != sleepEventsRefusalsLogged) {
    sleepEventsRefusalsLogged = refusals;
    LOG_INF("PEVT", "power press refused while sending events (%s)",
            HalGPIO::wakeVerdictName(PowerWatch::lastRefusal()));
  }
  return PowerWatch::accepted();
}

// Joins and sends the queue, under a running PowerWatch. endSleepEventsWatch() comes next.
struct SleepSend {
  bool woken = false;       // a press the wake gesture accepts ended it: wake rather than sleep
  bool downloaded = false;  // a download replaced a file
};
static SleepSend joinAndSendSleepEvents(GfxRenderer* toasts) {
  SleepSend sent;
  switch (joinSavedNetworkForSleepEvents(sleepEventsWakePress)) {
    case SleepJoin::Connected: {
      plugin_events::noteSleepJoin(true);
      const plugin_events::DrainResult drained = plugin_events::drain(toasts, /*maxEvents=*/4, sleepEventsWakePress);
      sent.woken = drained.stopped;
      sent.downloaded = drained.downloads > 0;
      break;
    }
    case SleepJoin::Woken:
      // Not a try: the join was cut short.
      sent.woken = true;
      break;
    case SleepJoin::Failed:
      plugin_events::noteSleepJoin(false);
      break;
  }
  return sent;
}

// Ends the watch and says whether the device wakes: a press after the last request counts too, and one still being
// judged gets its verdict first.
static bool endSleepEventsWatch(const bool woken) {
  if (!woken) PowerWatch::awaitVerdict();
  const bool wakes = woken || sleepEventsWakePress();
  PowerWatch::stop();
  return wakes;
}

// Wakes instead of sleeping, as from deep sleep. Nothing is armed: the next boot is a plain software reset, which
// routes from what enterDeepSleep() saved (the book's page or Home), and keeps the still-held button away from the
// event system (bootPowerReleasePending). The queue stays for the next connection. Never returns.
static void wakeFromSleepEvents(const HalGPIO::WakeVerdict verdict) {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  LOG_INF("PEVT", "power press (%s) while sending events: waking; the queue waits for the next connection",
          HalGPIO::wakeVerdictName(verdict));
  restartKeepingFlashArea();
}

// The page on the glass, copied before the sleep's notices go over it and put back once they are done. The Overlay
// picture is drawn over the page: a notice left there stayed on the panel for the whole sleep. Quick Resume saves the
// frame shown before its moon, and the wake painted the notice again (both seen on the Murphy M3, 2026-12-27). Only for
// the boards that join from the sleeping screen: they have PSRAM.
class PageUnderNotices {
 public:
  PageUnderNotices() {
    RenderLock lock{RenderLock::ExclusiveActivityAccess{}};
    if (!activityManager.ensureWriteBufferShowsPanel("Sleep events")) return;
    page_ = makeUniqueNoThrow<uint8_t[]>(renderer.getBufferSize());
    if (page_) memcpy(page_.get(), renderer.getFrameBuffer(), renderer.getBufferSize());
  }

  // `onGlass`: on the panel too, for Quick Resume, which saves the frame shown before its moon (saveSleepFrameBuffer).
  void putBack(const bool onGlass) const {
    if (!page_) return;
    RenderLock lock{RenderLock::ExclusiveActivityAccess{}};
    memcpy(renderer.getFrameBuffer(), page_.get(), renderer.getBufferSize());
    if (!onGlass) return;
    // As the notice itself: a clean this page owes stays for the frame that follows.
    const GfxRenderer::CheckpointHold hold(renderer);
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    // The refresh ended in a swap: this buffer holds the notice again.
    memcpy(renderer.getFrameBuffer(), page_.get(), renderer.getBufferSize());
  }

 private:
  std::unique_ptr<uint8_t[]> page_;
};

// Queues sleep.enter and sends the queue where it can. True when it must go from a clean boot
// (HalCapabilities::sendsSleepEventsFromCleanBoot): the caller paints the sleep screen first, so the reader's own
// reader.exit (queued as goToSleep() closes it) goes along, then restarts into SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS.
//
// The other boards join here, with the screen they slept from still up, for 20 s at most. A press the wake gesture
// accepts, made after the sleep's own hold was let go, calls the sleep off; that does not return.
static bool deliverSleepPluginEvents(const bool isQuickResumeSleep) {
  plugin_events::reader::flushSession();
  std::string book;
  int percent = 0;
  int endPercent = 0;
  char pct[8];
  char endPct[8];
  plugin_events::Var vars[3];
  size_t count = 0;
  if (plugin_events::reader::current(book, percent, endPercent)) {
    snprintf(pct, sizeof(pct), "%d", percent);
    snprintf(endPct, sizeof(endPct), "%d", endPercent);
    vars[count++] = {"book", book.c_str()};
    vars[count++] = {"percent", pct};
    vars[count++] = {"end_percent", endPct};
  }
  plugin_events::emit(plugin_events::Event::SleepEnter, vars, count);
  if (WiFi.status() == WL_CONNECTED) {
    // No toasts: the sleep screens that keep the page would keep them with it, and copying the page first as below
    // needs a second screen buffer's memory, which the C3 does not have with Wi-Fi up.
    plugin_events::drain(/*renderer=*/nullptr);
    return false;
  }
  if (!sleepEventsWantJoin(/*backOff=*/true)) return false;
  if (HalCapabilities::sendsSleepEventsFromCleanBoot()) return true;
  PowerWatch::start(wakeGestureFromSettings(), CrossPointSettings::getPowerWakeHoldDuration(),
                    releasedThroughout(HalGPIO::powerPinPressed, [](const unsigned long ms) { delay(ms); }));
  const PageUnderNotices page;
  GUI.drawPopup(renderer, tr(STR_CONNECTING_SAVED_WIFI));
  const SleepSend sent = joinAndSendSleepEvents(&renderer);
  if (endSleepEventsWatch(sent.woken)) {
    // The screen left closes as for a sleep (the reader saves its place), with its own restarts held off. The frame
    // saved for the wake goes too: no wake from sleep follows, and a later one must not paint an old page.
    deepSleepInProgress = true;
    activityManager.closeForRestart();
    if (Storage.exists(SLEEP_FRAME_FILE)) Storage.remove(SLEEP_FRAME_FILE);
    wakeFromSleepEvents(PowerWatch::verdict());
  }
  page.putBack(/*onGlass=*/isQuickResumeSleep);
  return false;
}

// The stores that no first paint draws from. setup() loads them after its paint (BootPhase::StoreLoad), so a Quick
// Resume page goes out without waiting for them: on the X3 about 55 ms, most of it the plugin scan. The sleep-events
// boot sends from them before any paint, and loads them itself.
static void loadDeferredStores() {
  KOREADER_STORE.loadFromFile();
#if CROSSPOINT_KOREADER_AUTOSYNC
  WIFI_STORE.loadFromFile();
  AUTOSYNC_STATE.loadFromFile();
#endif
  OPDS_STORE.loadFromFile();
  WEATHER_SETTINGS.loadFromFile();
  // The plugins whose device.json subscribes to events; nothing stays allocated when none does. The reader's page
  // turns reach their reading time through the stats tracker.
  plugin_events::refreshSubscriptions();
  globalReadingSessionTracker().setTurnListener(plugin_events::reader::turned);
}

// The sleep join's notice (plugin_events::sleepJoinNoticePending()): asked for once a boot, when the first screen has
// begun its first frame, which the notice waits out (ToggleNotice's busy screen) rather than waiting for one after it:
// in a book none comes until a page turn. Left pending in NVS until it is on the panel, so one given up (the screen
// changed first) comes at the next boot.
static bool sleepJoinNoticeAsked = false;

static void askForSleepJoinNotice() {
  if (sleepJoinNoticeAsked || activityManager.renderPassCount() == 0) return;
  sleepJoinNoticeAsked = true;
  if (!plugin_events::sleepJoinNoticePending()) return;
  WIFI_STORE.loadFromFile();
  // The last network forgotten, the sleeps tried the other saved ones: the first stands for them.
  std::string ssid = WIFI_STORE.getLastConnectedSsid();
  if (ssid.empty() && !WIFI_STORE.getCredentials().empty()) ssid = WIFI_STORE.getCredentials().front().ssid;
  const std::string text = plugin_events::sleepJoinNotice(tr(STR_SLEEP_JOIN_FAILED), ssid.c_str());
  ToggleNotice::showMessage(text.c_str(), ToggleNotice::Stays::UntilPress, /*afterFrame=*/false,
                            plugin_events::clearSleepJoinNotice);
}

// A save the card refused (FailedSaves.h): told once a start, for a card that fails does so at every page turned.
static bool failedSaveTold = false;

static void tellOfFailedSave() {
  if (!FailedSaves::take() || failedSaveTold) return;
  ToggleNotice::showMessage(tr(STR_SAVE_FAILED), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/false,
                            [] { failedSaveTold = true; });
}

// Whoever read them: the book as it opens, a list, the move of a text file's.
static void tellOfDamagedBookmarks() {
  if (!BookmarkStore::takeDamage()) return;
  ToggleNotice::showMessage(tr(STR_BOOKMARKS_DAMAGED), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
}

// The battery running down (LowBattery.h), looked at while the reader is in use. True when it is empty and the device
// must go to sleep: again at each look while a screen holds the sleep off (a chapter being laid out, a file transfer),
// whose work cut short would lose more than the wait does.
static bool batteryIsEmpty() {
  static LowBattery watch;
  static unsigned long lookedAt = 0;
  uint32_t every = LowBattery::kEveryMs;
  LowBattery::Reading reading;
#if SERIAL_TEST_API
  const bool simulated = SerialTestApi::simulatedBattery(reading);
  if (simulated) every = SerialTestApi::kSimulatedBatteryEveryMs;
#else
  constexpr bool simulated = false;
#endif
  if (millis() - lookedAt < every) return false;
  lookedAt = millis();
  if (!simulated) {
    const HalPowerManager::BatteryReading battery = powerManager.readBattery();
    reading = {battery.percentKnown, battery.percent, battery.millivolts, battery.charging};
  }
  const LowBattery::Step step = watch.step(reading);
  if (step == LowBattery::Step::None) return false;
  LOG_INF("BATT", "battery at %u %%, %u mV: %s", reading.percent, reading.millivolts, LowBattery::stepName(step));
  switch (step) {
    case LowBattery::Step::None:
      return false;
    case LowBattery::Step::WarnLow:
    case LowBattery::Step::WarnCritical: {
      char text[96];
      snprintf(text, sizeof(text),
               step == LowBattery::Step::WarnLow ? tr(STR_BATTERY_LOW) : tr(STR_BATTERY_NEARLY_EMPTY), reading.percent);
      ToggleNotice::showMessage(text, ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/false);
      return false;
    }
    case LowBattery::Step::Sleep:
      return !activityManager.preventAutoSleep();
  }
  return false;
}

constexpr unsigned long SLEEP_WORD_READ_MS = 2500;

// A word before the sleep screen, for whoever is reading at that moment: why the device goes to sleep by itself, or how
// it comes back. Where the sleep screen keeps the page (Quick Resume, Overlay) the box stays with it.
static void sayBeforeSleep(const char* text) {
  {
    RenderLock lock{RenderLock::ExclusiveActivityAccess{}};
    activityManager.ensureWriteBufferShowsPanel("Sleep");
    GUI.drawPopup(renderer, text, /*overlayDisplayedFrame=*/false);
  }
  delay(SLEEP_WORD_READ_MS);
}

// The sleep-events boot (SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS), called by setup() before the display takes its
// framebuffers, so Wi-Fi and TLS have the heap. No screen yet: no toasts, and the sleep screen painted before the
// restart stays up. Then on into the sleep, which draws that screen again only when a download replaced a file (a new
// sleep image). Never returns.
//
// The device looks asleep meanwhile, for up to 20 s when no network answers, and a slow server held it a
// minute, so the power button is watched throughout: a press the wake gesture accepts wakes it, as from deep sleep, and
// cancels the request in flight, its TLS handshake included (a DNS lookup or a TCP connect under way ends first).
// powerReleasedAtRestart: the button was up when the first pass restarted (sleepEventsPowerReleased); otherwise the
// sleep's own hold may still be down, and a press counts only after a release.
static void sendSleepEventsThenSleep(const bool fromTimeout, const bool powerReleasedAtRestart) {
  // A press made during the restart, which this boot's own wake gate has judged.
  bool woken = powerReleasedAtRestart && BootDiag::wakeCheck().accepted();
  HalGPIO::WakeVerdict wakeVerdict = BootDiag::wakeCheck().verdict;
  bool downloaded = false;
  if (!woken) {
    PowerWatch::start(wakeGestureFromSettings(), CrossPointSettings::getPowerWakeHoldDuration(),
                      powerReleasedAtRestart);
    loadDeferredStores();
    SleepSend sent;
    if (sleepEventsWantJoin(/*backOff=*/false)) sent = joinAndSendSleepEvents(/*toasts=*/nullptr);
    downloaded = sent.downloaded;
    woken = endSleepEventsWatch(sent.woken);
    if (woken) wakeVerdict = PowerWatch::verdict();
  }
  if (woken) wakeFromSleepEvents(wakeVerdict);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  sleepEventsSent = downloaded ? SLEEP_EVENTS_SENT_DOWNLOADED : SLEEP_EVENTS_SENT_NO_DOWNLOAD;
  armSilentReboot(fromTimeout ? SILENT_REBOOT_TARGET_SLEEP_TIMEOUT : SILENT_REBOOT_TARGET_SLEEP);
  LOG_INF("PEVT", "events sent from a clean boot%s; on into the sleep",
          downloaded ? ", a download replaced a file" : "");
  restartKeepingFlashArea();
}

// Enter deep sleep mode. fromTimeout=true marks an auto-sleep (gates "Quick Resume on
// Timeout"). `trigger` is diagnostics only — it does not change behaviour, it just records
// which gesture asked for the sleep, which is the first thing a "it did not wake up" report
// needs pinned down. powerOff: the Power Off action. The same way down with the same screen, and at the end of it the
// battery is cut off where the board can do that (HalCapabilities::powerOffCutsBattery()).
void enterDeepSleep(bool fromTimeout = false, BootDiag::SleepTrigger trigger = BootDiag::SleepTrigger::PowerHold,
                    bool powerOff = false) {
  LOG_DBG("MAIN", "enterDeepSleep called at millis=%lu, powerBtn isPressed=%d, rawPin=%d", millis(),
          gpio.isPressed(HalGPIO::BTN_POWER), HalGPIO::powerPinPressed());
  // An empty battery is protected best with nothing left on it.
  const bool batteryEmpty = trigger == BootDiag::SleepTrigger::LowBattery;
  powerOff = powerOff || batteryEmpty;
  sleepPowersOff = powerOff ? SLEEP_POWERS_OFF : 0;
  // The web server activity releases BOTH framebuffers for WiFi heap
  // (releaseFrameBuffers() nulls the renderer's pointer). SleepActivity would
  // render the sleep screen into nullptr and crash, so reboot instead: setup()
  // reallocates the buffers and routes straight back here to finish the sleep.
  if (renderer.getFrameBuffer() == nullptr) {
    silentRestartToSleep(fromTimeout);
    return;  // not reached — silentRestartToSleep() restarts the chip
  }
  // The sleep a sleep-events boot restarted into has no activity: the reader it left was closed before the first
  // restart, and APP_STATE holds what it was.
  const bool fromReader =
      sleepEventsPass == SleepEventsPass::Send ? activityManager.isReaderActivity() : APP_STATE.lastSleepFromReader;
  // A power-off lets go of the software clock: keeping it holds the X4's supply on through the sleep.
  const bool keepLpAlive = keepClockAliveForSleep() && !powerOff;
  BootDiag::beginSleep(fromTimeout && !batteryEmpty ? BootDiag::SleepTrigger::Timeout : trigger, keepLpAlive,
                       fromReader);
  // Stop the background sampler before tearing down the display/power rails so no
  // ADC read races with that teardown. From here sleep prep reads the power pin
  // directly (HalGPIO::startDeepSleep / waitForStablePowerRelease).
  gpio.stopInputSampler();
  HalPowerManager::Lock powerLock;  // Ensure we are at normal CPU frequency for sleep preparation
  APP_STATE.lastSleepFromReader = fromReader;
  HalClock::saveBeforeSleep();
  // If sleeping from a running reader the book loaded successfully, so the boot-loop
  // guard count is no longer needed. Reset here, before the state is saved below; the
  // reader's onExit() resets it again when goToSleep() replaces the activity (its
  // ActivityManager::loop() runs onExit() for the replace).
  if (APP_STATE.lastSleepFromReader) {
    APP_STATE.readerActivityLoadCount = 0;
  }

  const bool isQuickResumeSleep =
      SETTINGS.sleepScreen == CrossPointSettings::SLEEP_SCREEN_MODE::QUICK_RESUME ||
      (fromTimeout &&
       SETTINGS.quickResumeSleepScreen == CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT);
  // Sleeping from a book with a book still open means the next boot's destination is already
  // known: setup() will route straight back into the reader. Paint NOTHING before that page.
  //
  // The reason is specific to the panel, not to taste. After begin() the X3 driver arms exactly
  // one mandatory full sync (Uc8253X3Driver: _initialFullSyncsRemaining = 1) — the controller's
  // DTM1 baseline was wiped to white by the power-down, so the first refresh must drive every
  // pixel whatever mode it asks for. Measured on X3: ~2.3 s. Whichever frame paints first
  // consumes it, and everything after it is a cheap differential.
  //
  // So an intermediate frame is not "a cheap extra refresh" — it spends the single expensive
  // sync on a throwaway image and forces the page to pay a second refresh on top. Both the boot
  // splash and a loading-icon-over-sleep-screen do exactly that (measured: wake 4.8 s, of which
  // 2.4 s was the intermediate paint). Skipping straight to the page lets the page itself
  // consume the mandatory sync, removing a whole refresh from the wake.
  //
  // The trade-off, deliberately taken: for the ~700 ms the book takes to open there is no
  // on-screen acknowledgement of the wake press. The panel is not blank — it still physically
  // holds the sleep screen — so this reads as "not woken yet" rather than as a fault.
  //
  // Where the page can be saved and painted while the book opens (saveWakePage), the wake paints
  // it first instead: that frame IS the page, so the sync is spent on it, and the book opens
  // during its waveform. The reader's own refresh is then a FAST over it. X3, 2026-12-01: the
  // card read 1 MB during that waveform without slowing it.
  const bool resumeIntoReader = APP_STATE.lastSleepFromReader && !APP_STATE.openEpubPath.empty();
  APP_STATE.showBootScreen = !(isQuickResumeSleep || resumeIntoReader);

  APP_STATE.saveToFile();
  BootDiag::markSleepStage(BootDiag::SleepStage::StatePersisted);
  bool keepRadioUp = false;
#if CROSSPOINT_KOREADER_AUTOSYNC
  // Deiniting esp_wifi under a worker job's open socket crashes so let's drain first.
  constexpr unsigned long AUTO_SYNC_PRESLEEP_DRAIN_MS = 3000;
  keepRadioUp = !KOReaderSyncWorker::drain(AUTO_SYNC_PRESLEEP_DRAIN_MS);
  // The reader pushes its position as it closes, and the push runs on behind the sleep screen (SleepActivity).
  if (batteryEmpty) KOReaderAutoSync::withholdSleepPush();
  const bool pushesPosition = KOReaderAutoSync::sleepPushEnabled() && activityManager.isReaderActivity();
  keepRadioUp = keepRadioUp || pushesPosition;
#endif
  // The page for the wake to paint while the book opens, saved before the notices of the sends below and the sleep
  // screen cover it (saveWakePage). Once per sleep: a sleep-events boot that restarted into this function has no reader
  // to save from, and keeps the file the first pass wrote. Quick Resume saves its own frame after the moon, below.
  // Otherwise a frame an earlier sleep left goes, so a wake never paints a page older than the one it left.
  if (sleepEventsPass == SleepEventsPass::Send && !isQuickResumeSleep && !(resumeIntoReader && saveWakePage()) &&
      Storage.exists(SLEEP_FRAME_FILE)) {
    Storage.remove(SLEEP_FRAME_FILE);
  }
  // Before the radio comes down, unless KOReader's sync worker still holds it, and once per sleep.
  bool sendEventsFromCleanBoot = false;
#if CROSSPOINT_KOREADER_AUTOSYNC
  if (sleepEventsPass == SleepEventsPass::Send && !KOReaderSyncWorker::isBusy()) {
    sendEventsFromCleanBoot = deliverSleepPluginEvents(isQuickResumeSleep);
  }
#else
  if (sleepEventsPass == SleepEventsPass::Send) sendEventsFromCleanBoot = deliverSleepPluginEvents(isQuickResumeSleep);
#endif
  // After the page for the wake was saved, so the wake does not paint the message.
  const bool cutsBattery = powerOff && powerManager.powerOffCutsBatteryNow();
  if (batteryEmpty) {
    sayBeforeSleep(tr(STR_BATTERY_EMPTY));
  } else if (cutsBattery && HalCapabilities::powersOnByChargerKey()) {
    sayBeforeSleep(tr(STR_POWER_OFF_PWR_KEY));
  }
  // Tear down WiFi so the modem power domain isn't held alive across deep sleep.
  // Wake from deep sleep is effectively a chip reset, so no state needs to survive.
  // cppcheck-suppress knownConditionTrueFalse ; compile-time false without CROSSPOINT_KOREADER_AUTOSYNC
  if (!keepRadioUp && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  // Under powerLock, at the normal clock its deinit needs. A stop the SDK cannot finish within its wait is left to the
  // deep sleep, which powers the controller down with the rest of the chip.
  BleRadio::stop(BleRadio::StopReason::Sleep);

  // Commit to sleeping before goToSleep() runs the outgoing activity's onExit():
  // a WiFi activity would otherwise silentRestart() here and reboot instead.
  deepSleepInProgress = true;
  // After a sleep-events boot the panel still holds the sleep screen painted before it. It is drawn again only when a
  // download replaced a file and the screen is made of custom images alone: a book's cover does not change, and this
  // boot has no page for Quick Resume or Overlay to draw over.
  const bool paintSleepScreen =
      sleepEventsPass == SleepEventsPass::Send || (sleepEventsPass == SleepEventsPass::SentDownloaded &&
                                                   !isQuickResumeSleep && SleepActivity::showsCustomImageOnly());
#if CROSSPOINT_KOREADER_AUTOSYNC
  // Up to 15 s in which the device looks asleep, so a press the wake gesture accepts wakes it, as from deep sleep, and
  // calls the push off. The press was lost before: the input sampler is stopped, and deep sleep waits for the release.
  if (pushesPosition) {
    PowerWatch::start(wakeGestureFromSettings(), CrossPointSettings::getPowerWakeHoldDuration(),
                      releasedThroughout(HalGPIO::powerPinPressed, [](const unsigned long ms) { delay(ms); }));
  }
#endif
  if (paintSleepScreen) {
    activityManager.goToSleep(fromTimeout, cutsBattery);
    SleepPictureDrive::keepOverSleep();
  }

#if CROSSPOINT_KOREADER_AUTOSYNC
  const bool wokenDuringPush = pushesPosition && PowerWatch::awaitVerdict();
  PowerWatch::stop();
  if (!KOReaderSyncWorker::isBusy() && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
#endif

  // Persist the moon-icon-overlaid framebuffer after goToSleep() has painted it. Quick Resume
  // only: it restores this frame and paints a loading icon over it, which is worth the mandatory
  // full sync because the restored frame IS the reader page — the user is looking at their book
  // for the whole load, not at an interstitial. A plain reader resume saves nothing and paints
  // nothing, so the page gets that sync instead (see showBootScreen above).
  if (isQuickResumeSleep && paintSleepScreen) {
    saveSleepFrameBuffer();
  }

#if CROSSPOINT_KOREADER_AUTOSYNC
  // Everything the wake reads is saved by now. A plain restart, as wakeFromSleepEvents() makes, but with the radio left
  // alone where the push still runs: taking it down under an open socket crashes.
  if (wokenDuringPush) {
    LOG_INF("MAIN", "power press (%s) during the position push: waking",
            HalGPIO::wakeVerdictName(PowerWatch::verdict()));
    restartKeepingFlashArea();
  }
#endif

  // The screen is up and the reader closed (its reader.exit queued): the queue goes from a clean boot, which restarts
  // into this function to finish the sleep.
  if (sendEventsFromCleanBoot) {
    sleepEventsPowerReleased = releasedThroughout(HalGPIO::powerPinPressed, [](const unsigned long ms) { delay(ms); })
                                   ? SLEEP_EVENTS_POWER_RELEASED
                                   : 0;
    armSilentReboot(fromTimeout ? SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS_TIMEOUT
                                : SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS);
    LOG_INF("PEVT", "events wait for a connection: sending them from a clean boot");
    restartKeepingFlashArea();
  }

  BootDiag::markSleepStage(BootDiag::SleepStage::ScreenPainted);
  halTiltSensor.deepSleep();

  display.deepSleep();
  BootDiag::markSleepStage(BootDiag::SleepStage::PanelAsleep);
  // A flash area held in RAM (a board without the flash partition) writes what changed since its last sync, the
  // glyphs rendered while reading among it; on the partition this does nothing.
  FlashArea::sync();
  // Persist before the last two steps, which are the ones that can strand the device:
  // the release wait and the wake arming. Everything that could still touch the SD card
  // is done, so this is the last safe moment to write. The record is amended in place on
  // the next boot when the RTC breadcrumb survived — see BootDiag::persistBoot().
  BootDiag::persistSleep();
  card_log::flush();
  // After the last write of the whole sleep sequence, and only there: this ends
  // the card session, so anything writing afterwards would find no card. Leaves
  // a still-powered card (the T5S3 has no SD rail to cut) idle in a state it
  // defines instead of mid-transaction with a dirty cache.
  Storage.prepareForSleep();
  // Park the reading light for real. off() only writes a zero duty and leaves
  // the pad owned by LEDC, which sleep entry then floats — what the light does
  // after that is down to an external pull. Driven and latched at the inactive
  // level instead, because a light left lit is the largest load a sleeping
  // reader can carry. Done after display.deepSleep() so the panel keeps its
  // light for the whole sleep-screen paint. No-op without a frontlight.
  Frontlight.prepareForDeepSleep();
  LOG_DBG("MAIN", "Entering deep sleep (powerBtn isPressed=%d, rawPin=%d)", gpio.isPressed(HalGPIO::BTN_POWER),
          HalGPIO::powerPinPressed());

  startDeepSleep(keepLpAlive, powerOff);
}

// The UI font ladder. Murphy uses 6/8/10 pt for its Small/Normal/Large roles at Normal, then
// 8/10/12 pt at Large. Other boards keep their 8/10/12 and 10/12/14 pt steps. The ladder stays
// in 1-bit Inter/Noto faces because UI screens do not prewarm glyphs: a compressed 2-bit face
// would inflate a whole DEFLATE group per glyph on each repaint, the regression that stalled
// crosspoint-reader#3083.
//
// UiFontLadder::STEPS records the actual line heights for each device's choices; applyTo() adds
// each step's growth to the metrics that have to hold its text.
void applyUiFontScale() {
  const bool large = SETTINGS.uiFontSize == CrossPointSettings::UI_FONT_SIZE_LARGE;
#if FREEINK_DEVICE_MURPHY
  // Murphy's three roles are two points smaller than the corresponding roles on other boards.
  // Its Large choice therefore matches other devices' Normal choice across all three slots.
  renderer.replaceFont(SMALL_FONT_ID, large ? smallFontFamily : murphySmall6FontFamily);
  renderer.replaceFont(UI_10_FONT_ID, large ? ui10FontFamily : ui8FontFamily);
  renderer.replaceFont(UI_12_FONT_ID, large ? ui12FontFamily : ui10FontFamily);
#else
  renderer.replaceFont(SMALL_FONT_ID, large ? ui10FontFamily : smallFontFamily);
  renderer.replaceFont(UI_10_FONT_ID, large ? ui12FontFamily : ui10FontFamily);
  renderer.replaceFont(UI_12_FONT_ID, large ? ui14FontFamily : ui12FontFamily);
#endif

  // UiFontLadder::STEPS is what the themes size their rows from, so it has to describe the
  // fonts that were just bound. Regenerating a face can change its advanceY, and a skew here
  // would show up as clipped or floating menu text on every screen with no other symptom.
  const UiFontLadder::Step& step = UiFontLadder::STEPS[large ? 1 : 0];
  const int live[] = {renderer.getLineHeight(SMALL_FONT_ID), renderer.getLineHeight(UI_10_FONT_ID),
                      renderer.getLineHeight(UI_12_FONT_ID)};
  if (live[0] != step.small || live[1] != step.body || live[2] != step.title) {
    LOG_ERR("MAIN", "UI font ladder step %d stale: table %d/%d/%d, fonts %d/%d/%d", large ? 1 : 0, step.small,
            step.body, step.title, live[0], live[1], live[2]);
  }
}

void applyUiLook() {
  applyUiFontScale();
  UITheme::getInstance().reload();
}

namespace {
void openUiBookFonts();  // syncUiBookFonts' opener, below
}  // namespace

void setupDisplayAndFonts(bool seamless = false, bool skipSdFontDiscovery = false) {
  display.begin(seamless);
  // The image dither's table for this panel, before anything draws a picture.
  const HalCapabilities::ImageGray4Levels gray4 = HalCapabilities::imageGray4Levels();
  std::copy(std::begin(gray4.thresholds), std::end(gray4.thresholds), gray4tuning::thresholds);
  std::copy(std::begin(gray4.feedback), std::end(gray4.feedback), gray4tuning::feedback);
  // Carry the panel's measured FAST cost across the reboot. Without this the first decision that
  // depends on it is made blind, and on a slow panel that means one avoidable slow repaint per
  // boot before the measurement catches up. Seed-only: a live measurement always wins.
  display.seedLastFastRefreshMs(SETTINGS.measuredFastRefreshMs);
  renderer.begin();
  activityManager.begin();
  // Dark Mode before the first paint, whichever it is: the splash, a Quick Resume page restored in the polarity it was
  // saved in, or the reader's first page.
  activityManager.applyOutputPolarity();
  LOG_DBG("MAIN", "Display initialized");

  // Initialize font decompressor for compressed reader fonts
  if (!fontDecompressor.init()) {
    LOG_ERR("MAIN", "Font decompressor init failed");
  }
  fontCacheManager.setFontDecompressor(&fontDecompressor);
  renderer.setFontCacheManager(&fontCacheManager);
  // Bound once and never rebound: applyUiFontScale() leaves these alone, because their whole
  // purpose is to be the size that does not move when the ladder does.
#if FREEINK_DEVICE_MURPHY
  renderer.insertFont(FIT_SMALL_FONT_ID, murphySmall6FontFamily);
  renderer.insertFont(FIT_BODY_FONT_ID, ui8FontFamily);
  renderer.insertFont(FIT_TITLE_FONT_ID, ui10FontFamily);
#else
  renderer.insertFont(FIT_SMALL_FONT_ID, smallFontFamily);
  renderer.insertFont(FIT_BODY_FONT_ID, ui10FontFamily);
  renderer.insertFont(FIT_TITLE_FONT_ID, ui12FontFamily);
#endif
  renderer.insertFont(SERIF_14_FONT_ID, serif14FontFamily);
  renderer.insertFont(SERIF_10_FONT_ID, serif10FontFamily);
  renderer.insertFont(SERIF_12_FONT_ID, serif12FontFamily);
  renderer.insertFont(SERIF_16_FONT_ID, serif16FontFamily);
  renderer.insertFont(SERIF_18_FONT_ID, serif18FontFamily);

  renderer.insertFont(NOTOSANS_10_FONT_ID, notosans10FontFamily);
  renderer.insertFont(NOTOSANS_12_FONT_ID, notosans12FontFamily);
  renderer.insertFont(NOTOSANS_14_FONT_ID, notosans14FontFamily);
  renderer.insertFont(NOTOSANS_16_FONT_ID, notosans16FontFamily);
  renderer.insertFont(NOTOSANS_18_FONT_ID, notosans18FontFamily);

  // 20/22/24/26 pt have no faces: they render the 18 pt master scaled, x1.11 to x1.44. Real faces
  // cost about half a megabyte per size (20 pt's eight were 505,656 B) that the app partition does
  // not have. See insertScaledFont() for why the scale belongs to the font ID rather than being
  // threaded through the reader.
  static_assert(CrossPointSettings::BUILTIN_FACE_MAX_POINTS == 18, "the masters below are the 18 pt families");
  for (const auto& rung : CrossPointSettings::FONT_SIZE_RUNGS) {
    if (rung.points <= CrossPointSettings::BUILTIN_FACE_MAX_POINTS) continue;
    const TextScale scale = CrossPointSettings::builtinFaceScale(rung.points);
    renderer.insertScaledFont(CrossPointSettings::getBuiltinReaderFontId(CrossPointSettings::SERIF, rung.size),
                              serif18FontFamily, scale);
    renderer.insertScaledFont(CrossPointSettings::getBuiltinReaderFontId(CrossPointSettings::NOTOSANS, rung.size),
                              notosans18FontFamily, scale);
  }
  // CJK glyphs behind every UI face, so a Chinese, Japanese or Korean UI draws, and the language
  // picker draws those languages' names whatever the UI language is. See CjkUiFonts.h.
  CjkUiFonts::attach(smallFont, 8);
#if FREEINK_DEVICE_MURPHY
  CjkUiFonts::attach(murphySmall6Font, 6);
  CjkUiFonts::attach(ui8RegularFont, 8);
  CjkUiFonts::attach(ui8BoldFont, 8);
#endif
  CjkUiFonts::attach(ui10RegularFont, 10);
  CjkUiFonts::attach(ui10BoldFont, 10);
  CjkUiFonts::attach(ui12RegularFont, 12);
  CjkUiFonts::attach(ui12BoldFont, 12);
  CjkUiFonts::attach(ui14RegularFont, 14);
  CjkUiFonts::attach(ui14BoldFont, 14);
  CjkUiFonts::setReaderFontOpener(&openUiBookFonts);
  // The faces ship compressed; those the language pack does not hold decode through the same
  // decompressor as the reader faces, glyph by glyph.
  CjkUiFonts::setDecompressor(&fontDecompressor);
  CjkUiFonts::setLanguage(I18N.getLanguage());
  // Chinese and Japanese write no spaces: wrapped UI text breaks between their characters by the
  // reader's CJK rules, kinsoku included.
  renderer.setWordBreaker(&CjkLineBreak::breakByteOffsets);
  // The three UI slots are bound by the font ladder rather than registered here, so the first
  // bind and every later rebind run the same code path.
  applyUiFontScale();

  // Discover SD card fonts (under /.crosspoint/fonts/) and load the family
  // currently selected in settings (if any). Safe to call without an SD card.
  // Skipped on the serial-transfer boot path: that activity only uses built-in
  // UI fonts, and it reboots on exit, so Home re-discovers fonts then. Saves an
  // SD directory scan on the reboot the host is waiting through.
  if (!skipSdFontDiscovery) {
    sdFontSystem.begin(renderer);
  }

  LOG_DBG("MAIN", "Fonts setup");
}

void unloadSdFontIfLoaded() {
  sdFontSystem.unload(renderer);
  // Book close: the glyph store wrote the glyphs this book rendered into the flash area. A PSRAM image keeps them on
  // the card from here, not only from the next sleep; nothing is written when nothing changed.
  FlashArea::sync();
}

namespace {
// The cache of the EPUB at `path` when Publisher Fonts apply to it, else "": they are on for the book, its own style
// is in use, and no font family has been chosen for it (a family chosen for a book still beats them).
std::string publisherFontsCache(const char* path, const BookReaderSettings& book) {
  const bool embeddedStyle = book.value(BookReaderOverrides::Field::EmbeddedStyle) != 0;
  if (!FsHelpers::hasEpubExtension(std::string_view(path)) ||  // a TXT brings no fonts
      book.publisherFonts() == CrossPointSettings::PUBLISHER_FONTS_OFF || !embeddedStyle || book.hasOwnFont()) {
    return {};
  }
  return Epub::cachePathFor(path, "/.crosspoint");
}

// The SD families an EPUB is drawn in, and their size: what its open loads.
struct EpubFonts {
  // The body's first, then the one that draws the characters it lacks (Backup Font), then the book's accent families,
  // the most used first: with more than load together, or than there is room for, the last are left out.
  static constexpr uint8_t kCount = 2 + BookFonts::kMaxAccents;
  const char* families[kCount] = {};
  uint8_t size = 0;
  uint8_t weight = 0;        // CrossPointSettings::FONT_WEIGHT
  std::string body, backup;  // the names `families` points into, unless they are the book's own families'
};

// Those of the EPUB at `path`. False, choosing nothing, while they wait (`wait`): Publisher Fonts have not examined the
// book, or an open does not know its language yet. `opening`: a book open, which also tries the accent families
// again that the memory ladder left out (BookFonts::accentLimit).
bool chooseEpubFonts(const char* path, const bool wait, const bool opening, EpubFonts& fonts) {
  // For EPUB: honour per-book SD font and/or size overrides. The reader activity has not started yet, but the book's
  // own settings are on the card already (bookReaderSettings).
  const BookReaderSettings book = bookReaderSettings(path);
  // Before anything is done with these settings: every one of them, Publisher Fonts too, may be another profile's.
  if (wait && book.profileAwaitsLanguage) return false;
  fonts.size = static_cast<uint8_t>(book.value(BookReaderOverrides::Field::FontSize));
  fonts.weight = static_cast<uint8_t>(book.value(BookReaderOverrides::Field::FontWeight));

  // Publisher Fonts: not examined yet, what is loaded stays, until the reader has examined the book and asks again.
  const std::string cachePath = publisherFontsCache(path, book);
  if (wait && !cachePath.empty() && BookFonts::read(cachePath) == BookFonts::State::Pending) return false;
  // They do not apply to the book now (off, the book's own style off, a font chosen for it): the accent families the
  // memory ladder left out of it are tried again once they do (BookFonts::accentLimit).
  if (opening && cachePath.empty()) {
    BookFonts::setAccentLimit(Epub::cachePathFor(path, "/.crosspoint"), 0, BookFonts::kMaxAccents);
  }

  // The book's language picks the font below (SdCardFontSystem): an open that does not know it yet waits for it.
  if (wait && sdFontSystem.waitsForReaderLanguage()) return false;
  // No family override: the base's SD font (if any), at the effective size.
  const char* family = book.baseSdFontFamily();
  const bool ownFont = book.hasOwnFont();
  if (!book.own.sdFontFamilyOverride.empty()) {
    family = book.own.sdFontFamilyOverride.c_str();  // per-book SD font override
  } else if (book.own.fontFamilyOverride >= 0) {
    family = "";  // per-book built-in font override: no SD font needed; unload if one was active
  }
  // A CJK or Indic book whose font has none of its script takes a Noto family of its region or script; a Noto CJK
  // family loads as its sibling for a CJK book's language. Both are the face the reader's resolvers hand out for it.
  sdFontSystem.selectLanguageFamily(ownFont ? nullptr : family);
  if (sdFontSystem.languageFamily()[0] != '\0') family = sdFontSystem.languageFamily();
  fonts.body = sdFontSystem.effectiveReaderFamily(family);
  // The families BookFonts copied out of the book: its body family in place of the reader's font, and its accent
  // families beside whichever draws the body. They load together, the body's first and the most used accent next.
  sdFontSystem.selectBookFamilies(cachePath, book.publisherFonts(), fonts.body.c_str());
  const char* const bookFamily = sdFontSystem.bookFamilyName();
  fonts.families[0] = bookFamily[0] != '\0' ? bookFamily : fonts.body.c_str();
  fonts.backup = sdFontSystem.backupFamilyBeside(fonts.families[0]);
  fonts.families[1] = fonts.backup.c_str();
  for (uint8_t n = 0; n < BookFonts::kMaxAccents; ++n) {
    // The Backup Font may be the one that draws the book's other style too: loaded once.
    const char* const accent = sdFontSystem.accentFamilyName(n);
    fonts.families[2 + n] = fonts.backup == accent ? "" : accent;
  }
  return true;
}
}  // namespace

bool bookFontsPendingForPath(const char* path, bool* const profileAwaitsLanguage) {
  // No shortcut on the setting being Off: a book can have them on of its own
  // (BookReaderOverrides::publisherFontsOverride).
  if (!path || !FsHelpers::hasEpubExtension(std::string_view(path))) return false;
  const BookReaderSettings book = bookReaderSettings(path);
  if (profileAwaitsLanguage != nullptr) *profileAwaitsLanguage = book.profileAwaitsLanguage;
  const std::string cachePath = publisherFontsCache(path, book);
  return !cachePath.empty() && BookFonts::read(cachePath) == BookFonts::State::Pending;
}

void ensureSdFontLoadedForPath(const char* path, const bool waitForBookFonts) {
  // Writing a not-yet-cached SD font into the flash partition stalls the open for a
  // moment; advertise it. Callers (ReaderActivity::onEnter and the reader) already hold a
  // RenderLock, so the lambda must not take one. Fires only on a genuine first load.
  const auto onColdFontLoad = [] { GUI.drawPopup(renderer, tr(STR_LOADING_FONT)); };

  EpubFonts fonts;
  if (!chooseEpubFonts(path, waitForBookFonts, /*opening=*/true, fonts)) return;
  sdFontSystem.ensureLoaded(renderer, fonts.families, EpubFonts::kCount, fonts.size, fonts.weight, onColdFontLoad);
}

namespace {
// The UI's book-text fonts outside the reader (syncUiBookFonts): wanted while a screen that draws book text is current,
// opened by the first string that needs a glyph from them (openUiBookFonts), at most once per screen, and closed by
// whatever opened them only.
bool uiBookFontsWanted = false;
bool uiBookFontsTried = false;
bool uiBookFontsOpen = false;

// The last book's fonts as its open chose them, in the language book.bin has, read-only: when the glyph store holds
// them. A metadata sidecar is not asked for the language, so the titles may be drawn in the font of another reading
// profile than the book. Asked only by a string with a character the UI faces lack; one the book's font lacks too falls
// through to the UI faces (FallbackFaceProvider). Inside a render pass, under the RenderLock
// (CjkUiFonts::readerFaceAt): a screen's cover work, done before it draws (BookInfoActivity::onEnter) or while it does
// not, never has them on the heap.
void openUiBookFonts() {
  if (!uiBookFontsWanted || uiBookFontsTried || uiBookFontsOpen || !sdFontSystem.loadedFamily().empty()) return;
  uiBookFontsTried = true;
  if (!FsHelpers::hasEpubExtension(APP_STATE.openEpubPath)) return;
  const char* path = APP_STATE.openEpubPath.c_str();
  std::string language;
  bool rightToLeft = false;
  if (BookMetadataCache::readLanguage(Epub::cachePathFor(path, "/.crosspoint"), language, rightToLeft)) {
    sdFontSystem.setReaderLanguage(language, rightToLeft);
  }
  EpubFonts fonts;
  if (!chooseEpubFonts(path, /*wait=*/false, /*opening=*/false, fonts)) return;
  uiBookFontsOpen = sdFontSystem.openReadOnly(renderer, fonts.families, EpubFonts::kCount, fonts.size, fonts.weight);
  LOG_INF("MAIN", "Book text fonts for the UI: %s %s (free=%lu)", fonts.families[0],
          uiBookFontsOpen ? "open" : "not in the store", static_cast<unsigned long>(esp_get_free_heap_size()));
}
}  // namespace

void syncUiBookFonts(const bool bookText, const bool reader) {
  std::optional<RenderLock> lock;  // an unload: the TTF engine works under the RenderLock (spec 3.4)
  if (!RenderLock::heldByCurrentTask()) lock.emplace();
  // Kept from one book-text screen to the next: opening it again costs 35-100 ms a visit (X3, more as the glyph store
  // fills), which the user weighs above the ~4 KB it holds on Home after the Library. Any other screen closes it; a
  // reader owns the fonts, and takes over what the UI opened.
  if (uiBookFontsOpen && !bookText && !reader) sdFontSystem.unload(renderer);
  if (!bookText || reader) uiBookFontsOpen = false;
  uiBookFontsWanted = bookText && !reader;
  uiBookFontsTried = false;  // each screen tries once
  CjkUiPack::release();
  CjkUiFonts::setInReader(reader);
}

// --- Temporary boot-phase heap-corruption bisect probes -------------------------------
// Field data shows the heap can already be corrupt at the existing setup() check even
// on the boot AFTER esp_restart()'s full DRAM re-init — i.e. the corruption is
// re-created during early init, not inherited from the crashed session. These probes
// record WHICH phase breaks it; results are logged once serial is up.
//   preCtors  — C constructor at priority 101, runs before all C++ global ctors
//               (default priority 65535). false here ⇒ IDF/Arduino SDK init.
//   setupEntry — first statement of setup(). false here (with preCtors true) ⇒ one of
//               OUR C++ global constructors.
//   (the existing post-OTA check then isolates the OTA/NVS block)
// Remove once the writer is found.
#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
static bool s_heapOkPreCtors = true;
static bool s_heapOkSetupEntry = true;
extern "C" __attribute__((constructor(101))) void heapProbePreCppCtors() {
  s_heapOkPreCtors = heap_caps_check_integrity_all(/*print_errors=*/false);
}
#endif

#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
// Last probe of this TU — constructed after every global declared above (slot 5).
static BootHeapProbe s_probeMainLast(5);
#endif

#ifdef ENABLE_SERIAL_LOG
// Open the USB-CDC log wire when a host is actually on the other end.
//
// This is the ONLY HWCDC::begin() in the firmware. -DARDUINO_USB_MODE=1 compiles
// out the core's CDC-on-boot begin() (cores/esp32/main.cpp guards it with
// !ARDUINO_USB_MODE; HWCDC.cpp only instantiates the object), so skipping this
// call leaves HWCDC with no TX ring buffer and no ISR — nothing can ever set its
// "connected" flag, `if (logSerial)` in logPrintf() stays false, and every LOG_*
// line is dropped for the rest of the session while still filling the RTC ring.
//
// Gated rather than unconditional because begin() allocates the 4 KB RX + 8 KB TX
// buffers below, which are pure waste on a device running from battery.
//
// The gate has to be the enumerated host link, not the charge state. X3 has no
// pin-level USB detect (GPIO20 is I2C SDA there), so its electrical check infers
// a cable from BQ27220 charge current — which reads false on a full battery or a
// data-only cable. That is how an X3 with a serial monitor attached could stay
// mute for a whole session while X4, which reads VBUS off a pin, never did.
// isUsbConnected() now leads with the IDF's SOF-based host-link flag, and the
// call is retried on USB state changes so a cable plugged after boot still gets
// a log.
static bool serialLogOpen = false;

static bool openSerialLogIfHostPresent() {
  if (serialLogOpen) return false;

  // The host link is the signal that matters; the charge inference behind
  // isUsbConnected() is only consulted when there is none, since on X3 it costs
  // an I2C read and can only add a (harmless) false positive here.
  const bool hostLink = gpio.isUsbHostLinkActive();
  // Close the gate only on a REAL negative. A board with no cable detect (X4
  // Pro, T5S3: usbDetect unassigned) has nothing behind isUsbConnected() but the
  // same SOF check hostLink already made, so a false there means "no host
  // enumerated in this instant", not "no cable" — and a host that attaches a
  // moment after boot, or a SOF read that lands in a quiet window, would cost
  // the whole boot log. That is the T5S3 failure again (7c9f6623), where six
  // rounds went into debugging a board that was simply not talking.
  const bool cableDetectable = gpio.canDetectUsbElectrically();
  const bool cable = cableDetectable && gpio.isUsbConnected();
  if (!hostLink && cableDetectable && !cable) {
    // Ring-buffer only — the wire is closed by definition. Surfaces in the crash
    // report's "Last logs", so a session that produced no serial output at all
    // can still be explained after the fact.
    LOG_INF("MAIN", "Serial log not opened: no USB host link, no charge-inferred cable");
    return false;
  }

  SerialBuffers::sizeForCommands();
  Serial.begin(115200);
  // Only wait for the host when we have positive evidence one is there. On a
  // board that cannot detect a cable we open the log speculatively, and paying
  // that on every battery boot for a host that is not coming is not a trade
  // worth making.
  //
  // Since Arduino 4, Serial is true only once a host has read the port for 100 ms
  // without a pause (HWCDC_TOKEN_STABLE_US in HWCDC.cpp), so a monitor left open over
  // the restart is seen within the limit. A host with no program on the port never
  // makes it true: with the old limit of 500 ms the X3 waited all of it at every boot
  // on a computer's cable.
  if (hostLink || cable) {
    constexpr unsigned long kMonitorWaitMs = 150;
    const unsigned long start = millis();
    while (!Serial && (millis() - start) < kMonitorWaitMs) {
      delay(10);
    }
  }
  serialLogOpen = true;
  LOG_INF("MAIN", "Serial log opened (%s)",
          hostLink ? "enumerated host link" : (cable ? "charge-inferred cable" : "board has no cable detect"));
  return true;
}
#endif

#ifdef ENABLE_SERIAL_LOG
// The first Serial.begin() of a boot, UNCONDITIONAL -- see the isUsbConnected() gate in openSerialLogIfHostPresent(),
// which sizes the transfer buffers but must NOT gate this. A board with no usbDetect pin (T5S3: usbDetect =
// PIN_UNASSIGNED) can never satisfy that gate from electrical detection, so Serial.begin() never ran there and no log
// line could reach the host however the transport was set.
//
// Not before the 250 ms floor: it lets the USB Serial/JTAG peripheral finish power-on and the host complete enumeration
// before we touch CDC state; without it a cold boot races and the board has to be physically replugged before logs flow
// (a warm reboot hides this, because USB is already enumerated). Ported from upstream/feat-touch, which carries the
// same reasoning. Counted from the app's start: that is where the delay ran when it was sized.
//
// The floor used to be waited out right after the wake gate, with nothing else going on: up to 230 ms of dark screen
// on a wake by a tap, in every release build. Now the boot goes on and opens the wire at the first call that finds the
// time passed; only the last one, ahead of the display, waits. Lines logged before that are in the RTC ring alone.
// YACP 1.x (Sichroteph/YACP, src/main.cpp) waits only the remainder too.
//
// Returns whether the wire is open.
static bool beginUsbWire(const bool wait) {
  constexpr unsigned long kUsbEnumerationFloorMs = 250;
  static bool begun = false;
  if (begun) return true;
  if (const unsigned long appMs = millis(); appMs < kUsbEnumerationFloorMs) {
    if (!wait) return false;
    delay(kUsbEnumerationFloorMs - appMs);
  }
  Serial.begin(115200);
  begun = true;
  return true;
}

// Whether someone is waiting for this boot: a wake, a power-on or a planned restart. After a crash, a watchdog or a
// reset from the host the log from the first line is worth more than the time.
static bool bootIsWaitedFor() {
  const esp_reset_reason_t reason = esp_reset_reason();
  return reason == ESP_RST_DEEPSLEEP || reason == ESP_RST_POWERON || reason == ESP_RST_SW;
}
#endif

// Opens the USB log once its time has come (beginUsbWire()), and at the last call whatever the time.
static void openSerialLogWhenDue([[maybe_unused]] const bool wait) {
#ifdef ENABLE_SERIAL_LOG
  static bool asked = false;
  if (asked || !beginUsbWire(wait)) return;
  asked = true;
  if (openSerialLogIfHostPresent()) BootDiag::markPhase(BootPhase::SerialUp);
#endif
}

void setup() {
  // FIRST statement, ahead of the NVS read and the wake gate: on the X4 the battery
  // MOSFET is gated by GPIO13 (BoardProfile power.latch0), and BoardConfig documents a
  // hardware revision in the field that does NOT self-latch — those units stay powered
  // only while the power button physically bridges the rail. holdPowerRails() drives the
  // latch and is the SDK's documented "call it first thing in setup()" contract
  // (BoardConfig.h: selectDevice() re-asserts it once the real board is known, on the
  // premise that the consumer already called it once).
  //
  // Until this landed, the latch was first asserted inside gpio.begin() — after the NVS
  // read, after the wake gate's up-to-300 ms hold window, after three full
  // heap_caps_check_integrity_all() walks and the OTA state read. A non-self-latching
  // unit therefore had to be held for the whole of that (plus the ~200-300 ms bootloader
  // that millis() does not count) or the rail dropped mid-boot and nothing happened at
  // all: the panel still showed the sleep screen, so it read as "stuck asleep, the power
  // button does nothing" (issue #155). Asserting it here is a no-op on self-latching
  // units and costs one GPIO write.
  //
  // Safe before device detection: the dual C3 binary boots with the X4 profile, whose
  // latch0 is GPIO13; the X3 profiles leave latch0 unassigned and carry GPIO13 as their
  // SD rail enable, which wants HIGH at boot anyway. selectDevice() in gpio.begin()
  // re-runs holdPowerRails() with the resolved profile. It stays ahead of the serial
  // bring-up below because that one can spend up to 250 ms in delay() after a reset: on a
  // non-self-latching unit the rail must already be held before anything blocks for that long.
  BoardConfig::holdPowerRails();
  // What the software clock needs of this moment, before anything below can block.
  HalClock::noteWake();
  // Does not return from the timer wakes that the software clock puts into a long sleep (the X4).
  HalPowerManager::sleepOnAfterClockTimer();

  // On a power-on reset the RTC timer started with the rail, so it minus millis() is what ran before the app: the ROM
  // and the second-stage bootloader. Read before anything below can block. The raw counter, not esp_rtc_get_time_us():
  // that one starts counting at the first calibration, in the app's startup, and drops the ticks before it -- which
  // are exactly the ones wanted here (it measured 1 ms on an X3 cold boot).
  if (esp_reset_reason() == ESP_RST_POWERON) {
    const uint64_t sincePowerOnMs = rtc_time_slowclk_to_us(rtc_time_get(), esp_clk_slowclk_cal_get()) / 1000;
    const unsigned long appMs = millis();
    if (sincePowerOnMs > appMs) {
      BootDiag::setPreAppMs(static_cast<uint16_t>(std::min<uint64_t>(sincePowerOnMs - appMs, UINT16_MAX)));
    }
  }

  BootDiag::markPhase(BootPhase::SetupEntry);
  // Load just the settings we need before any other init, so the wake gesture mirrors
  // whichever press type(s) the user configured to put the device to sleep.
  SETTINGS.loadStartupFromNvs();
  BootDiag::markPhase(BootPhase::NvsSettings);
  // Ahead of the serial bring-up below: its delay() used to come first, and a press
  // released during it found the pin HIGH and was refused, so it lengthened the hold every
  // wake needs, release builds included. Neither this nor the NVS read logs anything, which
  // is all the TX timeout below has to come first for.
  {
    const auto hold = CrossPointSettings::wakeHoldFor(BootDiag::preAppMs());
    gpio.startWakeGate(wakeGestureFromSettings(), hold.requiredMs, hold.heldBeforeAppMs);
  }
  // The gate goes on judging the press while the hardware below starts; finishWakeGate() collects the verdict.

#ifdef ENABLE_SERIAL_LOG
  beginUsbWire(/*wait=*/!bootIsWaitedFor());
#endif
#if defined(ENABLE_SERIAL_LOG) && defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT
  // AHEAD OF THE FIRST LOG LINE IN setup(), AND LOAD-BEARING. Do not move it later, put a
  // log line above it, or raise the value.
  //
  // HWCDC's default TX timeout is 100 ms, and a log write blocks for it whenever
  // no host is draining the endpoint. On a transport that writes unconditionally
  // (FREEINK_LOG_TRANSPORT_USB_CDC_WRITE — the T5S3, where HWCDC's `operator
  // bool` reads false under a monitor, so the readiness guard cannot be used),
  // that is per log line. A boot's worth of them blocks long enough to trip the
  // INTERRUPT watchdog: TG1WDT_SYS_RST before one line reaches the wire.
  //
  // This previously sat ~126 lines into setup(), after gpio.begin() and several
  // BootDiag::markPhase()/LOG_ calls — i.e. after the damage was already done, which is
  // exactly how it looked like a hang rather than a logging problem. It is also
  // deliberately outside the isUsbConnected() gate further down: the T5S3 has no
  // usbDetect pin, so that gate can read false precisely when this matters.
  // It only sets the value, so it is valid before Serial.begin(), and begin() keeps it.
  logSerial.setTxTimeoutMs(1);
#endif

  // print_errors=true: the corrupt block's address and overwritten values go to the
  // boot console (USB-CDC on boot — the same channel the panic dumps reach), giving the
  // exact damaged block for THIS build so the written value can be symbolized.
#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
  s_heapOkSetupEntry = heap_caps_check_integrity_all(/*print_errors=*/true);
#else
  heap_caps_check_integrity_all(/*print_errors=*/true);
#endif
  // Before the first restart of our own, just below: a new firmware stays only once its first screen is drawn
  // (confirmUpdateOnFirstScreen()).
  update_trial::begin();

  // Heap integrity check — must run before any allocation.
  //
  // The ESP32-C3 does not zero DRAM on a soft/WDT reset, so the heap metadata
  // from the previous boot is still in place. If that boot ended with a watchdog
  // timeout while malloc/free was mid-flight, the TLSF free-block sentinel
  // (0xabba1234) will have been partially overwritten. Any subsequent heap walk
  // (malloc, free, getMaxAllocHeap, heap_caps_check_integrity) will then read
  // the corrupted sentinel and either crash or loop until the interrupt WDT fires,
  // producing another WDT reset — a self-perpetuating crash loop.
  //
  // Mitigation: detect corruption here and reset immediately via esp_restart().
  // esp_restart() triggers a SW_CPU_RESET which goes through the ROM bootloader,
  // re-initialises DRAM fully, and produces a clean heap on the following boot.
  // A RTC_NOINIT latch prevents infinite loops if the corruption re-appears.
  //
  // print_errors=true writes details to UART0 before Arduino Serial is open.
  {
    static constexpr uint32_t HEAP_CORRUPTION_BOOT_MAGIC = 0xBEEF4321;
    const bool alreadyAttempted = (heapCorruptionBootLatch == HEAP_CORRUPTION_BOOT_MAGIC);
    if (!alreadyAttempted && !heap_caps_check_integrity_all(/*print_errors=*/true)) {
      heapCorruptionBootLatch = HEAP_CORRUPTION_BOOT_MAGIC;
      // flash-area: not chosen yet this early in boot, so nothing in it to keep.
      esp_restart();  // clean DRAM reset — heap will be intact on next boot
    }
    heapCorruptionBootLatch = 0;  // clear latch on a clean-heap boot
  }
  const bool heapIntactAtBoot = heap_caps_check_integrity_all(/*print_errors=*/false);

  // Read-and-clear so a panic later in setup() doesn't loop into silent reboot.
  // Bound the target range too — RTC_NOINIT memory is uninitialized on cold boot.
  const bool isSilentReboot = (silentRebootMagic == SILENT_REBOOT_MAGIC);
  const uint32_t silentRebootTargetSnapshot =
      (isSilentReboot && silentRebootTarget <= SILENT_REBOOT_TARGET_MAX) ? silentRebootTarget : 0;
  // Read-and-clear alongside the magic: a stale 1 here must not outlive the reboot that set it.
  const bool lightWasOnAtSilentReboot = isSilentReboot && silentRebootLightOn == 1;
  const uint32_t slideSwitchAtSilentReboot = isSilentReboot ? silentRebootSlideSwitch : 0;
  const uint32_t sleepEventsSentSnapshot = isSilentReboot ? sleepEventsSent : 0;
  const bool powerReleasedAtSleepEventsRestart =
      isSilentReboot && sleepEventsPowerReleased == SLEEP_EVENTS_POWER_RELEASED;
  silentRebootMagic = 0;
  silentRebootTarget = 0;
  silentRebootLightOn = 0;
  silentRebootSlideSwitch = 0;
  sleepEventsSent = 0;
  sleepEventsPowerReleased = 0;
  if (!isSilentReboot) {
    heapRecoveryRestartLatch = 0;
  }

  // When rebooting back into the USB serial-transfer activity (after the host's
  // open-triggered reset), keep all boot LOG_* off the wire so the reconnecting
  // host sees a clean binary protocol stream, not interleaved boot logs. The
  // activity unmutes on exit; a plain boot is unaffected.
  if (silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SERIAL_TRANSFER) {
    setSerialWireMuted(true);
  }

#if defined(FREEINK_DEVICE_LILYGO) && FREEINK_DEVICE_LILYGO
  // LilyGo T5S3 board-support, FIRST: its begin() owns the shared I2C bring-up
  // and the SD SPI bus, deselects the LoRa radio that shares that bus (an
  // undriven CS there corrupts SD transactions), disables LoRa/GPS, configures
  // the BOOT button, and registers the PCA9535 expander's user button through
  // InputManager::setButtonHook(). Without it the board has no working buttons
  // at all and an uncontested SPI bus. Placement matches upstream/feat-touch.
  BoardT5S3::begin();

  // The board-profile corrections that used to live here (capacitive home key,
  // PCF8563 RTC, bezel insets) are now upstream in LILYGO_T5_PRO_GT911 via
  // Free-Ink/freeink-sdk#47, so the overrides are gone. BoardT5S3::begin() above
  // still has to run before gpio.begin(), because it owns the shared I2C bring-up
  // and the SD SPI bus and registers the PCA9535 button hook.
#endif

  powerManager.setSleepStepHook(onSleepStep);
  HalSystem::begin();
  // Create the shared-SPI-bus mutex before anything can touch the panel or the
  // SD card, so no first-use allocation happens inside a refresh or read path.
  HalSpiBus::begin();
  // Same reasoning for the shared I2C bus (touch + RTC + fuel gauge): create the
  // mutex before gpio.begin() can start the sampler, so no first-use allocation
  // lands in a touch poll. Compiles away on non-touch boards.
  HalI2cBus::begin();
#if BOARD_SUPPORT_OWNS_BUSES
  // One lock for one bus. The board-support layer drives the PCA9535 and the
  // TPS65185 under a mutex of its own, and LovyanGFX's EPD panel task runs those
  // helpers on EVERY refresh to raise the panel rails -- while the GT911 is
  // polled from the input sampler and the RTC and gauge from this task, all
  // under HalI2cBus. Two mutexes over one Wire serialise nothing, and the
  // failure is not a bad register read: a collided power-up returns false,
  // Panel_EPD's task ignores that, and the frame is clocked out with the
  // high-voltage rails down -- a page that lands weakly or not at all, then gets
  // repainted by the next refresh.
  //
  // Here rather than inside HalI2cBus because this is the one file that already
  // knows which board it is; the HAL takes a handle and asks no questions.
  HalI2cBus::adoptMutex(BoardT5S3::i2cMutexHandle());
#endif
  gpio.begin();
  // Bus start-up must follow gpio.begin(): that runs inputMgr.begin(), and on a
  // touch board the SDK's GT911 init starts the shared I2C bus itself. The owner
  // detects that and stands down rather than re-initialising it. See HalI2cBus.h.
  HalI2cBus::ensureBusStarted();
  powerManager.begin();
  halTiltSensor.begin();

  // The board's Wi-Fi TX-power ceiling (BoardProfile::wifiMaxTxPower, quarter-dBm): only the
  // EEGO A4 sets one, 15 dBm, the cap its stock firmware applies. The IDF takes it only once
  // Wi-Fi has started, so it is applied on every STA and AP start rather than at each place
  // that brings Wi-Fi up. Compiled in only for a build whose board has a cap; the one build
  // that holds two boards (X3 + X4) has none.
  // Ported from crosspoint-reader/crosspoint-reader PR #3993
  // ("fix: Add WiFi TX power limit configuration", Justin Mitchell).
  if constexpr (BoardConfig::DEFAULT_DEVICE.wifiMaxTxPower != 0) {
    const auto applyTxCap = [](arduino_event_id_t, arduino_event_info_t) {
      const esp_err_t err = esp_wifi_set_max_tx_power(static_cast<int8_t>(BoardConfig::ACTIVE.wifiMaxTxPower));
      // Events are delivered on another task, so Wi-Fi can be off again by now: leaving the hotspot on the A4
      // logged NOT_STARTED here. Nothing is left to cap then, and the next start sets it again.
      if (err == ESP_ERR_WIFI_NOT_STARTED || err == ESP_ERR_WIFI_NOT_INIT) return;
      if (err != ESP_OK) LOG_ERR("WIFI", "TX power cap failed: %d", err);
    };
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_STA_START);
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_AP_START);
  }
  // Registered here for every join, like the cap above, rather than called at each place that joins a network.
  TcpDontFragment::applyToEveryJoin();
  gpio_deep_sleep_hold_dis();  // Release deep sleep GPIO hold state from previous sleep cycle
  BootDiag::markPhase(BootPhase::HwInit);

  // Both early sleeps below need the verdict, and nothing past them may run for a press that is refused.
  BootDiag::setWakeCheck(gpio.finishWakeGate());
  BootDiag::markPhase(BootPhase::WakeGate);

  const auto wakeupReason = gpio.getWakeupReason();

  if (wakeupReason == HalGPIO::WakeupReason::AfterUSBPower) {
#if FREEINK_CAP_USB_MSC
    // Boards that can act as a USB drive must stay awake here. Leaving USB Drive
    // reboots the device with the cable still plugged in, so this wake reason is
    // the normal way back — sleeping through it would strand the reader in a
    // replug loop with no USB Serial/JTAG console to see it happen.
    LOG_DBG("MAIN", "Wakeup reason: After USB Power => staying awake (USB Drive board)");
#else
    // If USB power caused a cold boot, go back to sleep immediately without initializing subsystems
    LOG_DBG("MAIN", "Wakeup reason: After USB Power => Deep sleep");
    halTiltSensor.deepSleep();
    // Same policy the device slept under, not startDeepSleep()'s default — see
    // keepClockAliveForSleep(). restore() has not run this early: saveBeforeSleep() takes
    // the clock up itself.
    const bool keepLpAlive = keepClockAliveForSleep();
    // This boot is being abandoned before Storage.begin(), so it writes no boot record,
    // and on an X4 sleeping with the latch cut the breadcrumb dies with the rail. Count it
    // in NVS instead — otherwise a run of these is invisible and the device just looks dead.
    BootDiag::noteAbortedBoot(BootDiag::SleepTrigger::UsbPowerBoot, BootDiag::wakeCheck().verdict);
    BootDiag::beginSleep(BootDiag::SleepTrigger::UsbPowerBoot, keepLpAlive, /*fromReader=*/false);
    HalClock::saveBeforeSleep();
    startDeepSleep(keepLpAlive);
    return;
#endif  // FREEINK_CAP_USB_MSC
  }

  openSerialLogWhenDue(/*wait=*/false);

  // Same fix as SystemStatus::collectFast(): the old deviceIsX3() ternary logged
  // "X4" on every S3 board, because deviceIsX3() is false there by construction.
  LOG_INF("MAIN", "Hardware detect: %s (%ux%u)", HalCapabilities::boardDisplayName(BoardConfig::ACTIVE.board),
          BoardConfig::ACTIVE.displayWidth, BoardConfig::ACTIVE.displayHeight);
  // The gate runs while the hardware starts, so this is the first chance to report it. INF
  // level: a rejected wake leaves no other trace, and release builds must be able to
  // answer "why did nothing happen when I pressed power".
  LOG_INF("BOOT", "Wake gate: %s (decided at %u ms, gate saw the press for %u ms, required %u ms)",
          HalGPIO::wakeVerdictName(BootDiag::wakeCheck().verdict), BootDiag::wakeCheck().decidedAtMs,
          BootDiag::wakeCheck().heldMs, BootDiag::wakeCheck().requiredMs);
  LOG_DBG("MAIN", "Wakeup reason: %d, millis=%lu, rawPowerPin=%d", static_cast<int>(wakeupReason), millis(),
          HalGPIO::powerPinPressed());
#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
  // Re-log the boot-time heap integrity results now that serial is open. The three
  // probes bracket the boot phases: preCtors CORRUPT ⇒ IDF/Arduino SDK init;
  // setupEntry CORRUPT (preCtors OK) ⇒ one of our C++ global constructors;
  // postOta CORRUPT (setupEntry OK) ⇒ the OTA-rollback/NVS block at the top of setup().
  LOG_INF("MEM", "Heap integrity at boot: preCtors=%s setupEntry=%s postOta=%s", s_heapOkPreCtors ? "OK" : "CORRUPT",
          s_heapOkSetupEntry ? "OK" : "CORRUPT", heapIntactAtBoot ? "OK" : "CORRUPT");
  {
    // Static-init bisect pairs (see BootHeapProbe.h). A CORRUPT slot whose paired "pre"
    // slot is OK convicts the global bracketed by that pair; all-OK pairs with
    // setupEntry=CORRUPT mean the writer is a global in an unprobed translation unit.
    const bool* s = bootHeapProbeSlots();
    LOG_INF(
        "MEM",
        "Static-init probes: preDisplay=%s postDisplay=%s preTheme=%s postTheme=%s mainFirst=%s mainLast=%s "
        "preHyphenation=%s postHyphenation=%s preGPIO=%s postGPIO=%s prePower=%s postPower=%s preTilt=%s postTilt=%s",
        s[0] ? "OK" : "CORRUPT", s[1] ? "OK" : "CORRUPT", s[2] ? "OK" : "CORRUPT", s[3] ? "OK" : "CORRUPT",
        s[4] ? "OK" : "CORRUPT", s[5] ? "OK" : "CORRUPT", s[6] ? "OK" : "CORRUPT", s[7] ? "OK" : "CORRUPT",
        s[8] ? "OK" : "CORRUPT", s[9] ? "OK" : "CORRUPT", s[10] ? "OK" : "CORRUPT", s[11] ? "OK" : "CORRUPT",
        s[12] ? "OK" : "CORRUPT", s[13] ? "OK" : "CORRUPT");
  }
  if (!s_heapOkSetupEntry) {
    // Corruption geometry: the bad head sits at SOC_ROM_STACK_START - 0x2000 across
    // builds — exactly 8 KB below the heap's top boundary, which abuts the ROM/startup
    // stack that static init runs on. Dump the words around the canary: a downward
    // stack spill leaves 0x42xxxxxx return addresses and 0x3fcdxxxx frame pointers;
    // anything else points at a different writer.
    const uintptr_t suspect = SOC_ROM_STACK_START - 0x2000;
    const uint32_t* base = reinterpret_cast<const uint32_t*>(suspect - 0x40);
    for (int row = 0; row < 8; row++) {
      LOG_INF("MEM", "dump %08x: %08lx %08lx %08lx %08lx", static_cast<unsigned>(suspect - 0x40 + row * 16),
              static_cast<unsigned long>(base[row * 4]), static_cast<unsigned long>(base[row * 4 + 1]),
              static_cast<unsigned long>(base[row * 4 + 2]), static_cast<unsigned long>(base[row * 4 + 3]));
    }
  }
#endif
  logStartupMemory("after_hw_init");

  if (wakeupReason == HalGPIO::WakeupReason::PowerButton && !BootDiag::wakeCheck().accepted()) {
    LOG_INF("BOOT", "Wake gate rejected the press (%s), returning to deep sleep",
            HalGPIO::wakeVerdictName(BootDiag::wakeCheck().verdict));
    halTiltSensor.deepSleep();
    // Go back down under the SAME policy the device slept under. Rejecting a press is a
    // "nothing happened" answer, so it must not change the power state: with the default
    // keepClockAlive=false this branch cut the X4 battery latch, so a single too-short tap
    // silently downgraded a sleeping device to a powered-off one (see
    // keepClockAliveForSleep()).
    const bool keepLpAlive = keepClockAliveForSleep();
    // Same as the USB path above, and this is the one that matters: a device waking,
    // refusing the press and sleeping again — several times a minute, leaving the panel
    // untouched — is indistinguishable from a dead one unless the aborts are counted
    // somewhere that survives the rail.
    BootDiag::noteAbortedBoot(BootDiag::SleepTrigger::WakeGateRejected, BootDiag::wakeCheck().verdict);
    BootDiag::beginSleep(BootDiag::SleepTrigger::WakeGateRejected, keepLpAlive, /*fromReader=*/false);
    HalClock::saveBeforeSleep();
    startDeepSleep(keepLpAlive);
    return;
  }

  // Past the last sleep that leaves the screen as it is, so the panel may start, beside the card and the settings
  // where the board can do that; setupDisplayAndFonts() waits for the rest of it. Not in the sleep-events boot, which
  // sends its events and goes to sleep again without the display.
  const bool sleepEventsBoot = silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS ||
                               silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS_TIMEOUT;
  if (!sleepEventsBoot) display.startBesideCard();

  // Recovery firmware mode: hold left side button (BTN_UP) together with the power button at
  // boot to skip directly to the SD-card firmware update screen. Useful on devices where USB
  // flashing has been locked down (e.g. recent X3 firmware).
  bool recoveryFirmwareMode = false;
  unsigned long keysFirstSampledMs = 0;  // 0: not a key wake, nothing sampled
  if (wakeupReason == HalGPIO::WakeupReason::PowerButton) {
    // Everything here sits between the wake gesture and the first paint, on a dark screen, so nothing here waits.
    //
    // The combo is read from fresh ADC samples (isHeldNow), which need no warm-up. The "hold Back at boot to skip
    // resuming the reader" check further down reads the debounced cache instead (isPressed), which takes a key once two
    // samples more than the 5 ms debounce apart agree: the first here, the second after the card mount. A loop of
    // samples stood here for that, 60 ms of every key wake (500 ms before that); since an S3 key wake counts as a
    // power-button wake, those boards paid it too (#1157).
    gpio.update();
    keysFirstSampledMs = millis();
    // Up normally, Down on a board that wires Up to the MCU's boot-mode strap.
    // There, holding Up through the reset enters ROM download mode instead of
    // running this firmware at all, so the combo could never fire and the user
    // is left looking at a device that appears dead. See upKeyIsBootStrap().
    const bool upIsStrap = HalCapabilities::upKeyIsBootStrap();
    // Not without an app slot to write into (ota_boot::idleAppPartition()): the picker could only fail.
    if (gpio.isHeldNow(upIsStrap ? HalGPIO::BTN_DOWN : HalGPIO::BTN_UP) && ota_boot::idleAppPartition() != nullptr) {
      recoveryFirmwareMode = true;
      LOG_INF("MAIN", "Recovery firmware mode (%s + POWER held at boot)", upIsStrap ? "DOWN" : "UP");
    }
    BootDiag::markPhase(BootPhase::RecoverySettle);
  }

  // Before the card, because a file is dated by the clock at the moment it is written. This used
  // to run after the first paint, so the boot record, the crash report and the resume path's state
  // save all went out with no clock or no zone: dated 1980 after a cold boot, UTC after a warm one.
  // After the early sleep paths above, which must not spend NVS writes on a boot they abandon.
  HalClock::restore();

  // SD Card Initialization
  // We need 6 open files concurrently when parsing a new chapter
  if (!Storage.begin()) {
    openSerialLogWhenDue(/*wait=*/true);
    LOG_ERR("MAIN", "SD card initialization failed");
    // An update that cannot read the card cannot be replaced from the card either. Back to the firmware that could;
    // without a readable card, that one says so.
    // flash-area: not chosen yet, so nothing in it to keep.
    if (update_trial::giveUp()) ESP.restart();
    setupDisplayAndFonts();
    BootDiag::markPhase(BootPhase::DisplayFonts);
    activityManager.goToFullScreenMessage("SD card error", EpdFontFamily::BOLD);
    BootDiag::markPhase(BootPhase::FirstPaint);
    BootDiag::logSummary();
    return;
  }
  if (keysFirstSampledMs != 0) {
    // The second sample (see the first, above). Clock and mount have taken 10 ms or more on every board measured; the
    // wait is for a boot where they do not.
    constexpr unsigned long KEY_SAMPLE_GAP_MS = 10;
    if (const unsigned long gapMs = millis() - keysFirstSampledMs; gapMs < KEY_SAMPLE_GAP_MS) {
      delay(KEY_SAMPLE_GAP_MS - gapMs);
    }
    gpio.update();
  }
  BootDiag::markPhase(BootPhase::SdMount);
  card_log::flush();
  bootloader_copy::save();
  openSerialLogWhenDue(/*wait=*/false);
  // Before anything opens a book's cache: a protected book's folder is enciphered under a key from this device's
  // secret (lib/BookProtection/CacheAtRest.h), and opens nothing without it.
  Storage.setCacheKeySource(book_protection::cacheFolderKey);
  // First point at which the card is writable. Files this boot's record and amends the
  // previous sleep's, so the pair "how the last sleep ended" / "how this boot started"
  // is on the card before anything later in setup() can hang or panic.
  const bool previousSessionSlept = BootDiag::persistBoot();
  // A settings or password file that a save cut short left under its .bak name goes back before anything loads it.
  // The search reads all of /.crosspoint, so it runs only where a save can have been cut: not after a sleep, nor
  // after a planned restart.
  if (!previousSessionSlept && !isSilentReboot) JsonFile::recoverCutSaves("/.crosspoint");
  // So does a book that a replace or a rename left under another name, after any session: the card can have refused
  // both names, and the File Manager asks for a restart then. It looks for one name in /.crosspoint, which on a card
  // with hundreds of books takes the X3 up to 24 ms, so a wake does it after its first paint, below.
  if (!previousSessionSlept) FileReplace::recoverCutRename();
  logStartupMemory("after_storage_begin");

  SETTINGS.loadFromFile();
  // Before the boot screens' refreshes: loop() keeps it in step afterwards.
  display.setThoroughHalfRefresh(SETTINGS.thoroughFullRefresh != 0);
  // APP_STATE is needed before display init so Quick Resume can skip the on-wake resync
  // and so the seamless-wake path can paint the LoadingIcon over the restored framebuffer.
  APP_STATE.loadFromFile();
  LOG_INF("MAIN", "Loaded state: book='%s' lastSleepFromReader=%d readerLoadCount=%u showBootScreen=%d",
          APP_STATE.openEpubPath.c_str(), APP_STATE.lastSleepFromReader ? 1 : 0, APP_STATE.readerActivityLoadCount,
          APP_STATE.showBootScreen ? 1 : 0);

  HalSystem::checkPanic();
  const esp_reset_reason_t bootResetReason = esp_reset_reason();
  const bool crashedBoot = HalSystem::isRebootFromPanic() || bootResetReason == ESP_RST_PANIC ||
                           bootResetReason == ESP_RST_INT_WDT || bootResetReason == ESP_RST_TASK_WDT ||
                           bootResetReason == ESP_RST_WDT || bootResetReason == ESP_RST_BROWNOUT;
  // A changed .txt is told by its size and time stamp, and without a set clock every file gets the same stamp
  // (HalStorage::begin()): a new report as long as the last one would open with that one's laid-out text.
  if (HalSystem::isRebootFromPanic()) {
    clearBookCacheIfNeeded(std::string(FirmwareFiles::CRASH_REPORT_PATH), BookCache::Keep::ReadingState);
  }
  HalSystem::clearPanic();  // TODO: move this to an activity when we have one to display the panic info
  // Resolve the setting to a real table index once, here, rather than leaving the "never
  // chosen" sentinel in the field for the rest of the session. activeIndex() is what performs
  // the migration off the retired TIMEZONE enum, and it is idempotent on an index that is
  // already valid -- so doing it on every boot costs nothing and means the picker, the row's
  // displayed value and the next save all see a plain index instead of 255. Runs whether or not
  // a settings file existed, which the load path alone would not cover.
  SETTINGS.clockTimezone = timezones::activeIndex();
  timezones::applyToClock();
  // The flash area before anything uses it, so every boot says in its log where the area is, or that it has none, and
  // a board without the `spiffs` partition takes its PSRAM image while the PSRAM is still one block.
  FlashArea::get();
  if (!FlashArea::asExpected()) {
    LOG_ERR("FLA",
            "emergency mode: another firmware's partition table (`spiffs` %u KB, ours %u KB); a full install "
            "from the web flasher writes ours",
            static_cast<unsigned>(FlashArea::partitionBytes() / 1024),
            static_cast<unsigned>(FlashArea::kExpectedBytes / 1024));
  }
  // A CJK language's pack carries its CJK UI faces, so the faces are read straight from flash
  // instead of decoded per glyph (CjkUiFonts.h). Registered before the first pack is resolved.
  I18N.setPackExtension(&CjkUiFonts::packExtension());
  I18N.loadSettings();
  HyphenationPacks::begin();
  UITheme::getInstance().reload();
  ButtonNavigator::setMappedInputManager(mappedInputManager);
  buttonEventManager.setReaderActionQuery([](const uint8_t action, const MappedInputManager::Button button) {
    return activityManager.currentTakesButtonAction(static_cast<CrossPointSettings::BUTTON_ACTION>(action), button);
  });

  // Brightness and warmth are always restored. A normal wake starts with the
  // light off unless Restore Light on Wake is enabled; silent maintenance
  // reboots preserve the live state so a heap-recovery restart mid-chapter does
  // not go dark under the reader's hands. Inert on boards without a light.
  // Ported from upstream/develop (crosspoint-reader#2983).
  //
  // The two branches read different sources on purpose. A wake is a fresh start, so it asks the
  // stored PREFERENCE. A silent reboot is the firmware interrupting itself, so it asks what the
  // light was actually DOING when it did -- captured into RTC memory by armSilentReboot().
  // Reading the preference on this path was a bug: it is never cleared when a wake leaves the
  // light off, so "light on, Restore off, sleep, wake, open a WiFi screen" came back lit.
  //
  // A slide switch bound to the light decides a fresh start instead, as it does at the first pass of loop()
  // (applySlideSwitch()): restored from the preference, a light left on with the switch off came up for the 0.3 s
  // until that pass.
  const bool switchSetsLight =
      gpio.hasToggleSwitch() && SETTINGS.slideSwitchAction == CrossPointSettings::SLIDE_SWITCH_READING_LIGHT;
  const bool lightOnAtFreshStart =
      switchSetsLight ? gpio.isToggleSwitchOn() : SETTINGS.frontlightOn != 0 && SETTINGS.frontlightRestoreOnWake != 0;
  const bool restoreLightOn = isSilentReboot ? lightWasOnAtSilentReboot : lightOnAtFreshStart;
  if (slideSwitchAtSilentReboot == SLIDE_SWITCH_APPLIED_OFF || slideSwitchAtSilentReboot == SLIDE_SWITCH_APPLIED_ON) {
    slideSwitchAppliedAction = SETTINGS.slideSwitchAction;
    slideSwitchAppliedOn = slideSwitchAtSilentReboot == SLIDE_SWITCH_APPLIED_ON ? 1 : 0;
  }
  Frontlight.begin(SETTINGS.frontlightBrightness, SETTINGS.frontlightWarmth, restoreLightOn);
  // Clears mappings this board cannot perform — the case that makes it necessary
  // is an SD card moved from a board with a frontlight to one without, where the
  // stored action would otherwise be both inert and uneditable (the settings screen
  // does not offer it here). By the profile, as the settings list offers the light
  // actions: a light that did not answer this boot's begin() (the BOOX Picco's is
  // probed on I2C) would otherwise lose its bindings for good with the next save.
  CrossPointSettings::dropUnsupportedActions(SETTINGS, ButtonActionOptions::boardCaps());
  // Navigation follows the screen, not the panel: rotating the device rotates which physical
  // button means "up". The input layer sits below the renderer and so cannot ask it directly —
  // this bridges the two, and is queried live so it can never go stale.
  // See MappedInputManager::buttonFor and issue #87.
  MappedInputManager::setOrientationProvider([] {
    const auto held = renderer.getHeldOrientation();
    // Landscape swaps the key roles because a physical strip then stands vertically. A virtual strip
    // has no such place to stand, and swapping turned the real Up and Down keys into Left and Right:
    // Rename and Delete on the Starred Pages list, with nothing on screen to say so.
    if (HalCapabilities::frontStripIsVirtual() && (held == GfxRenderer::Orientation::LandscapeClockwise ||
                                                   held == GfxRenderer::Orientation::LandscapeCounterClockwise)) {
      return MappedInputManager::ScreenOrientation::Portrait;
    }
    switch (held) {
      case GfxRenderer::Orientation::LandscapeClockwise:
        return MappedInputManager::ScreenOrientation::LandscapeClockwise;
      case GfxRenderer::Orientation::PortraitInverted:
        return MappedInputManager::ScreenOrientation::PortraitInverted;
      case GfxRenderer::Orientation::LandscapeCounterClockwise:
        return MappedInputManager::ScreenOrientation::LandscapeCounterClockwise;
      case GfxRenderer::Orientation::Portrait:
        break;
    }
    return MappedInputManager::ScreenOrientation::Portrait;
  });

  BootDiag::markPhase(BootPhase::ConfigLoad);
  openSerialLogWhenDue(/*wait=*/true);
  // First serial output only here to avoid timing inconsistencies for power button press duration verification
  LOG_DBG("MAIN", "Starting CrossPoint version " CROSSPOINT_VERSION);
  logStartupMemory("before_display_fonts");
  if (sleepEventsBoot) {
    sendSleepEventsThenSleep(silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP_SEND_EVENTS_TIMEOUT,
                             powerReleasedAtSleepEventsRestart);
  }

  // Resolve the single boot-presentation decision. Skipping the splash also
  // skips the panel-clearing pass and the X3 initial-full-sync arming (see
  // HalDisplay::begin), so the first paint is FAST_REFRESH (~500ms) over the
  // retained frame and input dispatches against a visible UI.
  //
  // Both suppressed-splash flows set showBootScreen=false, so the saved frame is what tells
  // them apart: enterDeepSleep() persists one for Quick Resume, and for another sleep screen
  // where the page can be painted while the book opens (saveWakePage). Present means "restore it
  // and paint the loading icon"; absent means a plain reader resume, which paints nothing at
  // boot so the page gets the X3's one mandatory full sync (see BootResume::ReaderResume).
  const bool haveSleepFrame = !APP_STATE.showBootScreen && Storage.exists(SLEEP_FRAME_FILE);
  const BootResume resume = isSilentReboot             ? BootResume::Silent
                            : APP_STATE.showBootScreen ? BootResume::Splash
                            : haveSleepFrame           ? BootResume::QuickResume
                                                       : BootResume::ReaderResume;

  // Booting straight into the USB serial-transfer activity? Skip SD-font
  // discovery (only built-in UI fonts are used there) to shorten the reboot the
  // host is waiting through. Safe because that activity reboots on exit.
  const bool bootToSerialTransfer = (silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SERIAL_TRANSFER);
  setupDisplayAndFonts(resume != BootResume::Splash, bootToSerialTransfer);
  BootDiag::markPhase(BootPhase::DisplayFonts);
  logStartupMemory("after_display_fonts");
  // A chapter build with nothing lent takes a region of PSRAM, as large as the block the board lends instead of its
  // framebuffer, rather than the 10 KB parse arena: the X4 Pro's resident builds laid out at less than half the speed.
  if (HalCapabilities::keepsSecondaryBuffer()) Section::setOwnedBuildRegionBytes(WordShapeCache::kLargeArenaBytes);

  // A wake straight back into the book (the last branch of the routing below). Decided before the paint, so that the
  // boot-loop guard -- the path cleared from the state until the reader has opened the book -- goes into the one state
  // write the Quick Resume and reader-resume branches make anyway, ahead of their paint: a resume writes state.json
  // once here and once when the reader is in, not twice here. Back is the one held through the wake.
  // Skip auto-reopening the last book after a crash/watchdog/brownout reboot so a crashing book
  // does not immediately crash a second time (and overwrite /crash_report.txt) before routing to Home.
  const bool wakeIntoBook = APP_STATE.lastSleepFromReader && !APP_STATE.openEpubPath.empty();
  const bool resumeIntoBook = !recoveryFirmwareMode && !crashedBoot && resume != BootResume::Silent && wakeIntoBook &&
                              !mappedInputManager.isPressed(MappedInputManager::Button::Back) &&
                              APP_STATE.readerActivityLoadCount == 0;
  const std::string resumePath = resumeIntoBook ? APP_STATE.openEpubPath : std::string();
  if (resumeIntoBook) {
    APP_STATE.openEpubPath = "";
    APP_STATE.readerActivityLoadCount++;
  }
  // The saves below come before the book opens, so they skip state-copy.json (CrossPointState::Copy). A cut one
  // leaves state.json unreadable and the next boot loads the copy the last sleep wrote, which resumes into the book
  // once more: its own wake writes the boot-loop guard again before the book opens.
  bool stateSaved = false;

  switch (resume) {
    case BootResume::Silent:
      // After a silent reboot the panel still shows the previous session's pixels but
      // the SDK's RED-RAM diff buffer was cleared by begin(). A FAST refresh would only
      // flip pixels the SDK *thinks* changed, leaving the old screen visible. Force the
      // first paint to HALF_REFRESH so the panel cleanly repaints; subsequent paints
      // resume FAST as normal.
      renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
      break;
    case BootResume::QuickResume: {
      // One-shot flag: re-arm the splash for the next non-quick-resume boot. Save
      // before any painting so a hang in the blocking paint path can't strand
      // us in a quick-resume-with-no-frame loop on the next boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile(CrossPointState::Copy::Skip);
      stateSaved = true;
      GfxRenderer::Orientation pageDrawnIn = GfxRenderer::Portrait;
      if (loadSleepFrameBuffer(pageDrawnIn)) {
        // Frame restored: the loading icon bottom left, in the orientation the page was read in, where Quick Resume's
        // moon was (portrait for its frame: the moon is drawn after the reader put portrait back). Worth the mandatory
        // full sync because the restored frame IS the reader page — the user reads their book while it loads rather
        // than watching an interstitial.
        const GfxRenderer::Orientation bootOrientation = renderer.getOrientation();
        renderer.setDrawOrientation(pageDrawnIn);
        const auto pageHeight = renderer.getScreenHeight();
        const int inset = PanelCorners::pictureInset(renderer.getPanelCorners().bottomLeft);
        renderer.drawImage(LoadingIcon, inset, pageHeight - LOADINGICON_HEIGHT - inset, LOADINGICON_WIDTH,
                           LOADINGICON_HEIGHT);
        renderer.setDrawOrientation(bootOrientation);
        // Started, not waited for, where the card can be read meanwhile: the book opens during the
        // waveform, and the reader's first refresh, a FAST over this page, finishes it first (every
        // display call does, under the bus lock). Painted to the end before anything else elsewhere.
        if (display.cardReadableDuringRefresh()) {
          renderer.triggerDisplay(HalDisplay::HALF_REFRESH);
        } else {
          renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        }
      } else if (wakeIntoBook) {
        // Frame file unreadable on a wake into the book: paint nothing before the reader's page,
        // as a plain reader resume does (see that branch for the HALF).
        renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
      } else {
        activityManager.goToBoot();  // frame file missing, fall back to the splash
      }
      break;
    }
    case BootResume::ReaderResume:
      // Deliberately paints nothing: the panel keeps physically showing the sleep screen until
      // the reader's own first render lands, so the X3's single mandatory full sync is spent on
      // the page instead of an interstitial. Still re-arms the splash for the next plain boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile(CrossPointState::Copy::Skip);
      stateSaved = true;
      // Because nothing painted, that first render lands on a panel still holding the sleep image
      // while begin() has just cleared the SDK's RED-RAM diff buffer — and seamless=true above
      // skipped the resync that would otherwise rebase it. A FAST refresh only flips the pixels
      // the SDK thinks changed, so the page composites over the sleep screen instead of replacing
      // it (issue #158). Same failure and the same one-shot cure as the Silent branch above.
      //
      // This does NOT cost the wake an extra refresh: it upgrades the page's OWN paint from FAST
      // to HALF rather than adding an interstitial, so the bargain this branch exists to make is
      // intact. X3 was never affected — Uc8253X3Driver arms _initialFullSyncsRemaining = 1, so its
      // first refresh drives every pixel whatever mode it asks for — and is unchanged by this.
      //
      // The override is renderer-level, so whichever activity paints first consumes it. That also
      // covers the routes where a ReaderResume boot lands on Home instead: Back held at boot,
      // readerActivityLoadCount > 0 after a reader crash, or a quick-resume sleep whose frame file
      // is missing. On the cache-miss path the indexing popup clears it on X4 and re-arms
      // forceHalfRefreshAfterPopup_ for the content page, which is the intended handoff.
      renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
      break;
    case BootResume::Splash:
      activityManager.goToBoot();
      break;
  }
  // The paints above are synchronous (BootActivity::onEnter -> displayBuffer), so this
  // stamp is the moment the panel finished the waveform — i.e. when the user actually
  // sees the logo. On a power-button boot it is also the first visible feedback of any
  // kind, which is what makes the gap back to `gate` the number that matters. A restored
  // page started without waiting is the exception: this stamps its start, and the page is
  // on the glass about one waveform later (the X3's _full: ~0.9 s).
  BootDiag::markPhase(BootPhase::FirstPaint);

  // Split checkpoints: two boots of the same firmware differed by 14780 B of free heap and, far
  // more importantly, by largest8 65524 vs 26612 at after_activity_route — and the only thing
  // that differed was the reading-stats file (1 book / 110 s vs 36 books / 100788 s). Boot min
  // free was 30044 against 69932, so the load also peaks ~40 KB transiently. That contig gap is
  // what decides whether a big chapter's section build finishes or aborts, so it needs to be
  // attributable to one of these three stores rather than inferred across boots.
  logStartupMemory("before_stores");
  loadDeferredStores();
  if (previousSessionSlept) FileReplace::recoverCutRename();
  // The recent-books list is not loaded here, nor anywhere: each call reads what it needs from
  // recent-books.bin (RecentBooksStore). Loaded at boot it split the largest free block for the
  // session -- the reader opened every book with 45 KB of it instead of 61 KB (X3).
  logStartupMemory("after_recent_books");
  // Nor is the bookmark index, for the same reason: GlobalBookmarkIndex.
  // READING_STATS holds no history: every consumer streams the file (ReadingStatsStore), so there
  // is nothing to load here. Keeping it resident used to cost, measured on X4 with 36 books,
  // ~15 KB of heap and largest8 65524 -> 26612 before the first book was even opened.
  BootDiag::markPhase(BootPhase::StoreLoad);

  renderPassesBeforeFirstScreen = activityManager.renderPassCount();
  if (recoveryFirmwareMode) {
    // Skip normal home/reader routing: jump straight into the SD firmware picker.
    activityManager.replaceActivity(
        std::make_unique<SdFirmwareUpdateActivity>(renderer, mappedInputManager, /*recoveryMode=*/true));
  } else if (resume == BootResume::Silent && (silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP ||
                                              silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP_TIMEOUT)) {
    // Sleep was requested while the framebuffers were released (web server
    // session). They exist again now — finish the interrupted sleep transition.
    // The forced HALF_REFRESH from the Silent branch above cleanly repaints the
    // panel (still showing the old session's pixels) with the sleep screen.
    LOG_INF("MAIN", "Resuming sleep transition after framebuffer-recovery reboot");
    // Or after a sleep-events boot, which sent the queue and left the sleep screen up.
    sleepEventsPass = sleepEventsSentSnapshot == SLEEP_EVENTS_SENT_DOWNLOADED    ? SleepEventsPass::SentDownloaded
                      : sleepEventsSentSnapshot == SLEEP_EVENTS_SENT_NO_DOWNLOAD ? SleepEventsPass::SentNoDownload
                                                                                 : SleepEventsPass::Send;
    enterDeepSleep(/*fromTimeout=*/silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SLEEP_TIMEOUT,
                   BootDiag::SleepTrigger::PowerHold, /*powerOff=*/sleepPowersOff == SLEEP_POWERS_OFF);
    return;  // not reached — enterDeepSleep() never returns
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SERIAL_TRANSFER) {
    // Reset fired while the USB transfer screen was open (host opened the port):
    // land straight back in it so the host's retried command is served.
    activityManager.goToSerialTransfer();
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_READER &&
             !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath);
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_CLOCK_SETTINGS) {
    activityManager.goToClockSettings();
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_KOREADER_SETTINGS) {
    activityManager.goToKOReaderSettings();
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_SETTINGS) {
    activityManager.goToSettings();
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_FILE_TRANSFER_OPDS) {
    activityManager.goToFileTransfer(NetworkMode::OPDS_BROWSER);
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_FILE_TRANSFER_CALIBRE) {
    activityManager.goToFileTransfer(NetworkMode::CONNECT_CALIBRE);
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_OPDS_BROWSER) {
    activityManager.goToBrowser();
  } else if (resume == BootResume::Silent && silentRebootTargetSnapshot == SILENT_REBOOT_TARGET_USB_DRIVE) {
    activityManager.goToUsbDrive();
  } else if (resume == BootResume::Silent) {
    // target == home (or reader with no open book): land on home — don't fall
    // through to the sleep-wake "resume reader" logic, which fires on stale
    // openEpubPath + lastSleepFromReader from a prior session.
    activityManager.goHome();
  } else if (!resumeIntoBook) {
    activityManager.goHome();
  } else {
    // The state already holds the boot-loop guard (resumeIntoBook, above): on the card if a resume branch wrote it,
    // here otherwise (the splash), before the book is opened.
    if (!stateSaved) APP_STATE.saveToFile(CrossPointState::Copy::Skip);
    // This is the wake-straight-back-into-the-book branch: tell the wake trace that the open
    // it is about to see is a resume, so its summary line separates resume cost from the cost
    // of an ordinary library open.
    WakeTrace::armResume();
    activityManager.goToReader(resumePath);
  }

  BootDiag::markPhase(BootPhase::ActivityRoute);
  logStartupMemory("after_activity_route");

  // The wake press may still be held. Arm the latch that swallows it (and its release
  // bounce) from the main loop rather than blocking here — see bootPowerReleasePending.
  // Skip on silent reboot: the firmware triggered the restart, so the button isn't held.
  if (!isSilentReboot) {
    bootPowerReleasePending = true;
    bootPowerReleasedSince = 0;
  }
  // All boot-time power-button handling (which drives inputMgr.update() directly)
  // is done — hand button sampling to the background sampler so presses are caught
  // on a steady ~10ms cadence even while the loop task is busy building sections.
  gpio.startInputSampler();
  SerialTestApi::begin(renderer);
  // Now that the background sampler is live, let long lib-layer tasks (cover image
  // decoders) poll for queued presses and yield so button input keeps priority.
  CooperativeAbort::setLongTaskAbortPredicate(&hasPendingKeyInput);
  CooperativeAbort::setTapAbortPredicate(&hasPendingTapInput);
  // Flush any pin state transitions that occurred during boot before entering the main loop
  mappedInputManager.update();
  buttonEventManager.drain();

  // Block held-power sleep for the first 2 seconds. On Quick Resume the user often releases
  // the wake-press a fraction late; without this guard the loop() power-hold check would
  // immediately fire enterDeepSleep().
  allowSleepAt = millis() + 2000;
  BootDiag::logSummary();
  logStartupMemory("setup_complete");
  wifi_session::recordBootBaseline();
  NetworkTestPort::begin(renderer);
}

// The first screen setup() routed to is on the panel: an update on trial has shown that it runs.
static void confirmUpdateOnFirstScreen() {
  if (!update_trial::running() || activityManager.renderPassCount() == renderPassesBeforeFirstScreen) return;
  if (activityManager.busyReason(/*includeBackground=*/false) == nullptr) update_trial::confirm();
}

// Dark Mode the other way, from the slide switch or a key or gesture bound to it (BTN_TOGGLE_DARK_MODE).
static void flipDarkMode() {
  DarkModeNow::flip();  // saves; the next frame takes the new polarity with a full refresh
  activityManager.requestUpdate();
}

// A board's slide switch (BOOX Picco) sets what it is bound to (SETTINGS.slideSwitchAction): at the first pass after a
// fresh start (a silent restart carries over what was applied), when it moves, and when the binding changes. The
// position is compared, not a change edge, because the input loops of the transfer screens drain the edge before this
// runs. In between, the bound setting is free to change from the UI. Based on crosspoint-reader PR #3947 (Justin
// Mitchell, handleSlideSwitch).
static void applySlideSwitch() {
  if (!gpio.hasToggleSwitch()) return;
  const bool on = gpio.isToggleSwitchOn();
  if (slideSwitchAppliedAction == SETTINGS.slideSwitchAction && slideSwitchAppliedOn == static_cast<int>(on)) return;
  slideSwitchAppliedAction = SETTINGS.slideSwitchAction;
  slideSwitchAppliedOn = on ? 1 : 0;
  switch (static_cast<CrossPointSettings::SLIDE_SWITCH_ACTION>(SETTINGS.slideSwitchAction)) {
    case CrossPointSettings::SLIDE_SWITCH_READING_LIGHT:
      if (!Frontlight.present()) return;
      // Boot has set the light from the switch already; the saved setting may still say otherwise.
      if (Frontlight.isOn() == on && (SETTINGS.frontlightOn != 0) == on) return;
      Frontlight.setOn(on);
      SETTINGS.frontlightOn = on ? 1 : 0;
      SETTINGS.saveToFile();
      break;
    case CrossPointSettings::SLIDE_SWITCH_DARK_MODE:
      if (DarkModeNow::isDark() == on) return;
      flipDarkMode();
      break;
    case CrossPointSettings::SLIDE_SWITCH_TOUCH: {
      // On is touch on, as on is the light on: off is Touch Lock.
      const uint8_t lock = on ? 0 : 1;
      if (SETTINGS.touchLock == lock) return;
      SETTINGS.touchLock = lock;
      SETTINGS.saveToFile();
      break;
    }
    case CrossPointSettings::SLIDE_SWITCH_NOTHING:
    case CrossPointSettings::SLIDE_SWITCH_ACTION_COUNT:
      return;
  }
  LOG_INF("SWITCH", "Slide switch %s", on ? "on" : "off");
}

// A finger in use: it reads a message, keeps the device awake and holds the clock up. Under Touch Lock a hand resting
// on the glass is none of that, but the pull that opens the light drawer and the contacts on the drawer are.
static bool touchInUse() {
  return gpio.wasTouchActivity() &&
         (SETTINGS.touchLock == 0 || activityManager.overlayOnTop() || mappedInputManager.wasLightPanelGesture());
}

void loop() {
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

  mappedInputManager.update();
  buttonEventManager.update();
  // A press or a tap reads a message that stays until one (the sleep join's notice): counted before any path below can
  // end the pass early.
  if (gpio.wasAnyPressed() || touchInUse()) ToggleNotice::notePress();

  if (activityManager.requiresExclusiveStorageLoop()) {
    // USB Drive has handed the raw SD card to a host and the filesystem is
    // unmounted. Everything below this point reads settings, writes progress,
    // takes screenshots or navigates — all of which need that filesystem — so
    // run the activity and nothing else. It leaves by rebooting, never by
    // transitioning, so there is no path out of here that we need to service.
    // The input was read at the top of the pass: read again here, the press was gone before the activity saw it.
    // A Bluetooth LE radio still up stops now, and none starts while the host has the card.
    BleRadio::Scene bleScene;
    bleScene.exclusiveStorage = true;
    BleRadio::service(bleScene);
    // A press set to Back is Back here too: the actions run further down, and a board without that key has a double
    // press of Confirm set to it. Read from the settings in RAM; every other action is dropped.
    ButtonEventManager::ButtonEvent press;
    while (buttonEventManager.consumeEvent(press)) {
      if (ButtonEventManager::configuredAction(press.button, press.type) == CrossPointSettings::BTN_BACK) {
        mappedInputManager.injectLogicalPress(MappedInputManager::Button::Back);
      }
    }
    activityManager.loop();
    restPanelAfterRefresh();
    if (activityManager.preventAutoSleep()) {
      // A host is attached: keep the clock up so MSC callbacks stay responsive.
      powerManager.setPowerSaving(false);
      delay(10);
    } else {
      // Nobody is attached; the activity times the wait out itself rather than
      // sleeping with the card detached, so a slower poll is safe here.
      powerManager.setPowerSaving(true);
      delay(50);
    }
    return;
  }

  // After the exclusive-storage return: both write to the card.
  applySlideSwitch();
  card_log::service();
  // The Bluetooth LE radio's pass (src/BleRadio.h): it follows the Bluetooth Remote setting, waits while Wi-Fi is up,
  // and polls the SDK.
  {
    BleRadio::Scene bleScene;
    bleScene.wanted = SETTINGS.bleRemote != 0;
    bleScene.wifiOn = WiFi.getMode() != WIFI_MODE_NULL;
    bleScene.wifiForeground = activityManager.wifiActivityOnStack();
    bleScene.inReader = activityManager.isReaderActivity();
    bleScene.localKey = gpio.wasAnyReleased();
    BleRadio::service(bleScene);
  }

  // The UI touch gate, refreshed every tick from the settings and the activity on
  // top (TouchGate.h). Touch Lock silences everything but the light drawer and the
  // swipe that opens it. Otherwise the reader keeps
  // touch whatever Touch Navigation says — touchReaderControls governs it there,
  // and giving one behaviour two switches only creates a way for a device to look
  // broken. Reader SUB-screens (contents, dictionary, the menu) are UI screens and
  // are gated with the rest: hence the reader ON TOP, not isReaderActivity(),
  // which also answers true under them and left them live. An overlay pulled
  // over the page (the light drawer) is the reader's, not a screen of its own:
  // gated as the page, or a swipe on the page opens a drawer touch cannot use.
  mappedInputManager.setTouchReach(
      TouchGate::reach(SETTINGS.touchLock != 0, SETTINGS.touchUiControls != CrossPointSettings::TOUCH_UI_OFF,
                       activityManager.readerOrItsOverlayOnTop(), activityManager.overlayOnTop()));
  // Must follow the drain above and precede every power consumer below.
  serviceBootPowerRelease();
  HalClock::updatePeriodic();
  halTiltSensor.update(static_cast<CrossPointTiltPageTurn::Value>(SETTINGS.tiltPageTurn),
                       static_cast<TiltRate::Axis>(SETTINGS.tiltAxis),
                       static_cast<CrossPointOrientation::Value>(SETTINGS.orientation), SETTINGS.autoRotate != 0,
                       activityManager.isReaderActivity());
  powerManager.serviceGaugeCapacityLoad();
  powerManager.serviceChargerSetup();

  renderer.setFadingFix(SETTINGS.fadingFix);
  display.setThoroughHalfRefresh(SETTINGS.thoroughFullRefresh != 0);
  renderer.setTextDarkness(SETTINGS.textDarkness);
  // Extra clearance from the panel edge, on top of the board profile's own inset. Pushed here
  // rather than once at boot so the Settings screen takes effect on the next render.
  renderer.setViewablePadding(SETTINGS.getEdgeMarginPadding());

  // Re-emit the boot summary when the serial link comes up. A power-up from deep sleep
  // re-enumerates USB, so a monitor attached across the wake misses everything setup()
  // printed — including the trace itself, which is the one line worth having.
  //
  // Strictly bounded, because `Serial` is not a reliable connect signal: HWCDC flips
  // itself to "disconnected" whenever its TX ring doesn't drain within the tx timeout
  // (see the buffer-sizing comment in setup()), which on a busy boot flaps several times
  // a second and once produced eight copies of this summary. The cap keeps a flapping
  // link from spamming the log while still catching a monitor attached late; anything
  // later than that is what `CMD:BOOTLOG` is for.
  {
    // Seeded true because setup() just emitted the summary: if the link was already up
    // then, this must not fire again on the first tick. A battery boot clears it on that
    // same tick (Serial is false), so a cable plugged in later still produces the edge.
    static bool serialWasUp = true;
    static uint8_t bootSummaryRepeats = 0;
    constexpr uint8_t MAX_BOOT_SUMMARY_REPEATS = 2;
    const bool serialIsUp = static_cast<bool>(Serial);
    if (serialIsUp && !serialWasUp && bootSummaryRepeats < MAX_BOOT_SUMMARY_REPEATS) {
      bootSummaryRepeats++;
      BootDiag::logSummary();
    }
    serialWasUp = serialIsUp;
  }

  if (Serial && millis() - lastMemPrint >= 10000) {
    // Keep runtime log lightweight: ESP.getMaxAllocHeap() walks heap metadata
    // and has triggered interrupt WDTs under heavy allocation churn.
    // CPU MHz included so the power-saving state (10 = idle low-power /
    // waveform wait, 160 = normal) is visible in a steady-state log.
    LOG_INF("MEM", "Free: %d bytes, Total: %d bytes, Min Free: %d bytes, CPU: %lu MHz", ESP.getFreeHeap(),
            ESP.getHeapSize(), ESP.getMinFreeHeap(), static_cast<unsigned long>(getCpuFrequencyMhz()));
#if defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM
    // Second line, tagged "PSRAM:", so scripts/debugging_monitor.py can tell the
    // two pools apart and give PSRAM its own subplot. The C3 emits nothing here
    // and its graph is unchanged. MaxAlloc is omitted for the same reason as the
    // internal-heap line above -- walking heap metadata on every tick is what
    // triggered the interrupt WDTs.
    LOG_INF("MEM", "PSRAM: Free: %u bytes, Total: %u bytes, Min Free: %u bytes", ESP.getFreePsram(), ESP.getPsramSize(),
            ESP.getMinFreePsram());
#endif
    // Right-sizing aid for the background button sampler task (2 KB allocated).
    // High-water is the min free stack ever seen; shrink the xTaskCreate size if
    // this stays comfortably high across a session.
    LOG_INF("MEM", "btnSampler stack high-water=%u bytes free (min ever)",
            static_cast<unsigned>(gpio.samplerStackHighWater()));
#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
    // loop() runs on the Arduino loopTask (16 KB stack: getArduinoLoopTaskStackSize(), which
    // freeink-sdk's FreeInkUI.cpp defines weakly as 16 * 1024), which also drives the reader's
    // sliced background section builds (serviceBackgroundWork → createSectionFile /
    // HTML parse / image dimension reads). That task is NOT covered by the render-task
    // stack instrumentation, yet is an equally plausible source of a stack-into-heap
    // spill (the original crash SP sat against SOC_ROM_STACK_START). High-water is the
    // minimum free stack ever seen by this task (bytes); a small/shrinking value here
    // would point the finger at the loop task rather than the render task.
    LOG_INF("MEM", "loopTask stack high-water=%u bytes free (min ever)",
            static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
#endif
    lastMemPrint = millis();
  }

  // Handle incoming serial commands,
  // nb: we use logSerial from logging to avoid deprecation warnings.
  // Skip while an activity owns the serial input (e.g. the USB serial
  // file-transfer activity): it drives a binary protocol on logSerial and this
  // line reader would otherwise steal bytes from its stream.
  // Only what has arrived is read; a line still on its way is finished on a later pass
  // (SerialLineBuffer says why). One line per pass, and none while a tap the last one sent still plays: a
  // script's next command waits for the loop to act on this one.
  static SerialLineBuffer serialLine;
  bool serialLineComplete = false;
  if (activityManager.currentOwnsSerialInput()) {
    serialLine.reset();
  } else if (SerialTestApi::readyForCommand()) {
    while (!serialLineComplete && logSerial.available() > 0) {
      serialLineComplete = serialLine.feed(static_cast<char>(logSerial.read()));
    }
  }
  // The serial test commands (CMD:..., see SerialTestApi.h and docs/serial-test-api.md).
  bool serialCommandRan = false;
  if (serialLineComplete) {
    SerialBuffers::arm();
    SerialTestApi::wire::use(/*network=*/false);
    serialCommandRan = SerialTestApi::handleLine(serialLine.take());
  }
  // The same commands from the network, one line per pass here too.
  if (std::string line; NetworkTestPort::service(!serialLineComplete && SerialTestApi::readyForCommand(), line)) {
    SerialTestApi::wire::use(/*network=*/true);
    serialCommandRan = SerialTestApi::handleLine(line);
  }

  // Before the POWER+DOWN block below, which returns while the combo is held.
  ScreenshotUtil::service(renderer, &SerialTestApi::sendScreenshot);

  // Check for any user activity (button press or release, screen touch) or
  // active background work.
  //
  // wasTouchActivity() is the touch analogue of wasAnyPressed/Released and must
  // be here: on a touch board a user can read a whole chapter by tapping and
  // never press a button, and without this the device would sleep under their
  // finger. Always false on non-touch boards.
  static unsigned long lastActivityTime = millis();
  // Start of the auto-sleep countdown. Follows lastActivityTime, and is additionally held
  // while the activity asks to stay awake without counting as activity (Activity::keepAwake()).
  static unsigned long sleepTimerStart = lastActivityTime;
  // isAnyPressed() alongside the edge checks: a button that is DOWN produces no press/release
  // edges, so an edge-only test reads a held finger as an idle device. With IDLE_DOWNCLOCK_MS at
  // 500 ms and ButtonEventManager's long-press at 1000 ms, every long press used to cross the
  // idle threshold mid-hold — the CPU dropped to 10 MHz and the action the long press triggered
  // then ran there. Harmless for most actions, fatal for one: a long press that brings WiFi up
  // (reader -> KOReader sync) reached WiFi.begin() at 10 MHz and wedged. Holding a button is
  // user activity by any reasonable reading, so count it as such. wasTouchActivity() is the same
  // argument for the touch boards: a finger on the glass raises no button edge at all.
  // A serial command is user activity too, and so is one still under way (an IDLE wait, a press
  // being followed to its frame): a device driven only over USB used to auto-sleep mid-test, and
  // to answer at 10 MHz, where the USB link can drop reply bytes unseen.
  if (serialCommandRan || SerialTestApi::commandPending() || gpio.wasAnyPressed() || gpio.wasAnyReleased() ||
      gpio.isAnyPressed() || touchInUse() || halTiltSensor.hadActivity() || activityManager.preventAutoSleep()) {
    lastActivityTime = millis();         // Reset inactivity timer
    powerManager.setPowerSaving(false);  // Restore normal CPU frequency on user activity
    sleepTimerStart = lastActivityTime;
    activityManager.noteUserActivity(lastActivityTime);
  } else if (activityManager.keepAwake() || NetworkTestPort::connected() || NetworkTestPort::aside()) {
    // Hold off the sleep timeout only. lastActivityTime also drives the idle governor below, so
    // stamping it here would pin the CPU at full speed for as long as the activity stays awake.
    sleepTimerStart = millis();
  }
  panelRest.note(renderer.refreshesCounted(), millis());

  // Power-hold timer for sleep. Hoisted above the screenshot block so the
  // screenshot path can clear it and avoid a stale POWER press triggering sleep
  // after the screenshot completes.
  static unsigned long powerHoldStart = 0;

  static bool screenshotButtonsReleased = true;
  if (gpio.isPressed(HalGPIO::BTN_POWER) && gpio.isPressed(HalGPIO::BTN_DOWN)) {
    if (screenshotButtonsReleased) {
      screenshotButtonsReleased = false;
      ScreenshotUtil::request(ScreenshotUtil::Target::Card);
      // Discard the POWER+DOWN presses so they don't fire Short/Long events
      // (e.g. page turn, sleep) once the user releases the combo.
      buttonEventManager.drain();
      powerHoldStart = 0;
    }
    return;
  } else {
    screenshotButtonsReleased = true;
  }

  const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
  if (millis() - sleepTimerStart >= sleepTimeoutMs) {
    LOG_DBG("SLP", "Auto-sleep triggered after %lu ms of inactivity", sleepTimeoutMs);
    enterDeepSleep(/*fromTimeout=*/true, BootDiag::SleepTrigger::Timeout, SETTINGS.powerOffOnTimeout != 0);
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    return;
  }
  if (batteryIsEmpty()) {
    enterDeepSleep(/*fromTimeout=*/true, BootDiag::SleepTrigger::LowBattery);
    return;
  }

  // Track power button hold for sleep.  We require a fresh press edge (wasPressed)
  // before starting to measure hold time, so that a hold carried over from boot
  // (wake-up press) is never misinterpreted as a "go to sleep" press.
  // The power button long-press is not user-remappable, so this path always owns it.
  // Sleep mapped to other buttons is handled by the dispatcher's BTN_SLEEP case below.
  if (gpio.wasPressed(HalGPIO::BTN_POWER)) {
    powerHoldStart = millis();
    LOG_DBG("MAIN", "loop: power button press detected (fresh edge)");
  }
  if (millis() >= allowSleepAt && gpio.isPressed(HalGPIO::BTN_POWER) && powerHoldStart > 0) {
    const unsigned long heldTime = millis() - powerHoldStart;
    if (heldTime > SETTINGS.getPowerButtonDuration()) {
      // If the screenshot combination is potentially being pressed, don't sleep
      if (gpio.isPressed(HalGPIO::BTN_DOWN)) {
        return;
      }
      LOG_DBG("MAIN", "loop: power button held for %lu ms (> %u ms), entering deep sleep", heldTime,
              SETTINGS.getPowerButtonDuration());
      enterDeepSleep();
      // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
      return;
    }
  }

  if (!gpio.isPressed(HalGPIO::BTN_POWER)) {
    powerHoldStart = 0;
  }

  // Refresh the battery icon when USB is plugged or unplugged.
  // Placed after sleep guards so we never queue a render that won't be processed.
  if (gpio.wasUsbStateChanged()) {
#ifdef ENABLE_SERIAL_LOG
    // A cable (or a host) that arrived after boot: open the log wire now rather
    // than staying mute until the next reboot. No-op once it is open.
    openSerialLogIfHostPresent();
#endif
    activityManager.requestUpdate();
  }
  // A wall charger enumerates no host, so only the charger IC sees it come and go (Picco, T5S3).
  if (powerManager.wasChargerInputChanged()) {
    activityManager.requestUpdate();
  }

  // Dispatch globally-configured button actions before handing control to the activity.
  // Only non-Default actions are intercepted here; Default falls through to the activity.
  {
    using BA = CrossPointSettings::BUTTON_ACTION;
    using B = MappedInputManager::Button;
    // Five percent, matching CrossInk's frontlight panel. Ten was too coarse:
    // the SDK maps percent to duty through a gamma-1.6554 curve, so most of the
    // usable range sits in the bottom third and a 10-point step there is a large
    // visible jump. The brightness slider remains the way to set an exact level.
    constexpr int LIGHT_STEP_PERCENT = 5;
    // Left and Right on a page that reverses them (activity on top: a right-to-left book under Follow Book) run the
    // opposite directional action; BTN_DEFAULT is not directional, so the reader's own built-in swap handles it and
    // nothing swaps twice.
    const bool mirrorLeftRight = activityManager.currentMirrorsLeftRight();
    auto actionFor = [&](const ButtonEventManager::ButtonEvent& ev) -> uint8_t {
      const uint8_t action = ButtonEventManager::configuredAction(ev.button, ev.type);
      const bool sideways = ev.button == B::Left || ev.button == B::Right;
      return sideways && mirrorLeftRight ? CrossPointSettings::mirroredDirection(action) : action;
    };
    // Reader-scoped actions are only meaningful inside the reader (they funnel through
    // dispatchButtonAction(), a no-op elsewhere). When such an action is configured on a
    // button but we are NOT in the reader, intercepting it would silently SWALLOW the
    // event — shadowing the current activity's own built-in handling for that button
    // (e.g. RecentBooks long-Left=remove / long-Right=info, which defaulted to
    // BTN_PREV_SECTION / BTN_NEXT_SECTION). Outside the reader we must let the original
    // (button, pressType) event fall through to the activity instead. The predicate is
    // shared with the gesture path, which needs the same answer for the same reason.
    //
    // "In the reader" is currentIsReaderActivity(), the reader ON TOP — the test
    // currentTakesButtonAction() starts from. isReaderActivity() also answers true under a screen opened
    // from the reader (its menu, TOC, starred pages), where the action would be claimed and then
    // dropped: in landscape the printed-page dialog lost its Double (±10) that way, because its
    // digit buttons are the front Left/Right and those carry a reader-scoped double by default.
    //
    // The one exception is a screen that opts in for a button it has no use for of its own: the
    // dictionary definition takes the page turns configured on Power, a button it otherwise ignores.
    const auto isReaderScopedAction = [](const uint8_t a) { return CrossPointSettings::isReaderScopedAction(a); };
    // Executes one resolved action. Extracted from the button loop below so the
    // gesture path runs exactly the same code: a gesture bound to "Reader Menu"
    // must do precisely what a button bound to it does, and two copies of this
    // ladder would not stay that way. Returns false only when the device is on
    // its way into deep sleep and the caller must stop. `pagesTurnedAhead`: a Double
    // whose Short already turned a page (ButtonEvent::shortWentAhead).
    //
    // `at`: the point of the page a gesture bound to one landed on ("Long tap on text"), so Dictionary looks up the
    // word there; x < 0 for every button and every other gesture.
    auto runAction = [&](const BA action, const uint8_t pagesTurnedAhead,
                         const GestureEventManager::Point at = GestureEventManager::Point{}) -> bool {
      // A reader action is the screen's to carry out (Activity::onButtonAction()). Whether it reaches the screen at
      // all is decided before this is called: the button loop below lets it fall through outside the reader, and
      // the gesture path does not claim the contact.
      if (isReaderScopedAction(action)) {
#if CP_TOUCH_UI
        if (at.x >= 0) {
          activityManager.dispatchButtonActionAt(action, at.x, at.y);
          return true;
        }
#endif
        activityManager.dispatchButtonAction(action, pagesTurnedAhead);
        return true;
      }
      switch (action) {
        case BA::BTN_GO_HOME:
          // From a book's page (its bars, note or drawer over it or not), Home comes up with the clean refresh Back
          // gives it: the reader's onExit() arms one only after an anti-aliased page, and a FAST over a B/W page left
          // the X4 a ghost of it (#1115).
          if (activityManager.readerOrItsOverlayOnTop()) ReaderUtils::enforceExitFullRefresh(renderer);
          activityManager.goHome();
          break;
        case BA::BTN_BACK:
          mappedInputManager.injectLogicalPress(B::Back);
          buttonEventManager.pushEventFront(
              {B::Back, ButtonEventManager::PressType::Short, millis(), /*bypassActionMapping=*/true});
          break;
        case BA::BTN_SLEEP:
        case BA::BTN_POWER_OFF:
          enterDeepSleep(/*fromTimeout=*/false, BootDiag::SleepTrigger::ButtonAction,
                         /*powerOff=*/action == BA::BTN_POWER_OFF);
          // enterDeepSleep() never returns; report it anyway rather than relying
          // on that, so the caller stops processing.
          return false;
        case BA::BTN_FORCE_REFRESH:
        case BA::BTN_FORCE_FAST_REFRESH: {
          const auto mode = action == BA::BTN_FORCE_FAST_REFRESH ? HalDisplay::FAST_REFRESH : HalDisplay::HALF_REFRESH;
          // The activity ON TOP gets the first say: the readers re-render their current page,
          // which keeps its gray planes and never flushes the EPUB reader's pre-rendered next
          // page. This used to ask isReaderActivity(), which is also true under the reader's menu
          // and TOC -- the refresh went to the reader, which was not drawing, and did nothing.
          //
          // Everything else re-flushes the frame on the panel, put in the write buffer first:
          // displayBuffer() ends in a buffer swap, so it holds the frame from TWO refreshes ago, and
          // flushing it as it stood briefly showed the previous screen. Where the frame is not known
          // the write buffer goes out as it stands, as before, and the log says so.
          if (!activityManager.handleForcedRefresh(mode)) {
            RenderLock lock;
            activityManager.ensureWriteBufferShowsPanel("Forced refresh");
            renderer.displayBuffer(mode);
          }
          break;
        }
        case BA::BTN_OPEN_BOOKMARKS:
          activityManager.goToGlobalBookmarks();
          break;
        case BA::BTN_SYNC_TIME:
          activityManager.goToSyncTime();
          break;
        case BA::BTN_CONFIRM:
          mappedInputManager.injectLogicalPress(B::Confirm);
          buttonEventManager.pushEventFront(
              {B::Confirm, ButtonEventManager::PressType::Short, millis(), /*bypassActionMapping=*/true});
          break;
        case BA::BTN_TOGGLE_TOUCH_UI: {
          const bool enabled = SETTINGS.touchUiControls == CrossPointSettings::TOUCH_UI_OFF;
          SETTINGS.touchUiControls = enabled ? CrossPointSettings::TOUCH_UI_ON : CrossPointSettings::TOUCH_UI_OFF;
          SETTINGS.saveToFile();
          // The gate itself is applied at the top of the next tick, from the
          // setting — one place decides it, so this cannot drift out of step.
          LOG_INF("MAIN", "Touch navigation %s", enabled ? "on" : "off");
          ToggleNotice::show(StrId::STR_TOUCH_UI_CONTROLS, enabled, /*afterFrame=*/false);
          break;
        }
        case BA::BTN_TOGGLE_DARK_MODE:
          flipDarkMode();
          LOG_INF("MAIN", "Dark Mode %s", DarkModeNow::isDark() ? "on" : "off");
          // No ToggleNotice: the panel inverted shows it (#930).
          break;
        case BA::BTN_TOGGLE_TOUCH_LOCK:
          SETTINGS.touchLock = SETTINGS.touchLock ? 0 : 1;
          // Refused where nothing but touch could switch it off again: a gesture bound to this, and no key that could.
          // The message then says it is off.
          CrossPointSettings::normalizeDependentSettings(SETTINGS);
          SETTINGS.saveToFile();
          // Applied by the touch gate at the top of the next tick, like Toggle Touch Navigation.
          LOG_INF("MAIN", "Touch lock %s", SETTINGS.touchLock ? "on" : "off");
          ToggleNotice::show(StrId::STR_TOUCH_LOCK, SETTINGS.touchLock != 0, /*afterFrame=*/false);
          break;
        case BA::BTN_SCREENSHOT:
          // Taken by ScreenshotUtil::service() on the next pass, or a few passes on if a render holds the buffers.
          ScreenshotUtil::request(ScreenshotUtil::Target::Card);
          break;
        // Frontlight control is global — handled here rather than through
        // dispatchButtonAction() because it is not the activity's business, and
        // it is as useful on the home screen as it is mid-page. The level is
        // persisted so it survives the next boot; the panel is not redrawn,
        // because nothing on it changed. No ToggleNotice either: the light
        // itself shows it (#930).
        case BA::BTN_LIGHT_TOGGLE:
          Frontlight.setOn(!Frontlight.isOn());
          SETTINGS.frontlightOn = Frontlight.isOn() ? 1 : 0;
          SETTINGS.saveToFile();
          break;
        case BA::BTN_LIGHT_BRIGHTER:
        case BA::BTN_LIGHT_DIMMER: {
          const int delta =
              (static_cast<BA>(action) == BA::BTN_LIGHT_BRIGHTER) ? LIGHT_STEP_PERCENT : -LIGHT_STEP_PERCENT;
          SETTINGS.frontlightBrightness = Frontlight.setBrightnessDelta(delta);
          // A step on a dark panel is meant as "light, this bright", not as a
          // silent no-op the user cannot see.
          if (!Frontlight.isOn()) {
            Frontlight.setOn(true);
            SETTINGS.frontlightOn = 1;
          }
          SETTINGS.saveToFile();
          break;
        }
        case BA::BTN_LIGHT_PANEL:
#if CP_TOUCH_UI
          activityManager.requestLightPanel();
#endif
          break;
        case BA::BTN_LIGHT_WARMER:
        case BA::BTN_LIGHT_COOLER: {
          const int delta =
              (static_cast<BA>(action) == BA::BTN_LIGHT_WARMER) ? LIGHT_STEP_PERCENT : -LIGHT_STEP_PERCENT;
          SETTINGS.frontlightWarmth = Frontlight.setWarmthDelta(delta);
          // No "turn the light on" inference here, unlike the brightness steps:
          // changing the colour of a light that is off says nothing about
          // wanting it lit, and it would be a surprising way to blind someone.
          SETTINGS.saveToFile();
          break;
        }
        // Bluetooth Remote on or off. Switching on with no remote saved opens the Bluetooth Remote screen on its
        // search: pairing is what comes next, and a radio with nothing saved has nothing to reconnect to.
        // Offered only where a BLE host is linked (ButtonActionOptions.h), and compiled only there: against BleRadio's
        // stubs the check below would be constant.
        case BA::BTN_TOGGLE_BLE_REMOTE: {
#if FREEINK_CAP_BLE_HID_HOST
          const bool on = SETTINGS.bleRemote == 0;
          SETTINGS.bleRemote = on ? 1 : 0;
          SETTINGS.saveToFile();
          LOG_INF("MAIN", "Bluetooth remote %s", on ? "on" : "off");
          if (on && BleRadio::savedRemoteCount() == 0) {
            activityManager.openBleRemote(/*search=*/true);
          } else {
            ToggleNotice::show(StrId::STR_BLE_REMOTE, on, /*afterFrame=*/false);
          }
#endif
          break;
        }
        case BA::BTN_IGNORE:
          // Explicit "do nothing": swallow the event so neither a global action nor the
          // activity's built-in behaviour fires. A press that produced a Long emits no
          // Short, so a long-press mapped to Ignore is fully inert — the release cannot
          // leak through as a page turn.
          break;
        default:
          // The reader actions, handed to the screen above, and BTN_DEFAULT, which never gets here: the callers
          // leave the press to the screen.
          break;
      }
      return true;
    };

#if CP_TOUCH_UI
    if (const BA action = activityManager.takeDrawerAction(); action != BA::BTN_DEFAULT) {
      // The screen below the light drawer first. Sleep needs it: Quick Resume, the overlay sleep screens and the wake
      // page all keep the frame on the panel, which still holds the drawer. Touch Lock's message goes over it.
      activityManager.requestUpdateAndWait();
      if (!runAction(action, 0)) return;
    }
#endif

    const bool confirmWaits =
        buttonEventManager.hasDoubleAction(B::Confirm) && !activityManager.currentKeepsConfirmGestures();
    mappedInputManager.setConfirmWaitsForGesture(confirmWaits);

    ButtonEventManager::ButtonEvent ev;
    // The events left to the screen, put back at the front of the queue in their order after this pass. An array, not
    // a vector: this runs on every loop pass, and a vector reserved here allocated on every one of them, events or
    // not. Each event taken off the queue leaves at most one here (itself, or the Back or Confirm press its action
    // puts back in its place), so the queue's capacity bounds it.
    ButtonEventManager::ButtonEvent defaultEvents[ButtonEventManager::MAX_QUEUED_EVENTS];
    int defaultCount = 0;
    const auto leaveToScreen = [&](const ButtonEventManager::ButtonEvent& event) {
      if (defaultCount < ButtonEventManager::MAX_QUEUED_EVENTS) defaultEvents[defaultCount++] = event;
    };
    // Takes back a Short of `button` left to the screen in this pass; false when there is none.
    const auto takeShortLeftToScreen = [&](const B button) {
      for (int i = 0; i < defaultCount; ++i) {
        const ButtonEventManager::ButtonEvent& left = defaultEvents[i];
        if (left.button != button || left.type != ButtonEventManager::PressType::Short || left.bypassActionMapping) {
          continue;
        }
        for (int j = i; j + 1 < defaultCount; ++j) defaultEvents[j] = defaultEvents[j + 1];
        --defaultCount;
        return true;
      }
      return false;
    };
    while (buttonEventManager.consumeEvent(ev)) {
      if (ev.bypassActionMapping) {
        leaveToScreen(ev);
        continue;
      }
      const uint8_t action = actionFor(ev);
      // Fall through to the activity when the event has no global effect here: either an
      // explicit Default mapping, or a reader-scoped action while not in the reader -- unless the
      // screen on top takes that action from this button (Activity::takesButtonAction()) -- or a
      // Confirm the screen keeps for itself (Activity::keepsConfirmGestures()).
      const bool keptByScreen = ev.button == B::Confirm && activityManager.currentKeepsConfirmGestures();
      if (keptByScreen || action == BA::BTN_DEFAULT ||
          (isReaderScopedAction(action) &&
           !activityManager.currentTakesButtonAction(static_cast<BA>(action), ev.button))) {
        leaveToScreen(ev);
        continue;
      }
      // A Double whose Short went ahead jumps the rest of the way once the screen has turned the Short's page. When
      // both came in this one pass, that Short is still here, waiting for the screen, which turns its page after this
      // runs: the pair is then one whole double again, and the Short is dropped.
      uint8_t pagesTurnedAhead = ev.shortWentAhead ? 1 : 0;
      if (pagesTurnedAhead > 0 && takeShortLeftToScreen(ev.button)) pagesTurnedAhead = 0;
      if (!runAction(static_cast<BA>(action), pagesTurnedAhead)) return;
    }

    for (int i = defaultCount - 1; i >= 0; --i) {
      ButtonEventManager::ButtonEvent& held = defaultEvents[i];
      if (confirmWaits && held.button == B::Confirm && !held.offeredToPolling) {
        mappedInputManager.injectLogicalPress(B::Confirm);
        held.offeredToPolling = true;
      }
      buttonEventManager.pushEventFront(held);
    }

    // Gestures. In the reader every gesture is live; elsewhere only swipes and
    // two-finger gestures are, because a tap on a list row is that row and no
    // arbitration between the two would be predictable. Swipes are safe to open
    // up: no non-reader screen consumes one, and it is what puts the reading
    // light within reach on the home screen in the dark — the case the reader
    // scope alone left with no answer at all.
    //
    // GestureEventManager reports only gestures the user has actually bound to
    // an action this screen can perform, and suppresses the contact when it
    // reports one. So an unbound gesture is untouched by this, and a bound one
    // cannot both run its action and fall through as a page turn.
    //
    // Not over a screen that keeps its contacts (Activity::keepsTouchContacts()): the light drawer's sliders follow
    // a finger, and a drag along one read as the swipe bound to an action (from PR #855, trungtypo).
    if (!activityManager.currentKeepsTouchContacts()) {
      BA gestureAction = BA::BTN_DEFAULT;
      GestureEventManager::Point gestureAt;
      // What a long press lands on, a link or a word, is the screen's to say (Activity::longPressSpotAt()).
      const auto longPressSpotAt = [](const int x, const int y) {
        return activityManager.currentLongPressSpotAt(x, y);
      };
      if (gestureEventManager.consumeAction(gestureAction, gestureAt, activityManager.currentIsReaderActivity(),
                                            mirrorLeftRight, longPressSpotAt) &&
          !runAction(gestureAction, 0, gestureAt)) {
        return;
      }
    }
  }

  const unsigned long activityStartTime = millis();
  activityManager.loop();
  const unsigned long activityDuration = millis() - activityStartTime;
  // Time spent inside the activity's loop() is work, not idle time. The OPDS browser downloads a book whole inside one
  // call, and turns DOWNLOADING (which holds off auto-sleep) only inside it, after the sleep check above: a download
  // longer than the sleep timeout put the device to sleep the moment it returned. Both clocks move, as the idle
  // governor below reads lastActivityTime and would light-sleep straight after the download. Both were stamped before
  // the call, so neither passes millis(). Ported from crosspoint-reader PR #4538 (John Stader, @jstader).
  lastActivityTime += activityDuration;
  sleepTimerStart += activityDuration;
  askForSleepJoinNotice();
  tellOfFailedSave();
  tellOfDamagedBookmarks();
  confirmUpdateOnFirstScreen();
  // A toggle action's message, once the frame the toggle asked for (if any) is on the panel.
  ToggleNotice::service(renderer);

  // After the activity's pass, so a pending CMD:IDLE sees what it queued.
  SerialTestApi::service();
  switch (SerialTestApi::takePowerRequest()) {
    case SerialTestApi::PowerRequest::None:
      break;
    case SerialTestApi::PowerRequest::Sleep:
      // The reply is already out; deep sleep ends the USB link, and only a button wakes the device.
      logSerial.flush();
      NetworkTestPort::finish();
      enterDeepSleep(/*fromTimeout=*/false, BootDiag::SleepTrigger::SerialCommand);
      return;
    case SerialTestApi::PowerRequest::Reboot:
      logSerial.flush();
      NetworkTestPort::finish();
      silentRestart();
      return;
    case SerialTestApi::PowerRequest::SleepScreen: {
#if SERIAL_TEST_API
      // CMD:SLEEP:SCREEN: the screen enterDeepSleep() paints, without the sleep. The state it reads is set as
      // enterDeepSleep() sets it and put back afterwards; BOOK= stands in for the last book for this screen.
      const std::string book = SerialTestApi::takeSleepScreenBook();
      const std::string savedPath = APP_STATE.openEpubPath;
      const bool savedFromReader = APP_STATE.lastSleepFromReader;
      APP_STATE.lastSleepFromReader = activityManager.isReaderActivity();
      if (!book.empty()) APP_STATE.openEpubPath = book;
      activityManager.goToSleep(/*fromTimeout=*/false);
      APP_STATE.openEpubPath = savedPath;
      APP_STATE.lastSleepFromReader = savedFromReader;
#endif
      break;
    }
  }

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG("LOOP", "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
    }
  }

  restPanelAfterRefresh();

  // Add delay at the end of the loop to prevent tight spinning
  // When an activity requests skip loop delay (e.g., webserver running), use yield() for faster response
  // Otherwise, use longer delay to save power
  if (activityManager.skipLoopDelay()) {
    powerManager.setPowerSaving(false);  // Make sure we're at full performance when skipLoopDelay is requested
    yield();                             // Give FreeRTOS a chance to run tasks, but return immediately
  } else {
    // Two-stage idle backoff, ported from crosspoint-reader PR #2525 (Brian Pugh /
    // @BrianPugh), which measured 9.68 mA -> 2.78 mA idle on an X3 with a PPK2.
    const unsigned long idleMs = millis() - lastActivityTime;
    // A still-held wake press is flushed before it reaches lastActivityTime, so the loop
    // reads as idle while the finger is down. Light sleep arms the power pin as a LEVEL
    // wake, which an already-LOW pin satisfies immediately: the chip would spin through
    // arm/sleep/reject/disarm every tick for as long as the user holds. Poll instead.
    if (idleMs >= HalPowerManager::IDLE_LIGHT_SLEEP_MS && !bootPowerReleasePending) {
      // Idle: light-sleep between polls instead of busy-delaying. Race-to-sleep —
      // run the brief wake windows at the normal clock, not the low one. The
      // board's sleep-floor current is paid per millisecond regardless of CPU
      // speed, so finishing the per-wake work ~16x faster and returning to sleep
      // costs less charge than stretching the window at 10 MHz. The downclock
      // below only serves the pre-sleep 100 Hz polling phase. When lightSleep()
      // declines, the fallback delay() runs at the normal clock too — but that
      // only happens when USB (externally powered), WiFi, or a render Lock (full
      // speed wanted anyway) is active, a button is mid-debounce, a finger is
      // down, or the board's touch or lit frontlight would not survive it
      // (LightSleepGate.h).
      //
      // The PSRAM boards poll at their low clock when it declines: that one leaves USB and a Bluetooth LE radio alone,
      // and one declines for as long as it idles (the T5S3). They come out of a slice at the normal clock like the
      // others, and change only when the answer does.
      const bool waitOnBus = powerManager.waitsOnBusClock();
      if (!waitOnBus) powerManager.setPowerSaving(false);
      refreshRestedPanel();
      powerOffPanelWhenIdle(lastActivityTime);
      if (powerManager.lightSleep(gpio)) {
        powerManager.setPowerSaving(false);
      } else {
        if (waitOnBus) powerManager.setPowerSaving(true);
        delay(10);  // declined (render Lock, WiFi, USB, mid-debounce, touch, frontlight): poll at 100 Hz
      }
    } else {
      // Response window after recent input: keep 100 Hz polling for snappy
      // interaction, but downclock once rapid-input bursts have settled — renders
      // re-raise the clock via HalPowerManager::Lock, so full speed only serves
      // loop bookkeeping here.
      if (idleMs >= HalPowerManager::IDLE_DOWNCLOCK_MS) {
        powerManager.setPowerSaving(true);
      }
      delay(10);
    }
  }
}
