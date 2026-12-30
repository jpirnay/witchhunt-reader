// The serial test commands that measure the device or put it in a state no reader would: LSLEEP, HEAP, TTF, LAB, IMU,
// BLE, CPU, LEND, CARDFAULT. SerialTestApi.cpp dispatches to them.

#include "SerialTestApiInternal.h"

#if SERIAL_TEST_API
#include <ArabicScripts.h>
#include <Arduino.h>
#include <CardReadFault.h>
#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <GlyphKey.h>
#include <GlyphRun.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalTiltSensor.h>
#include <IndicScripts.h>
#include <Logging.h>
#include <Memory.h>
#include <OtShaper.h>
#include <ShapingFace.h>
#include <Utf8.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <ttf/TtfFont.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "BleRadio.h"
#include "CrossPointSettings.h"
#include "SdCardFontGlobals.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "util/AsciiParse.h"
#include "util/DecimalFormat.h"
#include "util/SerialCommandGrammar.h"

extern GfxRenderer renderer;  // main.cpp: CMD:LAB draws into its frame buffer

namespace SerialTestApi {

using SerialCommandGrammar::appendField;

// ---- LSLEEP ---------------------------------------------------------------------------------

// CMD:LSLEEP:<seconds>[:<slice ms>[:PLUG]]: the idle loop may light-sleep although a USB host is attached, for that
// long. The device answers the host in no slice, the first of them a second after the command, and plugs itself in anew
// after the last; then CMD:LSLEEP reads what happened in that time, until a restart. <slice ms> replaces the board's
// own slice (0 keeps it). PLUG leaves the device asleep when it plugs itself in: a cable put into a sleeping reader,
// whose host has to be noticed. Without a host after kPlugWaitMs it plugs in once more, awake.
namespace lightsleeptest {
namespace {
constexpr int kMaxSeconds = 1800;
constexpr int kMaxSliceMs = 60000;
constexpr uint32_t kUnpluggedMs = 3000;  // long enough for the last of the old link to be forgotten
constexpr uint32_t kPlugWaitMs = 20000;
constexpr uint32_t kReturnAwakeMs = 5000;  // a host enumerates the device well within this
enum class Phase : uint8_t { None, Sleeping, Unplugged, Plugged, Returning, Done };
Phase phase = Phase::None;
bool plugAsleep = false;
uint32_t startedMs = 0;
uint32_t lengthMs = 0;
uint32_t pluggedMs = 0;
long hostAfterMs = -1;  // from the plug to the host's link; -1: none came while the device slept
uint32_t slicesAtPlug = 0;
uint32_t slicesToHost = 0;  // slept between the two
uint32_t taps = 0;          // what the touch panel reported as taps in the window
HalPowerManager::LightSleepStats before;
HalPowerManager::LightSleepStats after;

void plugIn() {
  HalGPIO::attachToUsbHost();
  pluggedMs = millis();
}

// A host whose requests went unanswered may have given the port up, and looks at it again only after a disconnect.
void plugInAwake() {
  HalGPIO::detachFromUsbHost();
  delay(50);
  plugIn();
  phase = Phase::Returning;
}
}  // namespace

void service() {
  switch (phase) {
    case Phase::Sleeping: {
      float nx = 0.0f;
      float ny = 0.0f;
      if (gpio.wasTouchTap(nx, ny)) ++taps;
      if (powerManager.ignoringUsbForLightSleep()) return;
      after = powerManager.lightSleepStats();
      lengthMs = millis() - startedMs;
      powerManager.setLightSleepSlice(0);
      if (!plugAsleep) return plugInAwake();
      HalGPIO::detachFromUsbHost();
      powerManager.ignoreUsbForLightSleep(kUnpluggedMs);
      phase = Phase::Unplugged;
      return;
    }
    case Phase::Unplugged:
      if (powerManager.ignoringUsbForLightSleep()) return;
      plugIn();
      slicesAtPlug = powerManager.lightSleepStats().slept;
      phase = Phase::Plugged;
      return;
    case Phase::Plugged:
      if (gpio.isUsbConnectedCached()) {
        hostAfterMs = static_cast<long>(millis() - pluggedMs);
        slicesToHost = powerManager.lightSleepStats().slept - slicesAtPlug;
        phase = Phase::Done;
      } else if (millis() - pluggedMs >= kPlugWaitMs) {
        plugInAwake();
      }
      return;
    case Phase::Returning:
      if (millis() - pluggedMs >= kReturnAwakeMs) phase = Phase::Done;
      return;
    case Phase::None:
    case Phase::Done:
      return;
  }
}

// commandPending(): the loop stays awake until the host has seen the device again.
bool keepsAwake() { return phase == Phase::Returning; }
}  // namespace lightsleeptest

void cmdLightSleep(std::string_view arg) {
  using namespace lightsleeptest;
  if (!arg.empty()) {
    const bool plug = arg.size() > 5 && arg.substr(arg.size() - 5) == ":PLUG";
    if (plug) arg.remove_suffix(5);
    const size_t colon = arg.find(':');
    int seconds = 0;
    int sliceMs = 0;
    const bool parsed =
        SerialCommandGrammar::parseInt(arg.substr(0, colon), seconds) &&
        (colon == std::string_view::npos || SerialCommandGrammar::parseInt(arg.substr(colon + 1), sliceMs));
    if (!parsed || seconds < 1 || seconds > kMaxSeconds || sliceMs < 0 || sliceMs > kMaxSliceMs) {
      reply("LSLEEP_ERROR:<seconds 1..1800>[:<slice ms>[:PLUG]], or nothing");
      return;
    }
    before = powerManager.lightSleepStats();
    startedMs = millis();
    phase = Phase::Sleeping;
    plugAsleep = plug;
    hostAfterMs = -1;
    slicesToHost = 0;
    taps = 0;
    replyf("LSLEEP:started seconds=%d slice_ms=%d", seconds, sliceMs);
    powerManager.setLightSleepSlice(static_cast<uint32_t>(sliceMs));
    powerManager.ignoreUsbForLightSleep(static_cast<uint32_t>(seconds) * 1000UL);
    return;
  }
  if (phase == Phase::None || phase == Phase::Sleeping) {
    reply(phase == Phase::None ? "LSLEEP:none" : "LSLEEP:running");
    return;
  }
  using Stats = HalPowerManager::LightSleepStats;
  const auto delta = [](const uint32_t Stats::* field) {
    return static_cast<unsigned long>(after.*field - before.*field);
  };
  char line[460];
  snprintf(line, sizeof(line),
           "LSLEEP:window_ms=%lu slept_ms=%lu awake_ms=%lu attempts=%lu slept=%lu timer=%lu gpio=%lu rej_lock=%lu "
           "rej_wifi=%lu rej_usb=%lu rej_front=%lu rej_touch=%lu rej_debounce=%lu rej_radio=%lu rej_idf=%lu "
           "rej_refresh=%lu rej_bus=%lu light=%d taps=%lu host_after_ms=%ld slices_to_host=%lu",
           static_cast<unsigned long>(lengthMs), delta(&Stats::sleptMs), delta(&Stats::awakeMs),
           delta(&Stats::attempts), delta(&Stats::slept), delta(&Stats::wakeTimer), delta(&Stats::wakeGpio),
           delta(&Stats::rejLock), delta(&Stats::rejWifi), delta(&Stats::rejUsb), delta(&Stats::rejFrontlight),
           delta(&Stats::rejTouch), delta(&Stats::rejDebounce), delta(&Stats::rejRadio), delta(&Stats::rejIdf),
           delta(&Stats::rejRefresh), delta(&Stats::rejBus), Frontlight.isOn() ? Frontlight.brightness() : 0,
           static_cast<unsigned long>(taps), hostAfterMs, static_cast<unsigned long>(slicesToHost));
  reply(line);
}

// ---- HEAP -----------------------------------------------------------------------------------

namespace {

// Test ballast: blocks held on the heap until CMD:HEAP:FREE, to put the device where a short or broken-up heap takes
// it (the reader's memory ladder, ImageMemoryLadder) on demand.
constexpr int kBallastBlocks = 16;
void* ballast[kBallastBlocks] = {};
size_t ballastBytes = 0;
// CMD:HEAP:REFUSE: set on the loop task, used up on whichever task climbs the ladder.
std::atomic<uint8_t> decodeRefusals{0};
std::atomic<uint8_t> reloadRefusals{0};
// CMD:HEAP:SCREENS: refused, and let through before that.
std::atomic<uint8_t> screenRefusals{0};
std::atomic<uint8_t> screensBefore{0};

bool takeRefusal(std::atomic<uint8_t>& refusals) {
  uint8_t left = refusals.load();
  while (left > 0 && !refusals.compare_exchange_weak(left, static_cast<uint8_t>(left - 1))) {
  }
  return left > 0;
}

void replyHeap(const char* head) {
  replyf("%s:free=%lu largest=%lu held=%lu", head, static_cast<unsigned long>(esp_get_free_heap_size()),
         static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
         static_cast<unsigned long>(ballastBytes));
}

}  // namespace

// CMD:HEAP (what is free), CMD:HEAP:HOLD=<bytes>[,<blocks>] (hold that much more, in equal blocks), CMD:HEAP:FREE,
// CMD:HEAP:REFUSE=<decodes>[,<reloads>], CMD:HEAP:SCREENS=<n>[,<after>].
void cmdHeap(const std::string_view arg) {
  int decodes = 0;
  int reloads = 0;
  if (SerialCommandGrammar::parseHeapRefuse(arg, decodes, reloads)) {
    decodeRefusals = static_cast<uint8_t>(decodes);
    reloadRefusals = static_cast<uint8_t>(reloads);
    replyf("HEAP_OK:refuse decodes=%d reloads=%d", decodes, reloads);
    return;
  }
  int screens = 0;
  int after = 0;
  if (SerialCommandGrammar::parseHeapScreens(arg, screens, after)) {
    screenRefusals = static_cast<uint8_t>(screens);
    screensBefore = static_cast<uint8_t>(after);
    replyf("HEAP_OK:refuse screens=%d after=%d", screens, after);
    return;
  }
  if (arg == "FREE") {
    for (void*& block : ballast) {
      free(block);
      block = nullptr;
    }
    ballastBytes = 0;
  } else if (!arg.empty()) {
    int bytes = 0;
    int blocks = 0;
    if (!SerialCommandGrammar::parseHeapHold(arg, bytes, blocks, kBallastBlocks)) {
      reply("HEAP_ERROR:expected HOLD=<bytes>[,<blocks>], REFUSE=<decodes>[,<reloads>], SCREENS=<n>[,<after>] or FREE");
      return;
    }
    const size_t each = static_cast<size_t>(bytes / blocks);
    for (void*& block : ballast) {
      if (blocks == 0) break;
      if (block) continue;
      if (!(block = malloc(each))) break;
      ballastBytes += each;
      --blocks;
    }
    if (blocks > 0) {
      replyHeap("HEAP_ERROR:not all held");
      return;
    }
  }
  replyHeap("HEAP_OK");
}

bool takeDecodeRefusal() { return takeRefusal(decodeRefusals); }

bool takeReloadRefusal() { return takeRefusal(reloadRefusals); }

bool takeScreenRefusal() { return !takeRefusal(screensBefore) && takeRefusal(screenRefusals); }

// ---- TTF ------------------------------------------------------------------------------------

namespace {

// CMD:TTF's fields for a loaded set. Under RenderLock.
void appendStats(std::string& line, const TtfFontSet& set) {
  const TtfFontSet::Stats s = set.stats();
  std::string names;
  for (uint8_t f = 0; f < sdFontSystem.ttfFamilyCount(); ++f) {
    if (f > 0) names += ',';
    names += sdFontSystem.ttfFamilyName(f);
  }
  line += "families=" + std::to_string(s.families);
  appendField(line, "names", names);
  appendField(line, "sd", s.readsCard ? 1L : 0L);
  appendField(line, "log_used", static_cast<long>(s.logUsed));
  appendField(line, "log_size", static_cast<long>(s.logSize));
  appendField(line, "slots", static_cast<long>(s.usedSlots));
  appendField(line, "ring", s.ringMode ? 1L : 0L);
  appendField(line, "pending", s.wipePending ? 1L : 0L);
  appendField(line, "renders", static_cast<long>(s.renders));
  appendField(line, "hits", static_cast<long>(s.hits));
  appendField(line, "segments", static_cast<long>(s.segments));
  appendField(line, "free", static_cast<long>(s.freeSegments));
  appendField(line, "live_slots", static_cast<long>(s.liveSlots));
  appendField(line, "draws", static_cast<long>(s.drawsCounted));
}

// What CMD:TTF:SHAPE measured for one word.
struct ShapeReport {
  const char* error = nullptr;
  const char* script = "";
  uint32_t cpac = 0;
  uint32_t initUs = 0;
  long repointUs = -1;
  uint32_t planUs = 0;
  uint32_t planBytes = 0;
  uint32_t shapeUs = 0;
  unsigned glyphs = 0;
  int width = 0;
  unsigned stored = 0;
};

constexpr unsigned kShapeRunCodepoints = 48;  // the run: the word from its first Indic or Arabic letter
constexpr unsigned kShapeSlots = 112;         // the shaper's buffer: room to grow past the run

// Rounds a 26.6 value to whole pixels, halves away from zero.
int roundPixels(const int32_t v) { return v >= 0 ? (v + 32) / 64 : -((-v + 32) / 64); }

// Shapes the first Indic or Arabic run of `text` with the body family's regular style at the body size, as a section
// build would, and times each step. Every block it makes is freed on return, the plan before the caller lets go of the
// shaping faces. Under RenderLock.
void shapeWord(TtfFontSet& set, TtfFont& font, const std::string_view language, const std::string_view text,
               ShapeReport& r) {
  const auto utf8 = makeUniqueNoThrow<char[]>(text.size() + 1);         // <= 193 B: the text, NUL-ended
  const auto cps = makeUniqueNoThrow<uint32_t[]>(kShapeRunCodepoints);  // 192 B: the run's code points
  const auto glyphs = makeUniqueNoThrow<uint16_t[]>(kShapeSlots);       // 224 B: the run's glyph IDs
  const auto records = makeUniqueNoThrow<uint8_t[]>(6 * kShapeSlots);   // 672 B: six bytes a record, at most
  auto plan = makeUniqueNoThrow<ot::Plan>();                            // ~1-4 KB: its lookups and their digests
  auto buffer = makeUniqueNoThrow<ot::Buffer>();                        // 1,272 B: the shaper's state
  const auto storage = makeUniqueNoThrow<uint8_t[]>(ot::Buffer::bytesFor(kShapeSlots));  // 6,947 B: its arrays
  if (!utf8 || !cps || !glyphs || !records || !plan || !buffer || !storage) {
    r.error = "no memory";
    return;
  }
  memcpy(utf8.get(), text.data(), text.size());

  unsigned count = 0;
  const indic::ScriptInfo* script = nullptr;
  bool inArabic = false;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8.get());
       *p && count < kShapeRunCodepoints;) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (!script && !inArabic) {
      script = indic::scriptOf(cp);
      inArabic = !script && arabic::isRunMember(cp) && !arabic::isMark(cp);  // a run starts at a base
    }
    if (inArabic && !arabic::isRunMember(cp) && cp != arabic::ZWNJ && cp != arabic::ZWJ) break;  // the run ends here
    if (script || inArabic) cps[count++] = cp;
  }
  if (!script && !inArabic) {
    r.error = "no Indic or Arabic letter";
    return;
  }
  r.script = inArabic ? "Arabic" : script->name;

  ShapingFace* const face = font.shapingFace(0);
  const EpdFont* const regular = font.font(0);
  if (!face || !regular) {
    r.error = "no shaping face";
    return;
  }
  uint32_t start = micros();
  const ot::Face* otFace = face->current();
  r.initUs = micros() - start;
  if (!otFace) {
    r.error = "no shaping face";
    return;
  }

  r.cpac = face->cpacBytes();

  // Mapping another flash-mode style's block unmaps this one's: the next current() re-points the face. The move is
  // forced untimed, then timed; -1 when no other style moved it.
  if (!set.readsCard()) {
    for (uint8_t style = 1; style < 4; ++style) {
      ShapingFace* const other = font.shapingFace(style);
      if (!other || other == face || !other->current()) continue;
      start = micros();
      face->current();
      const uint32_t elapsed = micros() - start;
      if (face->repointed()) r.repointUs = static_cast<long>(elapsed);
      break;
    }
  }

  char tag[16] = {};  // the language, at most 15 characters
  memcpy(tag, language.data(), language.size());
  otFace = face->current();
  start = micros();
  const bool planned =
      otFace && plan->build(*otFace, inArabic ? ot::Script::Arabic : static_cast<ot::Script>(indic::indexOf(*script)),
                            ot::languageTagsFor(tag));
  r.planUs = micros() - start;
  if (!planned) {
    r.error = "plan failed";
    return;
  }
  r.planBytes = static_cast<uint32_t>(plan->memoryBytes());

  buffer->setStorage(storage.get(), ot::Buffer::bytesFor(kShapeSlots));
  const uint32_t ppem = font.bodyPpem();
  ot::Scale scale;
  scale.set(static_cast<int32_t>(ppem), (ppem + 32) >> 6, otFace->upem());
  otFace = face->current();
  start = micros();
  const bool shaped = otFace && ot::shape(*otFace, scale, *plan, cps.get(), count, *buffer);
  r.shapeUs = micros() - start;
  if (!shaped) {
    r.error = "shape failed";
    return;
  }

  // The run as a section stores it, and the glyphs it needs, each once.
  size_t bytes = 0;
  unsigned distinct = 0;
  for (unsigned i = 0; i < buffer->len(); ++i) {
    const ot::GlyphInfo& info = buffer->info[i];
    const ot::GlyphPosition& pos = buffer->pos[i];
    GlyphRecord record;
    record.glyph = static_cast<uint16_t>(info.codepoint);
    record.advance = static_cast<int16_t>(std::clamp<int32_t>((pos.xAdvance + 2) >> 2, -16384, 16383));
    record.dx = static_cast<int8_t>(std::clamp<int32_t>(roundPixels(pos.xOffset), -128, 127));
    record.dy = static_cast<int8_t>(std::clamp<int32_t>(-roundPixels(pos.yOffset), -128, 127));
    size_t written = 0;
    if (info.codepoint > 0xFFFF ||
        !glyph_run::encode(record, records.get() + bytes, 6 * kShapeSlots - bytes, &written)) {
      r.error = "shape failed";
      return;
    }
    bytes += written;
    if (std::find(glyphs.get(), glyphs.get() + distinct, record.glyph) == glyphs.get() + distinct) {
      glyphs[distinct++] = record.glyph;
    }
  }
  r.glyphs = buffer->len();
  r.width = glyphRunAdvance(GlyphRun{records.get(), static_cast<uint16_t>(buffer->len()), static_cast<uint16_t>(bytes)},
                            false);

  // The store holds a glyph when asking for it is a hit: the lookups after the prefetch count their hits.
  const EpdFontFamily family(regular);
  family.prefetchGlyphs(glyphs.get(), distinct, EpdFontFamily::REGULAR);
  const uint32_t hitsBefore = font.storeHits();
  for (unsigned i = 0; i < distinct; ++i) {
    family.findGlyphKey(glyph_key::of(glyphs[i]), EpdFontFamily::REGULAR);
  }
  // The lookups above count their hits in the same store, so the two reads differ.
  // cppcheck-suppress duplicateExpression
  r.stored = font.storeHits() - hitsBefore;
}

