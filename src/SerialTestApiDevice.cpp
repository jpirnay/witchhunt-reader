// The serial test commands that drive the device as a reader's hands do, and the settings: BTN, ACT, TOUCH, SWIPE,
// KEY, TAP, LIGHT, SLEEP, REBOOT, GET, SET, LOG, BOOTLOG, WEB. SerialTestApi.cpp dispatches to them.

#include <Arduino.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

#include "BootDiagnostics.h"
#include "SerialTestApiInternal.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/home/LibraryTab.h"
#include "network/WebAssets.h"
#include "util/ButtonPressQueue.h"
#include "util/SerialCommandGrammar.h"

#if SERIAL_TEST_API
#include <BitmapHelpers.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalFrontlight.h>
#include <I18n.h>
#include <Memory.h>
#include <Utf8.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SettingsByKey.h"
#include "TouchUi.h"  // CP_TOUCH_UI
#include "UiLanguage.h"
#include "util/CjkLookupRun.h"
#include "util/Dictionary.h"

extern MappedInputManager mappedInputManager;  // main.cpp: CMD:KEY presses its buttons
#endif

namespace SerialTestApi {

using SerialCommandGrammar::appendField;

#if SERIAL_TEST_API
namespace {

PowerRequest powerRequest = PowerRequest::None;

// CMD:SLEEP:SCREEN's BOOK=, taken by main.cpp when it paints the screen.
std::string sleepScreenBook;

}  // namespace

#endif  // SERIAL_TEST_API

// ---- BTN ------------------------------------------------------------------------------------

void cmdButton(const std::string_view arg) {
  using SerialCommandGrammar::PressKind;
  std::string_view name;
  PressKind kind = PressKind::Short;
  int holdMs = 0;
  if (!SerialCommandGrammar::parseButtonArg(arg, name, kind, holdMs, ButtonPressQueue::MAX_HOLD_MS)) {
    reply("BTN_ERROR:bad press ", arg);
    return;
  }
  struct NamedButton {
    const char* name;
    uint8_t index;
  };
  static constexpr NamedButton kButtons[] = {{"BACK", HalGPIO::BTN_BACK},  {"CONFIRM", HalGPIO::BTN_CONFIRM},
                                             {"LEFT", HalGPIO::BTN_LEFT},  {"RIGHT", HalGPIO::BTN_RIGHT},
                                             {"UP", HalGPIO::BTN_UP},      {"DOWN", HalGPIO::BTN_DOWN},
#if SERIAL_TEST_API
                                             {"POWER", HalGPIO::BTN_POWER}
#endif
  };
  for (const NamedButton& button : kButtons) {
    if (name != button.name) continue;
#if SERIAL_TEST_API
    // A held press plays out over its hold; a tap now would reach the screen before it ends.
    if (kind != PressKind::Hold && !heldPresses.idle()) {
      reply("BTN_ERROR:busy");
      return;
    }
#endif
    switch (kind) {
      case PressKind::Short:
        gpio.injectPress(button.index);
        break;
      case PressKind::Long:
#if SERIAL_TEST_API
        if (button.index == HalGPIO::BTN_POWER) {
          // Holding power sleeps the device, and that is main.cpp's hold timer reading the live
          // pin, which an injected press never reaches. Do what the hold does.
          powerRequest = PowerRequest::Sleep;
          reply("BTN_OK");
          return;
        }
#endif
        gpio.injectPress(button.index, /*longPress=*/true);
        break;
      case PressKind::Double: {
#if SERIAL_TEST_API
        // Two taps inside ButtonEventManager::DOUBLE_WINDOW_MS (300 ms), dated apart so the
        // classifier sees two presses. A button with no double action configured takes them as two
        // short presses, as it would from a finger.
        constexpr uint32_t kTapGapMs = 120;
        const uint32_t now = millis();
        gpio.injectPress(button.index, false, now > kTapGapMs ? now - kTapGapMs : 0);
        gpio.injectPress(button.index, false, now);
        break;
#else
        reply("BTN_ERROR:bad press ", arg);
        return;
#endif
      }
      case PressKind::Hold:
#if SERIAL_TEST_API
        if (!heldPresses.push(button.index, static_cast<uint16_t>(holdMs))) {
          reply("BTN_ERROR:busy");
          return;
        }
        break;
#else
        reply("BTN_ERROR:bad press ", arg);
        return;
#endif
    }
    noteEffect(Effect::Input);
    reply("BTN_OK");
    return;
  }
  reply("BTN_ERROR:unknown button ", name);
}

// ---- ACT ------------------------------------------------------------------------------------

namespace {

#if SERIAL_TEST_API
// READER:COLD: and READER:FIRST: what the open is to build again goes first. The reading state stays with both.
//
// COLD is our implementation of OPEN COLD in crosspoint-reader PR #4111 ("feat: control the reader over USB serial",
// @meimeiesther): the idea, the word and what it removes are theirs. FIRST is ours, on BookCache's selective clear.
//
// Replies and returns false when it cannot.
bool dropBeforeOpen(const std::string& path, const SerialCommandGrammar::ReaderTarget::Drop drop) {
  using Drop = SerialCommandGrammar::ReaderTarget::Drop;
  if (drop == Drop::Nothing) return true;
  if (!FsHelpers::hasEpubExtension(path) && !FsHelpers::hasTextBookExtension(path)) {
    reply("ACT_ERROR:COLD and FIRST are for EPUB, TXT and Markdown books");
    return false;
  }
  if (activityManager.isReaderActivity()) {
    reply("ACT_ERROR:a book is open, leave it first");  // its builds and its page use those files
    return false;
  }
  if (const char* const busy = activityManager.busyReason(/*includeBackground=*/true)) {
    reply("ACT_ERROR:busy, wait with IDLE first: ", busy);  // Home may be making this book's cover
    return false;
  }
  const Epub epub(path, "/.crosspoint");
  bool dropped = false;
  if (drop == Drop::Chapters) {
    epub.removeSpineCaches();
    dropped = !Storage.exists(Epub::spineCacheRoot(epub.getCachePath()).c_str());
  } else {
    dropped = epub.clearCache(BookCache::Keep::ReadingState);
  }
  if (!dropped) reply("ACT_ERROR:could not clear the cache of ", path);
  return dropped;
}
#endif

bool openReader(const std::string_view arg) {
#if SERIAL_TEST_API
  SerialCommandGrammar::ReaderTarget target;
  if (!SerialCommandGrammar::parseReaderTarget(arg, target)) {
    reply("ACT_ERROR:bad position ", arg);
    return false;
  }
  std::string path(target.path);
#else
  std::string path(arg);
#endif
  if (!Storage.exists(path.c_str())) {
    reply("ACT_ERROR:no such file ", path);
    return false;
  }
#if SERIAL_TEST_API
  if (!dropBeforeOpen(path, target.drop)) return false;
  using Kind = SerialCommandGrammar::ReaderTarget::Kind;
  switch (target.kind) {
    case Kind::Saved:
      break;
    case Kind::SpinePage: {
      // The hand-off the bookmark list uses (0-based); the reader applies it in onEnter().
      auto& jump = APP_STATE.pendingBookmarkJump;
      jump.active = true;
      jump.bookPath = path;
      jump.spineIndex = static_cast<uint16_t>(target.spine - 1);
      jump.pageNumber = static_cast<uint16_t>(target.page - 1);
      APP_STATE.saveToFile();
      break;
    }
    case Kind::Percent: {
      auto& jump = APP_STATE.pendingPercentJump;
      jump.active = true;
      jump.bookPath = path;
      jump.percent = static_cast<uint8_t>(target.percent);
      break;
    }
  }
#endif
  // Opened as from a list, refresh included, so a test sees the open a reader sees.
  activityManager.openBook(std::move(path));
  return true;
}

// A keyword's position in `names`, or -1.
int indexOf(const std::string_view name, const char* const* names, const int count) {
  for (int i = 0; i < count; ++i) {
    if (name == names[i]) return i;
  }
  return -1;
}

#if SERIAL_TEST_API
// CMD:ACT:DICT:<word>. The dictionary screen's lookup without the screen: open the configured
// dictionary, build its index if it needs one, look the word up, and say what came of it.
void lookUpWord(const std::string_view wordView) {
  if (wordView.empty()) {
    reply("DICT_ERROR:no word");
    return;
  }
  const std::string text(wordView);  // not `word`: Arduino.h typedefs that
  const char* dictionaryName = SETTINGS.dictionaryName;
  const char* outcome = "no_dictionary";
  std::string definition;
  std::string headword;
  bool found = false;
  // A word that starts with Han, kana or Hangul takes the prefix search, as the word screen does.
  const bool cjk = CjkLookupRun::scriptOf(text.c_str(), text.size()) != CjkLookupRun::Script::Other;
  CjkLookupRun run;
  if (cjk) run.append(text.c_str(), text.size());
  DictPrefixMatch match;
  long searchMs = 0;
  long exactMs = -1;  // -1: no exact baseline ran
  // A Latin miss: "Did you mean", as the word screen offers it.
  DictSuggestions suggestions;
  long suggestMs = -1;  // -1: none were asked for
  if (dictionaryName[0] != '\0') {
    // The object carries scan buffers and an inflate window between lookups; on the heap for the
    // length of this command only, and makeUniqueNoThrow so a fragmented heap is an answer, not
    // an abort.
    auto dict = makeUniqueNoThrow<Dictionary>();
    if (!dict) {
      outcome = "low_memory";
    } else if (!dict->open(dictionaryName)) {
      outcome = "open_failed";
    } else if (dict->needsIndex() && !dict->buildIndex([](void*) { vTaskDelay(1); })) {
      outcome = "index_failed";
    } else {
      Dictionary::LookupResult result = Dictionary::LookupResult::NotFound;
      if (cjk) {
        // Run unabortable, so the time is the search's and not a keypress's.
        const unsigned long searchStart = millis();
        found = dict->resolvePrefixes(run.text(), match, &result);
        searchMs = static_cast<long>(millis() - searchStart);
        if (found) {
          // The old path for the same headword, after the search so any cache warmth favours it.
          DictEntries exactEntries;
          std::string exactHeadword;
          const unsigned long exactStart = millis();
          dict->resolve(match.hits[0].headword.c_str(), exactEntries, exactHeadword);
          exactMs = static_cast<long>(millis() - exactStart);
          found = dict->readPrefixDefinitions(match, definition, &result);
          headword = match.hits[0].headword;
        }
      } else {
        found = dict->lookup(text.c_str(), definition, headword, &result);
        if (!found && result == Dictionary::LookupResult::NotFound) {
          const unsigned long suggestStart = millis();
          dict->suggest(text.c_str(), suggestions);
          suggestMs = static_cast<long>(millis() - suggestStart);
        }
      }
      outcome = Dictionary::resultName(result);
    }
  }
  Dictionary::logLookup(dictionaryName, cjk ? run.text() : text.c_str(), outcome, found ? headword.c_str() : nullptr);
  std::string line = "DICT:result=";
  line += outcome;
  appendField(line, "dict", dictionaryName);
  appendField(line, "word", text);
  if (found) {
    appendField(line, "headword", headword);
    appendField(line, "bytes", static_cast<long>(definition.size()));
  }
  if (cjk) {
    long matched = 0;
    std::string hits;
    std::string entries;
    for (uint8_t i = 0; i < match.count; ++i) {
      if (i > 0) {
        hits += ',';
        entries += ',';
      }
      hits += match.hits[i].headword;
      entries += std::to_string(match.hits[i].entryCount);
    }
    if (match.count > 0) {
      const auto* cursor = reinterpret_cast<const unsigned char*>(run.text());
      const auto* const end = cursor + match.hits[0].runBytes;
      while (cursor < end && utf8NextCodepoint(&cursor) != 0) ++matched;
    }
    appendField(line, "run", run.text());
    appendField(line, "matched", matched);
    appendField(line, "hits", hits);
    appendField(line, "entries", entries);
    appendField(line, "probes", static_cast<long>(match.probes));
    appendField(line, "reads", static_cast<long>(match.reads));
    appendField(line, "ms", searchMs);
    if (exactMs >= 0) appendField(line, "exact_ms", exactMs);
  }
  if (suggestMs >= 0) {
    std::string list;
    for (uint8_t i = 0; i < suggestions.count; ++i) {
      if (i > 0) list += ',';
      list += suggestions.words[i];
    }
    appendField(line, "suggestions", list);
    appendField(line, "scanned", static_cast<long>(suggestions.scanned));
    appendField(line, "suggest_ms", suggestMs);
  }
  reply(line);
}
#endif  // SERIAL_TEST_API

}  // namespace

void cmdActivity(const std::string_view arg) {
  std::string_view target;
  std::string_view rest;
  splitHead(arg, target, rest);
  static constexpr const char* kTargets[] = {"HOME",    "READER",       "SETTINGS", "BOOKMARKS",    "FILES",
                                             "LIBRARY", "USB_TRANSFER", "DICT",     "FILE_TRANSFER"};
#if SERIAL_TEST_API
  constexpr int kTargetCount = 9;
#else
  // The original targets, and USB_TRANSFER for the web flasher (flasher/), which writes the web
  // bundle through it; the rest come with SERIAL_TEST_API.
  constexpr int kTargetCount = 7;
#endif
  switch (indexOf(target, kTargets, kTargetCount)) {
    case 0:
      activityManager.goHome();
      break;
    case 1:
      if (!openReader(rest)) return;
      break;
    case 2: {
      int tab = 0;
#if SERIAL_TEST_API
      // SettingsActivity's tabs, in its categoryNames order, or their numbers.
      static constexpr const char* kTabs[] = {"DISPLAY", "READER", "CONTROLS", "SYSTEM"};
      if (!rest.empty()) {
        tab = indexOf(rest, kTabs, 4);
        if (tab < 0 && (!SerialCommandGrammar::parseInt(rest, tab) || tab < 0 || tab > 3)) {
          reply("ACT_ERROR:unknown settings tab ", rest);
          return;
        }
      }
#endif
      activityManager.goToSettings(tab);
      break;
    }
    case 3:
      activityManager.goToGlobalBookmarks();
      break;
    case 4:
      activityManager.goToLibrary(LibraryTab::Books, std::string(rest));
      break;
    case 5: {
      // LibraryTab's order.
      static constexpr const char* kTabs[] = {"BOOKS", "RECENT", "NEW", "AUTHORS"};
      const int tab = rest.empty() ? 0 : indexOf(rest, kTabs, 4);
      if (tab < 0) {
        reply("ACT_ERROR:unknown library tab ", rest);
        return;
      }
      activityManager.goToLibrary(static_cast<LibraryTab>(tab));
      break;
    }
    case 6:
      // Leaving the transfer screen reboots (SerialTransferActivity::onExit), so replacing it with
      // a fresh one would land on Home: already there is already done.
      if (std::strcmp(activityManager.currentActivityName(), "SerialTransfer") == 0) {
        reply("ACT_OK");
        return;
      }
      activityManager.goToSerialTransfer();
      break;
#if SERIAL_TEST_API
    case 7:
      lookUpWord(rest);
      return;
    case 8:
      activityManager.goToFileTransfer();
      break;
#endif
    default:
      reply("ACT_ERROR:unknown activity ", target);
      return;
  }
  noteEffect(Effect::Screen);
  reply("ACT_OK");
}

#if SERIAL_TEST_API
// ---- GET / SET ------------------------------------------------------------------------------

namespace {

// "<key>=<value>[ label=<option label>]" for a GET or SET_OK reply.
void appendSetting(std::string& line, const SettingInfo& s) {
  line += s.key;
  line += '=';
  int number = 0;
  if (SettingsByKey::readNumber(s, number)) {
    char digits[12];
    snprintf(digits, sizeof(digits), "%d", number);
    line += digits;
    if (s.type == SettingType::ENUM && number >= 0 && number < SettingsByKey::optionCount(s)) {
      appendField(line, "label", SettingsByKey::optionLabel(s, static_cast<uint8_t>(number)));
    }
  } else if (s.type != SettingType::STRING) {
    line += "(none)";
  } else if (s.obfuscated) {
    line += "(hidden)";  // credentials never leave the device, as on the web settings page
  } else if (s.stringGetter) {
    SerialCommandGrammar::appendValue(line, s.callStringGetter());
  } else {
    SerialCommandGrammar::appendValue(
        line, s.stringMaxLen > 0 ? reinterpret_cast<const char*>(&SETTINGS) + s.stringOffset : "");
  }
}

// GET and GET:* both go through SettingsByKey::visitKeyed(), one walk with the web settings API.
void replyGetRow(const SettingInfo& s, void* /*ctx*/) {
  if (!SettingsByKey::optionsKnown(s)) {
    // The family the setting names is not among the listed ones: its index and label would be wrong.
    reply("GET_ERROR:font families not loaded on this screen ", s.key);
    return;
  }
  std::string line = "GET:";
  appendSetting(line, s);
  reply(line);
}

// The UI language is not a setting: I18n keeps it in a file of its own, and the web settings API has
// no row for it. GET and SET take it by this key all the same.
constexpr std::string_view LANGUAGE_KEY = "language";

// "language=<code> label=<name>", as a GET or SET_OK reply shows it.
void appendLanguage(std::string& line) {
  const Language language = I18N.getLanguage();
  line += LANGUAGE_KEY;
  line += '=';
  line += I18N.getLanguageCode(language);
  appendField(line, "label", I18N.getLanguageName(language));
}

}  // namespace

void cmdGet(const std::string_view key) {
  if (key == "*") {
    const int count = SettingsByKey::visitKeyed({}, &replyGetRow, nullptr);
    std::string line = "GET:";
    appendLanguage(line);
    reply(line);
    replyf("GET_END:%d", count + 1);
  } else if (key == LANGUAGE_KEY) {
    std::string line = "GET:";
    appendLanguage(line);
    reply(line);
  } else if (key.empty() || SettingsByKey::visitKeyed(key, &replyGetRow, nullptr) == 0) {
    reply("GET_ERROR:unknown key ", key);
  }
}

namespace {

struct SetRequest {
  std::string_view value;
  const char* error;     // the reply's head when the write did not happen
  bool errorNamesValue;  // the error is about the value, not the key
};

void writeSetRow(const SettingInfo& s, void* ctx) {
  auto& request = *static_cast<SetRequest*>(ctx);
  SettingsByKey::WriteResult result = SettingsByKey::WriteResult::NotWritable;
  if (!SettingsByKey::optionsKnown(s)) {
    // On the boot straight into USB Transfer the card's font families are not listed: a name would
    // be refused as a bad value, and an index would store whatever it means among the built-ins.
    request.error = "SET_ERROR:font families not loaded on this screen ";
    return;
  }
  if (s.type == SettingType::STRING) {
    result = SettingsByKey::writeString(s, std::string(request.value));
  } else {
    int number = 0;
    bool parsed = SerialCommandGrammar::parseInt(request.value, number);
    // An ENUM row also takes one of its option labels, as GET shows them.
    for (uint8_t i = 0; !parsed && s.type == SettingType::ENUM && i < SettingsByKey::optionCount(s); ++i) {
      if (request.value == SettingsByKey::optionLabel(s, i)) {
        number = i;
        parsed = true;
      }
    }
    if (!parsed) {
      request.error = "SET_ERROR:bad value ";
      request.errorNamesValue = true;
      return;
    }
    result = SettingsByKey::writeNumber(s, number);
  }
  switch (result) {
    case SettingsByKey::WriteResult::Applied:
      request.error = nullptr;
      return;
    case SettingsByKey::WriteResult::OutOfRange:
      request.error = "SET_ERROR:out of range ";
      request.errorNamesValue = true;
      return;
    case SettingsByKey::WriteResult::NotWritable:
      request.error = "SET_ERROR:not writable ";
      return;
  }
}

void replySetRow(const SettingInfo& s, void* /*ctx*/) {
  std::string line = "SET_OK:";
  appendSetting(line, s);
  reply(line);
}

// SET:language=<code|name|index>: the switch the language picker makes, then a redraw of the screen
// on display so it shows the new strings.
void setLanguage(const std::string_view value) {
  constexpr size_t count = static_cast<size_t>(Language::_COUNT);
  const char* codes[count];
  const char* names[count];
  for (size_t i = 0; i < count; ++i) {
    codes[i] = I18N.getLanguageCode(static_cast<Language>(i));
    names[i] = I18N.getLanguageName(static_cast<Language>(i));
  }
  size_t index = 0;
  if (!SerialCommandGrammar::parseLanguage(value, codes, names, count, index)) {
    reply("SET_ERROR:bad value ", value);
    return;
  }
  UiLanguage::apply(static_cast<Language>(index));
  activityManager.requestUpdate();
  std::string line = "SET_OK:";
  appendLanguage(line);
  reply(line);
}

}  // namespace

void cmdSet(const std::string_view arg) {
  std::string_view key;
  SetRequest request{{}, "SET_ERROR:unknown key ", false};
  if (!SerialCommandGrammar::splitKeyValue(arg, key, request.value)) {
    reply("SET_ERROR:expected <key>=<value>");
    return;
  }
  if (key == LANGUAGE_KEY) {
    setLanguage(request.value);
    return;
  }
  SettingsByKey::visitKeyed(key, &writeSetRow, &request);
  if (request.error) {
    reply(request.error, request.errorNamesValue ? request.value : key);
    return;
  }
  // As the web settings page does: settle the settings that depend on others, save, and read the
  // value back so the reply shows what was stored (a dependent setting may have moved it).
  if (!SettingsByKey::commit()) {
    reply("SET_ERROR:not saved ", key);
    return;
  }
  SettingsByKey::visitKeyed(key, &replySetRow, nullptr);
}

// ---- LOG ------------------------------------------------------------------------------------

void cmdLog(const std::string_view arg) {
  static constexpr const char* kLevelTags[] = {"ERR", "INF", "DBG", "TRC"};
  uint8_t level = 0;
  if (!arg.empty()) {
    if (!SerialCommandGrammar::parseLogLevel(arg, level)) {
      reply("LOG_ERROR:unknown level ", arg);
      return;
    }
    setLogWireLevel(level);
  }
  constexpr int kCompiled = LOG_LEVEL < 3 ? LOG_LEVEL : 3;
  replyf("LOG_OK:level=%s compiled=%s", kLevelTags[std::min<int>(logWireLevel(), 3)], kLevelTags[kCompiled]);
}

// ---- TOUCH / SWIPE --------------------------------------------------------------------------

namespace {

#if CP_TOUCH_UI
// `count` / 2 points in logical screen pixels as drawn now (one for a tap or a long touch, two for a swipe), mapped to
// the touch HAL's normalized panel coordinates and queued like a contact. False, with nothing queued, when a point is
// off the screen.
bool queueContact(const int* xy, const size_t count, const bool longPress) {
  float n[4];
  // The reader's frame, as the touch HAL maps it: a vertical page holds the turned frame as the live one while it
  // draws, and a contact sent then is still a point of the reader's.
  const GfxRenderer::Orientation held = testRenderer->getHeldOrientation();
  for (size_t i = 0; i < count; i += 2) {
    if (xy[i] < 0 || xy[i + 1] < 0 || xy[i] >= testRenderer->getScreenWidth(held) ||
        xy[i + 1] >= testRenderer->getScreenHeight(held)) {
      return false;
    }
    testRenderer->logicalToTap(xy[i], xy[i + 1], n[i], n[i + 1]);
  }
  if (count == 4) {
    gpio.injectSwipe(n[0], n[1], n[2], n[3]);
  } else if (longPress) {
    gpio.injectLongTouch(n[0], n[1]);
  } else {
    gpio.injectTouch(n[0], n[1]);
  }
  noteEffect(Effect::Input);
  return true;
}
#endif

// CMD:TOUCH:<x>,<y>[:LONG] (2 numbers) or CMD:SWIPE:<x1>,<y1>,<x2>,<y2> (4): logical screen pixels
// as drawn now. Builds for boards without a digitiser (CP_TOUCH_UI 0: X3, X4) only say so.
void injectContact(const std::string_view arg, const size_t count, const char* ok, const bool longPress = false) {
#if CP_TOUCH_UI
  if (!gpio.hasTouch() || !testRenderer) {
    reply("TOUCH_ERROR:no touch panel");
    return;
  }
  int xy[4];
  if (!SerialCommandGrammar::parseIntList(arg, xy, count) || !queueContact(xy, count, longPress)) {
    reply("TOUCH_ERROR:not on screen ", arg);
    return;
  }
  reply(ok);
#else
  (void)arg;
  (void)count;
  (void)ok;
  (void)longPress;
  reply("TOUCH_ERROR:no touch panel");
#endif
}

}  // namespace

void cmdTouch(const std::string_view arg) {
  // BTN's suffix grammar, with the point where the button's name goes.
  std::string_view point;
  SerialCommandGrammar::PressKind kind = SerialCommandGrammar::PressKind::Short;
  int holdMs = 0;
  if (!SerialCommandGrammar::parseButtonArg(arg, point, kind, holdMs, ButtonPressQueue::MAX_HOLD_MS) ||
      (kind != SerialCommandGrammar::PressKind::Short && kind != SerialCommandGrammar::PressKind::Long)) {
    reply("TOUCH_ERROR:not on screen ", arg);
    return;
  }
  injectContact(point, 2, "TOUCH_OK", kind == SerialCommandGrammar::PressKind::Long);
}
void cmdSwipe(const std::string_view arg) { injectContact(arg, 4, "SWIPE_OK"); }

// ---- KEY / TAP / LIGHT ----------------------------------------------------------------------

namespace {

// CrossPoint's bench commands, from crosspoint-reader#4678 (Justin Mitchell): CMD:KEY NEXT, CMD:TAP 0.5 0.5 and
// CMD:LIGHT 40, as eink-bench and agent-eyes send them. They answer as CrossPoint does, with a bare <NAME>_OK or
// <NAME>_ERR, because those tools look for exactly that line; the reason for an ERR goes to the log.
void replyBench(const char* name, const char* refusal = nullptr, const std::string_view arg = {}) {
  if (refusal) {
    LOG_INF("SER", "%s refused: %s %.*s", name, refusal, static_cast<int>(arg.size()), arg.data());
    replyf("%s_ERR", name);
    return;
  }
  replyf("%s_OK", name);
}

}  // namespace

// CMD:KEY CONFIRM|BACK|HOME|NEXT|PREV: one press of a mapped button, as a page turner's remote sends it (BleRadio's
// routeInput), so NEXT and PREV turn the page in the reader and move the selection in a list. HOME goes Home, as
// CMD:ACT:HOME does.
void cmdKey(const std::string_view arg) {
  using SerialCommandGrammar::BenchKey;
  BenchKey key = BenchKey::Confirm;
  if (!SerialCommandGrammar::parseBenchKey(arg, key)) {
    replyBench("KEY", "unknown key", arg);
    return;
  }
  // A held press plays out over its hold; a press now would reach the screen before it ends.
  if (!heldPresses.idle()) {
    replyBench("KEY", "busy");
    return;
  }
  using Button = MappedInputManager::Button;
  Button button = Button::Confirm;
  switch (key) {
    case BenchKey::Confirm:
      button = Button::Confirm;
      break;
    case BenchKey::Back:
      button = Button::Back;
      break;
    case BenchKey::Next:
      button = Button::PageForward;
      break;
    case BenchKey::Prev:
      button = Button::PageBack;
      break;
    case BenchKey::Home:
      activityManager.goHome();
      noteEffect(Effect::Screen);
      replyBench("KEY");
      return;
  }
  mappedInputManager.injectRawPress(mappedInputManager.rawIndex(button));
  noteEffect(Effect::Input);
  replyBench("KEY");
}

// CMD:TAP <fx> <fy> [<ms>]: a touch at fractions 0..1 of the screen as it is shown, from its top left. A finger held
// for the SDK's long-press time or longer is a long touch: InputManager::TOUCH_LONG_PRESS_MS, private to it.
constexpr int kTouchLongPressMs = 500;
void cmdTap(const std::string_view arg) {
  uint32_t fx = 0;
  uint32_t fy = 0;
  int holdMs = 0;
  if (!SerialCommandGrammar::parseBenchTap(arg, fx, fy, holdMs)) {
    replyBench("TAP", "not a point", arg);
    return;
  }
#if CP_TOUCH_UI
  if (!gpio.hasTouch() || !testRenderer) {
    replyBench("TAP", "no touch panel");
    return;
  }
  const GfxRenderer::Orientation held = testRenderer->getHeldOrientation();
  const int width = testRenderer->getScreenWidth(held);
  const int height = testRenderer->getScreenHeight(held);
  // 1 is the far edge, whose last pixel is one short of the width.
  const int xy[2] = {
      std::min(width - 1, static_cast<int>(uint64_t{fx} * width / SerialCommandGrammar::kBenchFractionOne)),
      std::min(height - 1, static_cast<int>(uint64_t{fy} * height / SerialCommandGrammar::kBenchFractionOne))};
  if (!queueContact(xy, 2, holdMs >= kTouchLongPressMs)) {
    replyBench("TAP", "not on screen", arg);
    return;
  }
  replyBench("TAP");
#else
  replyBench("TAP", "no touch panel");
#endif
}

// CMD:LIGHT <percent> [<warmth>]: the frontlight's level, 0 for off, and on a warm/cool light the warm share, 0 cool
// to 100 warm. Not saved, as on CrossPoint: the settings keep the reader's own level and warmth.
void cmdLight(const std::string_view arg) {
  int percent = 0;
  int warmth = -1;
  if (!SerialCommandGrammar::parseBenchLight(arg, percent, warmth)) {
    replyBench("LIGHT", "not a percentage", arg);
    return;
  }
  if (!Frontlight.present()) {
    replyBench("LIGHT", "no frontlight");
    return;
  }
  if (warmth >= 0) {
    if (!Frontlight.hasColorTemperature()) {
      replyBench("LIGHT", "no warm light");
      return;
    }
    Frontlight.setWarmth(static_cast<uint8_t>(warmth));
  }
  if (percent > 0) Frontlight.setBrightness(static_cast<uint8_t>(percent));
  Frontlight.setOn(percent > 0);
  replyBench("LIGHT");
}

// ---- Power ----------------------------------------------------------------------------------

// SLEEP: deep sleep, as a held power key. SLEEP:SCREEN[:T=<a>,<b>,<c>][:F=<a>,<b>,<c>,<d>][:BOOK=<path>]: only the
// sleep screen, painted as deep sleep paints it, with the device left awake on it, so a camera can look at it and the
// next one follows without a button press. T= sets the 4-level dither thresholds and F= the values fed back for the
// four levels (gray4tuning in BitmapHelpers.h), both kept until the next T=/F= or a restart. BOOK= (last, it takes the
// rest of the line) shows that book's cover where the mode shows the last book's, for this screen only and without
// opening the book.
void cmdSleep(const std::string_view arg) {
  if (arg.empty()) {
    reply("SLEEP_OK");
    powerRequest = PowerRequest::Sleep;
    return;
  }
  std::string_view head;
  std::string_view rest;
  splitHead(arg, head, rest);
  if (head != "SCREEN") return static_cast<void>(reply("SLEEP_ERROR:expected SCREEN, got ", head));
  sleepScreenBook.clear();
  while (!rest.empty()) {
    if (rest.substr(0, 5) == "BOOK=") {
      sleepScreenBook.assign(rest.substr(5));
      break;
    }
    std::string_view field;
    std::string_view after;
    splitHead(rest, field, after);
    rest = after;
    // T= takes 3 values, F= 4, each rising within 0..255.
    const bool isT = field.substr(0, 2) == "T=";
    const bool isF = field.substr(0, 2) == "F=";
    const int count = isT ? 3 : 4;
    int v[4];
    bool ok = (isT || isF) && SerialCommandGrammar::parseIntList(field.substr(2), v, count) && v[0] >= 0 &&
              v[count - 1] <= 255;
    for (int i = 1; ok && i < count; i++) ok = v[i - 1] <= v[i];
    if (!ok) {
      return static_cast<void>(
          reply("SLEEP_ERROR:expected T=<a>,<b>,<c> or F=<a>,<b>,<c>,<d> rising in 0..255, or BOOK=, got ", field));
    }
    uint8_t* target = isT ? gray4tuning::thresholds : gray4tuning::feedback;
    for (int i = 0; i < count; i++) target[i] = static_cast<uint8_t>(v[i]);
  }
  const uint8_t* t = gray4tuning::thresholds;
  const uint8_t* f = gray4tuning::feedback;
  replyf("SLEEP_OK:screen T=%u,%u,%u F=%u,%u,%u,%u", t[0], t[1], t[2], f[0], f[1], f[2], f[3]);
  powerRequest = PowerRequest::SleepScreen;
}

void cmdReboot(std::string_view /*arg*/) {
  reply("REBOOT_OK");
  powerRequest = PowerRequest::Reboot;
}

PowerRequest takePowerRequest() {
  const PowerRequest request = powerRequest;
  powerRequest = PowerRequest::None;
  return request;
}

std::string takeSleepScreenBook() { return std::exchange(sleepScreenBook, std::string()); }
#endif  // SERIAL_TEST_API

// ---- BOOTLOG --------------------------------------------------------------------------------

// On-demand replay of this session's boot summary, for when the monitor was attached too late to
// catch it and the automatic repeats are used up. The summary is log lines; the reply after them
// tells a script it is complete.
void cmdBootLog(std::string_view /*arg*/) {
  BootDiag::logSummary();
  reply("BOOTLOG_OK");
}

// ---- WEB ------------------------------------------------------------------------------------
// The web interface's bundle (network/WebAssets.h). CMD:WEB says which bundle this build expects
// and whether it is installed; CMD:WEB:INSTALL installs web-<hash>.bin from the card's top folder,
// as the setup page's "card" source does, with the same hash check. Together with a file written
// on the USB Transfer screen ('W') that installs the pages without Wi-Fi: the web flasher
// (flasher/) does so after a flash, which is why both are in every build.
void cmdWeb(const std::string_view arg) {
  if (arg.empty()) {
    WebAssets::forget();  // the card may have changed since the state was read (USB Transfer, a reader)
    std::string line = "WEB:state=";
    line.reserve(96);
    line += WebAssets::stateName(WebAssets::state());
    appendField(line, "asset", WebAssets::assetName());
    appendField(line, "release", WebAssets::releaseTag());
    appendField(line, "onCard", WebAssets::bundleOnCard() ? 1L : 0L);
    reply(line);
    return;
  }
  if (arg != "INSTALL") {
    reply("WEB_ERROR:unknown argument ", arg);
    return;
  }
  const WebAssets::InstallError err = WebAssets::installFromCard();
  if (err == WebAssets::InstallError::None) {
    reply("WEB_OK");
  } else {
    reply("WEB_ERROR:", WebAssets::errorText(err));
  }
}

}  // namespace SerialTestApi