// CMD:TTF:SHAPE:<bcp47>:<text>: one word shaped on the device, to time the steps a section build repeats.
void cmdTtfShape(const std::string_view arg) {
  std::string_view language;
  std::string_view text;
  if (!SerialCommandGrammar::parseTtfShape(arg, language, text)) {
    reply("TTF_ERROR:expected SHAPE:<language>:<text of 1-192 bytes>");
    return;
  }
  ShapeReport report;
  {
    RenderLock lock;  // the glyph store and the shaping faces are the render task's; the reply goes out after
    TtfFontSet* set = sdFontSystem.ttfSet();
    TtfFont* font = set ? set->font(0) : nullptr;
    if (!font) {
      report.error = "no TrueType family loaded";
    } else {
      shapeWord(*set, *font, language, text, report);
      set->releaseShapingFaces();  // after the plan, which read the face's tables
    }
  }
  if (report.error) {
    reply("TTF_ERROR:", report.error);
    return;
  }
  std::string line = std::string("TTF_SHAPE:script=") + report.script;
  appendField(line, "cpac", static_cast<long>(report.cpac));
  appendField(line, "init_us", static_cast<long>(report.initUs));
  appendField(line, "repoint_us", report.repointUs);
  appendField(line, "plan_us", static_cast<long>(report.planUs));
  appendField(line, "plan_bytes", static_cast<long>(report.planBytes));
  appendField(line, "shape_us", static_cast<long>(report.shapeUs));
  appendField(line, "glyphs", static_cast<long>(report.glyphs));
  appendField(line, "width", static_cast<long>(report.width));
  appendField(line, "stored", static_cast<long>(report.stored));
  reply(line);
}

}  // namespace

// CMD:TTF: what the loaded TrueType set and its glyph store hold. CMD:TTF:FULL: the store acts as if it had just filled
// up (TtfFontSet::markFull): the next safe point reclaims the oldest segment, so that can be watched at any size.
// CMD:TTF:SHAPE: see cmdTtfShape.
void cmdTtf(const std::string_view arg) {
  if (arg.substr(0, 6) == "SHAPE:") {
    cmdTtfShape(arg);
    return;
  }
  if (!arg.empty() && arg != "FULL") {
    reply("TTF_ERROR:expected FULL or SHAPE:<language>:<text>, got ", arg);
    return;
  }
  const TtfFontSet::StoreEvents events = TtfFontSet::storeEvents();
  std::string line = "TTF:";
  {
    RenderLock lock;  // the set is the render task's too; the reply goes out once it is released
    TtfFontSet* set = sdFontSystem.ttfSet();
    if (arg == "FULL") {
      line = set && set->markFull() ? "TTF_OK:full" : "TTF_ERROR:no TrueType family loaded";
    } else if (!set) {
      line += "none";
    } else {
      appendStats(line, *set);
    }
  }
  if (arg != "FULL") {
    appendField(line, "fills", static_cast<long>(events.fills));
    appendField(line, "wipes", static_cast<long>(events.wipes));
    appendField(line, "last_wipe_ms", static_cast<long>(events.lastWipeMs));
    appendField(line, "rooms", static_cast<long>(events.rooms));
    appendField(line, "rebuilds", static_cast<long>(events.rebuilds));
    appendField(line, "dropped", static_cast<long>(events.dropped));
    appendField(line, "last_room_ms", static_cast<long>(events.lastRoomMs));
    appendField(line, "last_install_ms", static_cast<long>(events.lastInstallMs));
  }
  reply(line);
}

// ---- LAB ------------------------------------------------------------------------------------

namespace {

// CMD:LAB, development builds only: frames for the camera lab's X4 tests (tools/camera-lab/x4lab.py).
//   LAB:LUT:<hex>   the external LUT that LAB:DRAW:LUT sends, in the panel driver's own layout
//   LAB:DRAW:<FULL|LUT>:<bg>:<x>,<y>,<w>,<h>,<c>;...   both planes from rectangles in panel RAM
//                   coordinates, each code c (and the background bg) being RED * 2 + BW. FULL draws the BW
//                   bit and runs a normal full refresh; LUT sends both planes with the LUT. LAB_OK:<ms>.
//   LAB:CANVAS:<gray>  the whole 8-bit canvas at one gray (0..255), drawn as an 8-bit picture: on a panel with
//                   16 levels, a gray that lands on a level shows that level alone. LAB_OK:<ms>, LAB_ERROR without one
//                   or when the panel refuses the push.
//   LAB:REG:<hex>   register writes sent with every LUT frame until the next LAB:REG (empty clears): records of
//                   command, length and that many bytes (frame rate, source voltages, VCOM). LAB_OK:reg <bytes>,
//                   or LAB_ERROR where the panel driver takes none (PanelDriver::setLabRegisters()).
//   LAB:G16:<b1>,<b2>,<b3>:<w1>,<w2>,<w3>:<erase>:<paths>  a 16-level panel's doses (frames toward black, toward
//                   white, the fast-turn erase) and level paths, kept until the next LAB:G16 or a restart: <paths> is
//                   16 groups of three digits, black dose 0..3, white dose 0..3, deep 0/1, level 0 first; one group
//                   alone gives every level that path, so LAB:CANVAS then shows it on the whole screen. LAB_OK:g16.
namespace lab {
// Up to one SSD2677 table (535 bytes), the largest any driver here takes. Allocated by the first LAB:LUT, so a
// session that never runs the lab keeps the RAM.
constexpr size_t kLutCapacity = 540;
std::unique_ptr<uint8_t[]> lut;
size_t lutLength = 0;

// The next number up to `separator` (or the end), consumed from `text`.
bool takeNumber(std::string_view& text, const char separator, long& out) {
  const size_t end = std::min(text.find(separator), text.size());
  if (end == 0) return false;
  long value = 0;
  for (size_t i = 0; i < end; ++i) {
    if (text[i] < '0' || text[i] > '9') return false;
    value = value * 10 + (text[i] - '0');
  }
  out = value;
  text.remove_prefix(std::min(end + 1, text.size()));
  return true;
}

void fill(uint8_t* bw, uint8_t* red, const uint16_t width, const uint16_t height, const uint16_t widthBytes,
          const long x0, const long y0, const long w, const long h, const long code) {
  const long x1 = std::min<long>(x0 + w, width), y1 = std::min<long>(y0 + h, height);
  for (long y = std::max<long>(y0, 0); y < y1; ++y) {
    uint8_t* bwRow = bw + y * widthBytes;
    uint8_t* redRow = red ? red + y * widthBytes : nullptr;
    for (long x = std::max<long>(x0, 0); x < x1; ++x) {
      const uint8_t mask = 0x80 >> (x & 7);
      bwRow[x >> 3] = (code & 1) ? (bwRow[x >> 3] | mask) : (bwRow[x >> 3] & ~mask);
      if (redRow) redRow[x >> 3] = (code & 2) ? (redRow[x >> 3] | mask) : (redRow[x >> 3] & ~mask);
    }
  }
}
}  // namespace lab

}  // namespace

void cmdLab(std::string_view arg) {
  if (arg.substr(0, 4) == "LUT:") {
    const std::string_view hex = arg.substr(4);
    if (hex.empty() || hex.size() % 2 != 0 || hex.size() / 2 > lab::kLutCapacity)
      return static_cast<void>(reply("LAB_ERROR:bad lut"));
    if (!lab::lut) lab::lut = makeUniqueNoThrow<uint8_t[]>(lab::kLutCapacity);
    if (!lab::lut) return static_cast<void>(reply("LAB_ERROR:no memory for the lut"));
    if (!ascii_parse::hexBytes(hex.data(), lab::lut.get(), hex.size() / 2))
      return static_cast<void>(reply("LAB_ERROR:bad lut"));
    lab::lutLength = hex.size() / 2;
    return static_cast<void>(replyf("LAB_OK:lut %u", static_cast<unsigned>(lab::lutLength)));
  }
  if (arg.substr(0, 4) == "REG:") {
    const std::string_view hex = arg.substr(4);
    uint8_t records[64];
    if (hex.size() % 2 != 0 || hex.size() / 2 > sizeof(records)) return static_cast<void>(reply("LAB_ERROR:bad reg"));
    if (!ascii_parse::hexBytes(hex.data(), records, hex.size() / 2))
      return static_cast<void>(reply("LAB_ERROR:bad reg"));
    if (!display.setLabRegisters(hex.empty() ? nullptr : records, hex.size() / 2))
      return static_cast<void>(reply("LAB_ERROR:registers not taken"));
    return static_cast<void>(replyf("LAB_OK:reg %u", static_cast<unsigned>(hex.size() / 2)));
  }
  if (arg.substr(0, 7) == "CANVAS:") {
    // One gray over the whole 8-bit canvas, drawn as the panel draws 8-bit pictures (16 levels where it has them). A
    // gray that lands exactly on a level leaves no dither error, so the screen is that level alone: a uniform
    // scene, which is what measuring a level on the stand needs (a level among others catches their lens glare).
    arg.remove_prefix(7);
    long gray = 0;
    if (!lab::takeNumber(arg, ':', gray) || gray < 0 || gray > 255)
      return static_cast<void>(reply("LAB_ERROR:bad gray"));
    RenderLock lock;
    uint16_t stride = 0;
    uint8_t* canvas = display.borrowGray8Canvas(&stride);
    if (!canvas) return static_cast<void>(reply("LAB_ERROR:no canvas on this panel"));
    memset(canvas, static_cast<int>(gray), static_cast<size_t>(stride) * display.getDisplayHeight());
    const unsigned long start = millis();
    if (!display.displayGray8Canvas(HalDisplay::HALF_REFRESH, false))
      return static_cast<void>(reply("LAB_ERROR:the panel refused the canvas"));
    return static_cast<void>(replyf("LAB_OK:%lu", millis() - start));
  }
  if (arg.substr(0, 4) == "G16:") {
    arg.remove_prefix(4);
    uint8_t doses[6];
    long erase = 0;
    for (int i = 0; i < 6; ++i) {
      long frames = 0;
      if (!lab::takeNumber(arg, i == 2 || i == 5 ? ':' : ',', frames) || frames < 1 || frames > 63)
        return static_cast<void>(reply("LAB_ERROR:bad dose"));
      doses[i] = static_cast<uint8_t>(frames);
    }
    if (!lab::takeNumber(arg, ':', erase) || erase > 63) return static_cast<void>(reply("LAB_ERROR:bad erase"));
    if (arg.size() != 3 && arg.size() != 48) return static_cast<void>(reply("LAB_ERROR:paths: 1 or 16 groups of 3"));
    uint8_t paths[16][3];
    for (size_t i = 0; i < 48; ++i) {
      const char c = arg[i % arg.size()];
      if (c < '0' || c > '3') return static_cast<void>(reply("LAB_ERROR:bad path"));
      paths[i / 3][i % 3] = static_cast<uint8_t>(c - '0');
    }
    RenderLock lock;  // a 16-level image on the glass is given back with refreshes
    if (!display.setGray16Calibration(doses, doses + 3, static_cast<uint8_t>(erase), paths))
      return static_cast<void>(reply("LAB_ERROR:refused (no 16 levels, or a path nets out of range)"));
    return static_cast<void>(reply("LAB_OK:g16"));
  }
  if (arg.substr(0, 5) != "DRAW:") return static_cast<void>(reply("LAB_ERROR:LUT, REG, CANVAS, G16 or DRAW"));
  arg.remove_prefix(5);
  const bool full = arg.substr(0, 5) == "FULL:";
  if (!full && arg.substr(0, 4) != "LUT:") return static_cast<void>(reply("LAB_ERROR:FULL or LUT"));
  arg.remove_prefix(full ? 5 : 4);
  if (!full && lab::lutLength == 0) return static_cast<void>(reply("LAB_ERROR:no lut"));
  long background = 0;
  if (!lab::takeNumber(arg, ':', background) || background > 3)
    return static_cast<void>(reply("LAB_ERROR:bad background"));

  const uint16_t width = display.getDisplayWidth(), height = display.getDisplayHeight();
  const uint16_t widthBytes = display.getDisplayWidthBytes();
  RenderLock lock;  // the frame buffer is the render task's
  uint8_t* bw = renderer.getFrameBuffer();
  uint8_t* red = nullptr;
  if (!bw) return static_cast<void>(reply("LAB_ERROR:no frame buffer"));
  if (!full) {
    // The display's second frame buffer: a third 48 KB block is more than a C3 has free.
    size_t lent = 0;
    red = renderer.borrowSecondaryBuffer(&lent);
    if (!red || lent < display.getBufferSize()) {
      if (red) renderer.returnSecondaryBuffer();
      return static_cast<void>(reply("LAB_ERROR:no second buffer"));
    }
  }
  lab::fill(bw, red, width, height, widthBytes, 0, 0, width, height, background);
  while (!arg.empty()) {
    long x = 0, y = 0, w = 0, h = 0, code = 0;
    if (!lab::takeNumber(arg, ',', x) || !lab::takeNumber(arg, ',', y) || !lab::takeNumber(arg, ',', w) ||
        !lab::takeNumber(arg, ',', h) || !lab::takeNumber(arg, ';', code) || code > 3) {
      if (red) renderer.returnSecondaryBuffer();
      return static_cast<void>(reply("LAB_ERROR:bad rectangle"));
    }
    lab::fill(bw, red, width, height, widthBytes, x, y, w, h, code);
  }
  const unsigned long start = millis();
  bool shown = true;
  if (full) {
    renderer.displayBuffer(HalDisplay::FULL_REFRESH);
  } else {
    shown = display.displayLabFrame(bw, red, lab::lut.get());
  }
  if (red) renderer.returnSecondaryBuffer();
  if (!shown) return static_cast<void>(reply("LAB_ERROR:no lab path on this panel"));
  replyf("LAB_OK:%lu", millis() - start);
}

// ---- IMU ------------------------------------------------------------------------------------
// One sample from the board's IMU, mount-corrected as tilt page turns read it: acceleration in g,
// rotation rate in degrees per second. Held still in a known pose, the acceleration is gravity,
// which is how a board's mounting is measured. The sample is integer mg and mdps; the reply keeps
// the decimals it had when the sample was float.
void cmdImu(std::string_view /*arg*/) {
  Imu::Sample s{};
  if (!halTiltSensor.readSample(s)) {
    reply("IMU_ERROR:no IMU on this board, or the read failed");
    return;
  }
  char text[6][16];
  const int32_t accel[3] = {s.axMg, s.ayMg, s.azMg};
  const int32_t gyro[3] = {s.gxMdps, s.gyMdps, s.gzMdps};
  for (int i = 0; i < 3; ++i) {
    formatDecimal(text[i], sizeof(text[i]), accel[i], 1000, 3);
    formatDecimal(text[3 + i], sizeof(text[3 + i]), gyro[i], 1000, 1);
  }
  replyf("IMU:ax=%s ay=%s az=%s gx=%s gy=%s gz=%s", text[0], text[1], text[2], text[3], text[4], text[5]);
}

#if FREEINK_CAP_BLE_HID_HOST
// CMD:BLE[:ON|:OFF|:YIELD|:KEYS]: the Bluetooth LE radio's owner (src/BleRadio.h), started, stopped or only reported.
// ON keeps the radio up whatever the Bluetooth Remote setting says; OFF ends that, and a radio the setting wants starts
// again. YIELD steps it aside as for a background Wi-Fi session (BleRadio::yieldForWifi). KEYS lists the keys taught to
// the linked remote (BleRemoteKeyTable.h), each as its raw code and the key the SDK read from it, 0 for none, and
// whether the remote is known to report presses only.
void cmdBle(const std::string_view arg) {
  if (arg == "KEYS") {
    const BleRemoteKeys::KeyTable keys = BleRadio::taughtKeys();
    static constexpr const char* kNames[BleRemoteKeys::kSlotCount] = {"fwd",       "back",    "fwd_hold",
                                                                      "back_hold", "confirm", "back_button"};
    char line[176];
    int used = snprintf(line, sizeof(line), "BLE_KEYS:linked=%d presses_only=%d", BleRadio::status().linked ? 1 : 0,
                        keys.pressesOnly ? 1 : 0);
    for (uint8_t i = 0; i < BleRemoteKeys::kSlotCount && used > 0 && used < static_cast<int>(sizeof(line)); ++i) {
      used += snprintf(line + used, sizeof(line) - static_cast<size_t>(used), " %s=%06lx/%02x", kNames[i],
                       static_cast<unsigned long>(keys.slots[i].code), static_cast<unsigned>(keys.slots[i].keycode));
    }
    reply(line);
    return;
  }
  const char* result = "";
  if (arg == "ON") {
    result = BleRadio::name(BleRadio::start());
  } else if (arg == "OFF") {
    BleRadio::stop(BleRadio::StopReason::Requested);
  } else if (arg == "YIELD") {
    result = BleRadio::yieldForWifi() ? "Yielded" : "StillStopping";
  } else if (!arg.empty()) {
    reply("BLE_ERROR:ON, OFF, YIELD, KEYS or nothing");
    return;
  }
  const BleRadio::Status s = BleRadio::status();
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  // Longer than replyf()'s line: three pieces, one reply.
  char a[96];
  char b[160];
  char c[96];
  char d[96];
  char e[96];
  snprintf(a, sizeof(a), "BLE:result=%s on=%d stopping=%d linked=%d connecting=%d bonds=%u starts=%lu refusals=%lu",
           result, s.on ? 1 : 0, s.stopping ? 1 : 0, s.linked ? 1 : 0, s.connecting ? 1 : 0,
           static_cast<unsigned>(s.bonds), static_cast<unsigned long>(s.starts),
           static_cast<unsigned long>(s.refusals));
  snprintf(b, sizeof(b), " last_start=%s last_stop=%s begin_ms=%lu end_ms=%lu before=%u/%u after=%u/%u",
           BleRadio::name(s.lastStart), BleRadio::name(s.lastStop), static_cast<unsigned long>(s.lastBeginMs),
           static_cast<unsigned long>(s.lastEndMs), static_cast<unsigned>(s.freeBefore),
           static_cast<unsigned>(s.largestBefore), static_cast<unsigned>(s.freeAfter),
           static_cast<unsigned>(s.largestAfter));
  snprintf(c, sizeof(c), " internal=%u/%u cpu=%lu hold=%d rej_radio=%lu",
           static_cast<unsigned>(heap_caps_get_free_size(caps)),
           static_cast<unsigned>(heap_caps_get_largest_free_block(caps)),
           static_cast<unsigned long>(getCpuFrequencyMhz()), powerManager.radioActive() ? 1 : 0,
           static_cast<unsigned long>(powerManager.lightSleepStats().rejRadio));
  // The setting the radio follows, and why it may be off (BleRadioPolicy::decide).
  snprintf(d, sizeof(d), " setting=%d swap=%d saved=%u idle=%d wifi_paused=%d", SETTINGS.bleRemote ? 1 : 0,
           SETTINGS.bleSwapKeys ? 1 : 0, static_cast<unsigned>(BleRadio::savedRemoteCount()), s.idleStopped ? 1 : 0,
           s.wifiPaused ? 1 : 0);
  // The C3's pool in the secondary framebuffer (lib/hal/HalBlePool.h): 0 elsewhere.
  snprintf(e, sizeof(e), " pooled=%d pool=%u/%u spills=%lu reclaims=%lu", s.pooled ? 1 : 0,
           static_cast<unsigned>(s.poolUsed), static_cast<unsigned>(s.poolPeak),
           static_cast<unsigned long>(s.poolSpills), static_cast<unsigned long>(s.reclaims));
  std::string line = a;
  line += b;
  line += c;
  line += d;
  line += e;
  reply(line);
}
#endif

// CMD:CPU: the two clocks and the time spent at the low one. Not the clock now: a command runs at full speed.
void cmdCpu(std::string_view /*arg*/) {
  const HalPowerManager::ClockStats s = powerManager.clockStats();
  replyf("CPU:normal=%d low=%d drops=%lu lifts=%lu low_ms=%lu up_ms=%lu", s.normalMhz, s.lowMhz,
         static_cast<unsigned long>(s.drops), static_cast<unsigned long>(s.lifts), static_cast<unsigned long>(s.lowMs),
         static_cast<unsigned long>(millis()));
}

namespace {

// CMD:LEND: a standing lend of the secondary framebuffer (HalDisplay::lendSecondaryBufferStanding) held by this API,
// as the C3's radio will hold its heap there. The block is filled with a pattern when it is lent and checked when it
// comes back: a byte changed meanwhile is something that drew or allocated in a block it had not been lent.
namespace lendtest {
constexpr uint8_t kPattern = 0xA5;
std::atomic<uint8_t*> block{nullptr};
size_t blockSize = 0;
std::atomic<uint32_t> reclaims{0};
std::atomic<uint32_t> corrupt{0};

// From the holder's side: the pattern checked, then the lend ended.
void giveBack() {
  uint8_t* const lent = block.exchange(nullptr);
  if (lent == nullptr) return;
  uint32_t changed = 0;
  for (size_t i = 0; i < blockSize; ++i) changed += lent[i] != kPattern ? 1 : 0;
  corrupt += changed;
  if (changed != 0)
    LOG_ERR("SER", "standing lend came back with %lu bytes changed", static_cast<unsigned long>(changed));
  renderer.endStandingLend();
}

// The holder's callback: the render task or the loop task, whichever needs the block.
void onReclaim() {
  ++reclaims;
  giveBack();
}
}  // namespace lendtest

}  // namespace

void cmdLend(std::string_view arg) {
  if (arg == "STANDING") {
    if (lendtest::block.load() != nullptr) return static_cast<void>(reply("LEND_ERROR:held already"));
    RenderLock lock;  // the frame buffers are the render task's
    // The frame on the panel, as the radio's lend takes it: the reader's pre-rendered next page lives in the write
    // buffer, and a ready pre-render left behind a copy over it is shown by the next forward turn as that page.
    activityManager.ensureWriteBufferShowsPanel("LEND STANDING");
    size_t size = 0;
    uint8_t* const lent = renderer.lendSecondaryBufferStanding(&size, &lendtest::onReclaim);
    if (lent == nullptr) return static_cast<void>(reply("LEND_ERROR:refused"));
    std::memset(lent, lendtest::kPattern, size);
    lendtest::blockSize = size;
    lendtest::block.store(lent);
  } else if (arg == "END") {
    if (lendtest::block.load() == nullptr) return static_cast<void>(reply("LEND_ERROR:none held"));
    lendtest::giveBack();
  } else if (arg == "RETURN") {
    // A borrower's return, which must leave a standing lend alone.
    replyf("LEND_RETURN:%d", renderer.returnSecondaryBuffer() ? 1 : 0);
  } else if (arg == "RECLAIM") {
    replyf("LEND_RECLAIM:%d", renderer.reclaimSecondaryBuffer() ? 1 : 0);
  } else if (!arg.empty()) {
    return static_cast<void>(reply("LEND_ERROR:STANDING, END, RETURN, RECLAIM or nothing"));
  }
  replyf("LEND:held=%d size=%u reclaims=%lu corrupt=%lu secondary=%d", renderer.standingLendHeld() ? 1 : 0,
         static_cast<unsigned>(lendtest::block.load() != nullptr ? lendtest::blockSize : 0),
         static_cast<unsigned long>(lendtest::reclaims.load()), static_cast<unsigned long>(lendtest::corrupt.load()),
         renderer.hasSecondaryBuffer() ? 1 : 0);
}

// TEST ONLY (test/x3-batched-spi), drop before merging. SPIAB:ON|OFF: planes go to the panel in 512-byte batches (the
// default) or one write per row, as before Free-Ink #266. SPIAB:BENCH times both on an X3 with no refresh; the next
// refresh is then a full sync. A bare SPIAB reports the mode and the least stack the render task ever had free.
void cmdSpiAb(std::string_view arg) {
  if (arg == "ON" || arg == "OFF") {
    RenderLock lock;  // no plane is on its way
    display.setBatchedPlaneWrites(arg == "ON");
  } else if (arg == "BENCH") {
    constexpr uint16_t kRounds = 16;
    HalDisplay::PlaneWriteBench bench;
    bool ran = false;
    unsigned mhz = 0;
    {
      RenderLock lock;
      HalPowerManager::Lock fullSpeed;
      mhz = getCpuFrequencyMhz();
      ran = display.benchPlaneWrites(kRounds, bench);
    }
    if (!ran) return static_cast<void>(reply("SPIAB_ERROR:only on an X3 with the UC8253 driver"));
    const auto times = [](const char* what, const EInkDisplay::PlaneWriteTime(&t)[2]) {
      replyf("SPIAB_%s:rows min=%lu avg=%lu batched min=%lu avg=%lu us", what, static_cast<unsigned long>(t[0].minUs),
             static_cast<unsigned long>(t[0].avgUs), static_cast<unsigned long>(t[1].minUs),
             static_cast<unsigned long>(t[1].avgUs));
    };
    times("SEND", bench.send);
    times("FILL", bench.fill);
    replyf("SPIAB_BENCH:bytes=%lu spi=%lu cpu=%u rounds=%u", static_cast<unsigned long>(bench.bytes),
           static_cast<unsigned long>(bench.spiHz), mhz, static_cast<unsigned>(kRounds));
  } else if (!arg.empty()) {
    return static_cast<void>(reply("SPIAB_ERROR:ON, OFF, BENCH or nothing"));
  }
  // FreeRTOS keeps 15 characters of the task's name, "ActivityManagerRender".
  const TaskHandle_t renderTask = xTaskGetHandle("ActivityManager");
  replyf("SPIAB:on=%d renderStackFree=%u", display.batchedPlaneWrites() ? 1 : 0,
         renderTask != nullptr ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(renderTask)) : 0U);
}

// CMD:CARDFAULT[:<skip>,<fail>|:BOOT:<skip>,<fail>|:OFF]: reads of the card that fail (lib/hal/CardReadFault.h).
void cmdCardFault(const std::string_view arg) {
  bool atNextStart = false;
  int skip = 0;
  int fail = 0;
  if (arg == "OFF") {
    CardReadFault::off();
  } else if (SerialCommandGrammar::parseCardFault(arg, atNextStart, skip, fail)) {
    if (atNextStart) {
      CardReadFault::keepForRestart(skip, fail);
    } else {
      CardReadFault::arm(skip, fail);
    }
  } else if (!arg.empty()) {
    return static_cast<void>(reply("CARDFAULT_ERROR:<skip>,<fail>, BOOT:<skip>,<fail>, OFF or nothing"));
  }
  const CardReadFault::Status status = CardReadFault::status();
  char kept[24] = "none";
  if (status.kept) {
    std::snprintf(kept, sizeof(kept), "%ld,%ld", static_cast<long>(status.keptSkip),
                  static_cast<long>(status.keptFail));
  }
  replyf("CARDFAULT:reads=%lu failed=%lu skip=%ld fail=%ld restart=%s", static_cast<unsigned long>(status.reads),
         static_cast<unsigned long>(status.failed), static_cast<long>(status.skip), static_cast<long>(status.fail),
         kept);
}

}  // namespace SerialTestApi
#endif  // SERIAL_TEST_API
