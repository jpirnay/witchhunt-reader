#include "SystemInformationActivity.h"

#include <FlashLangPartition.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <I18n.h>
#include <Uc8253X3Diag.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "SystemStatus.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "images/Logo120.h"
#include "util/ByteSize.h"

// A board this project builds for but has never run on (platformio.ini, "EXPERIMENTAL BOARDS"). Shown on
// its own row so a photo of this screen in a report says so.
#if defined(CROSSPOINT_EXPERIMENTAL_BOARD) && CROSSPOINT_EXPERIMENTAL_BOARD
static constexpr bool kExperimentalBoard = true;
#else
static constexpr bool kExperimentalBoard = false;
#endif

// Set to 1 to add a "Declined" row breaking down why idle light sleep did not
// happen: the attempt count, then per-guard counters (lock / wifi / usb / front /
// dbnc / idf). A diagnostic for the idle-power path rather than something a reader
// needs, so it is off in normal builds; the counters behind it are collected
// either way in HalPowerManager::LightSleepStats, at ~44 bytes of .bss. Worth
// keeping switchable: this row is what identified the BQ27220 FC false positive
// that was silently disabling light sleep on X3 (see HalGPIO::isUsbElectricalConnected).
#define SHOW_SLEEP_DIAGNOSTICS 0

// TEST BUILD for #1180, not for merge: a VCOM code as volts, "-1.90".
static std::string vcomVolts(const uint8_t code) {
  const int mv = freeink::vcomCodeToMillivolts(code);
  const int magnitude = mv < 0 ? -mv : mv;
  char buf[12];
  snprintf(buf, sizeof(buf), "%s%d.%02d", mv < 0 ? "-" : "", magnitude / 1000, (magnitude % 1000) / 10);
  return buf;
}

// TEST BUILD for #1180, not for merge: the VCOM_DC codes the side keys step through: the stock value, this panel's
// measured median once it is usable, and the reporter's two readings. The candidate a test compares with the stock
// value (the median, else 0x1B) sits one step forward of it, so one press each way switches between the two.
static uint8_t nextVcomChoice(const uint8_t current, const bool forward) {
  const freeink::X3VcomDiag& vcom = freeink::x3VcomDiag();
  uint8_t choices[4] = {freeink::kX3StockVcom, 0, 0, 0};
  int count = 1;
  for (const uint8_t code : {vcom.usable() ? vcom.median : uint8_t{0}, uint8_t{0x1B}, uint8_t{0x16}}) {
    if (code != 0 && std::find(choices, choices + count, code) == choices + count) choices[count++] = code;
  }
  int at = static_cast<int>(std::find(choices, choices + count, current) - choices);
  if (at == count) at = 0;
  return choices[(at + (forward ? 1 : count - 1)) % count];
}

// The unit for values up to `maxBytes`, and its size as a shift (byte_size::KB, MB, GB; 0 for bytes).
static const char* pickUnit(uint64_t maxBytes, unsigned& outShift) {
  if (maxBytes >= 1024ULL * 1024 * 1024) {
    outShift = byte_size::GB;
    return "GB";
  }
  if (maxBytes >= 1024ULL * 1024) {
    outShift = byte_size::MB;
    return "MB";
  }
  if (maxBytes >= 1024ULL) {
    outShift = byte_size::KB;
    return "KB";
  }
  outShift = 0;
  return "B";
}

static std::string formatBytes(uint64_t bytes) {
  unsigned shift;
  const char* unit = pickUnit(bytes, shift);
  char buf[16];
  if (shift == 0) {
    snprintf(buf, sizeof(buf), "%llu %s", static_cast<unsigned long long>(bytes), unit);
  } else {
    byte_size::formatTenths(buf, sizeof(buf), bytes, shift, unit);
  }
  return buf;
}

// The flash area, as technical values like the rest of this screen: "spiffs 3.4 MB" on the partition; otherwise where
// it is instead ("PSRAM + card": the image in PSRAM, saved to /.crosspoint/flash-area.img; "-" for none), and on a
// row of its own (spiffsValue()) what the partition table holds.
static std::string flashAreaValue(const SystemStatus& status) {
  switch (status.flashArea) {
    case FlashArea::Backend::Partition:
      return "spiffs " + formatBytes(status.flashPartitionBytes);
    case FlashArea::Backend::PsramImage:
      return "PSRAM + card";
    case FlashArea::Backend::None:
      return "-";
  }
  return "-";
}

// The partition table's `spiffs` partition when it is not the area: "spiffs 80.0 KB" (too small for the language
// slot) or "spiffs -" (none at all).
static std::string spiffsValue(const SystemStatus& status) {
  return "spiffs " + (status.flashPartitionBytes > 0 ? formatBytes(status.flashPartitionBytes) : std::string("-"));
}

// The interface language's code, and when its pack is not in use, why: a code for a report rather than prose. "card":
// the pack is in use, read from the card a string at a time, since the flash area has no room for its slot.
static std::string languageValue() {
  std::string value = I18N.getLanguageCode(I18N.getLanguage());
  const char* why = nullptr;
  switch (I18N.packState()) {
    case I18n::PackState::English:
    case I18n::PackState::Active:
      break;
    case I18n::PackState::NoPack:
      why = "no pack";
      break;
    case I18n::PackState::BadPack:
      why = "bad pack";
      break;
    case I18n::PackState::Card:
      why = "card";
      break;
    case I18n::PackState::SlotFailed:
      switch (FlashLangPartition::lastFailure()) {
        case FlashLangPartition::Failure::NoArea:
          why = "no flash area";
          break;
        case FlashLangPartition::Failure::SlotTooSmall:
          why = "area too small";
          break;
        case FlashLangPartition::Failure::Build:
          why = "build";
          break;
        case FlashLangPartition::Failure::Map:
          why = "mmap";
          break;
        case FlashLangPartition::Failure::Corrupt:
          why = "CRC";
          break;
        case FlashLangPartition::Failure::None:
          why = "?";
          break;
      }
      break;
  }
  if (why) value = value + ": " + why;
  return value;
}

// Format three byte values on a single line sharing one trailing unit. The
// unit is chosen from the largest of the three so all values fit sensibly.
static std::string formatBytesTriple(uint64_t a, uint64_t b, uint64_t c) {
  unsigned shift;
  const char* unit = pickUnit(std::max({a, b, c}), shift);
  char buf[48];
  if (shift == 0) {
    snprintf(buf, sizeof(buf), "%llu / %llu / %llu %s", static_cast<unsigned long long>(a),
             static_cast<unsigned long long>(b), static_cast<unsigned long long>(c), unit);
  } else {
    char ta[16];
    char tb[16];
    char tc[16];
    byte_size::formatTenths(ta, sizeof(ta), a, shift);
    byte_size::formatTenths(tb, sizeof(tb), b, shift);
    byte_size::formatTenths(tc, sizeof(tc), c, shift);
    snprintf(buf, sizeof(buf), "%s / %s / %s %s", ta, tb, tc, unit);
  }
  return buf;
}

void SystemInformationActivity::onEnter() {
  Activity::onEnter();
  status_.reset();
  sdStatusReady_ = false;
  sdLoadRequested_ = false;
  page_ = 0;
  pageCount_ = 1;
  requestUpdate();
}

void SystemInformationActivity::onExit() { Activity::onExit(); }

void SystemInformationActivity::loop() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  // TEST BUILD for #1180, not for merge: on an X3 the side keys pick the panel's VCOM_DC, and the front keys page.
  const bool sideKeysPickVcom = freeink::x3VcomDiag().supported;
  if (sideKeysPickVcom && status_.has_value() && !vcomMeasuring_) {
    const bool up = mappedInput.wasPressed(MappedInputManager::Button::PageBack);
    const bool down = mappedInput.wasPressed(MappedInputManager::Button::PageForward);
    if (up || down) {
      const uint8_t shown = vcomPicked_ != 0 ? vcomPicked_ : freeink::x3VcomDiag().setVcom;
      const uint8_t code = nextVcomChoice(shown, down);
      {
        RenderLock lock(*this);
        vcomPicked_ = code;
      }
      // The driver writes it at this page's repaint and makes that a full sync.
      freeink::x3RequestVcom(code);
      requestUpdate();
      return;
    }
  }

  if (pageCount_ > 1) {
    const bool next = mappedInput.wasPressed(MappedInputManager::frontStripNext()) ||
                      (!sideKeysPickVcom && mappedInput.wasPressed(MappedInputManager::Button::PageForward));
    const bool prev = mappedInput.wasPressed(MappedInputManager::frontStripPrevious()) ||
                      (!sideKeysPickVcom && mappedInput.wasPressed(MappedInputManager::Button::PageBack));
    if (next || prev) {
      page_ = (page_ + (next ? 1 : pageCount_ - 1)) % pageCount_;
      requestUpdate();
      return;
    }
  }

  // Collect fast fields first so this page appears immediately.
  if (!status_.has_value()) {
    status_ = SystemStatus::collectFast();
    requestUpdate();
    return;
  }

  // SD stats can be slower to compute on large cards. Load them only when the
  // user explicitly confirms.
  if (!sdStatusReady_) {
    if (sdLoadRequested_) {
      SystemStatus::fillSdStatus(*status_);
      sdStatusReady_ = true;
      sdLoadRequested_ = false;
      requestUpdate();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      sdLoadRequested_ = true;
      requestUpdate();
    }
    return;
  }

  // TEST BUILD for #1180, not for merge. With the card's numbers shown, Confirm measures the X3 panel's VCOM three
  // times at 10 s, once at 3 s and once at 5 s, and reads its temperature: about 45 s on this task, with the page
  // showing it is measuring. The panel flashes; the driver's next paint is a full sync, which this page's repaint is.
  if (freeink::x3VcomDiag().supported && mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    {
      RenderLock lock(*this);
      vcomMeasuring_ = true;
    }
    requestUpdateAndWait();
    display.refreshVcom();
    {
      RenderLock lock(*this);
      vcomMeasuring_ = false;
    }
    requestUpdate();
  }
}

void SystemInformationActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, /*hasBottomHints=*/true, /*hasSideHints=*/false);

  renderer.clearScreen();

  auto drawHeader = [&](const char* subtitle) {
    GUI.drawHeader(renderer,
                   Rect{contentRect.x, contentRect.y + metrics.topPadding, contentRect.width, metrics.headerHeight},
                   tr(STR_SYSTEM_INFO), subtitle);
  };

  // Two-column layout with interleaved section headers (drawn via the theme's
  // subheader so the full-width underline is consistent with the rest of the
  // UI). Data rows use a bold label on the left and the value at the column
  // midpoint.
  //
  // The rows are laid out as one continuous flow that breaks onto a new page
  // whenever the next section would run past the bottom, so the page count
  // follows the orientation and the rows present rather than a hand-kept split.
  // Every page is laid out on every render; only the rows of page_ are drawn.
  const int leftX = contentRect.x + metrics.verticalSpacing * 3;
  const int valueX = contentRect.x + contentRect.width / 2;
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  const int rowStep = lineH + 2;
  const int subHeaderHeight = lineH + 6;
  // The header always has a subtitle (the version, or "1 / 2"), so a page stops above its line.
  const Rect body = UITheme::getBodyRect(renderer, /*hasBottomHints=*/true, /*hasSideHints=*/false, CROSSPOINT_VERSION);
  const int pageTop = body.y;
  const int pageBottom = body.y + body.height - metrics.verticalSpacing;
  int y = pageTop;
  int layoutPage = 0;

  auto breakIfShort = [&](int needed) {
    if (y + needed > pageBottom && y > pageTop) {
      ++layoutPage;
      y = pageTop;
    }
  };
  // `rows` keeps a section's header together with its rows; a section taller
  // than a page still breaks row by row in drawRow.
  auto drawSection = [&](const char* title, int rows) {
    breakIfShort(subHeaderHeight + 2 + rows * rowStep);
    if (layoutPage == page_) {
      GUI.drawSubHeader(renderer, Rect{contentRect.x, y, contentRect.width, subHeaderHeight}, title);
    }
    y += subHeaderHeight + 2;
  };
  auto drawRow = [&](const char* label, const std::string& value) {
    breakIfShort(rowStep);
    if (layoutPage == page_) {
      const int labelWidth = valueX - leftX - 4;
      const int valueWidth = contentRect.x + contentRect.width - valueX;
      renderer.drawText(UI_10_FONT_ID, leftX, y,
                        renderer.truncatedText(UI_10_FONT_ID, label, labelWidth, EpdFontFamily::BOLD).c_str(), true,
                        EpdFontFamily::BOLD);
      renderer.drawText(UI_10_FONT_ID, valueX, y,
                        renderer.truncatedText(UI_10_FONT_ID, value.c_str(), valueWidth).c_str());
    }
    y += rowStep;
  };

  if (!status_.has_value()) {
    // Stats not yet collected — show a placeholder so the screen updates immediately
    pageCount_ = 1;
    drawHeader(CROSSPOINT_VERSION);
    drawRow(tr(STR_FW_VERSION), CROSSPOINT_VERSION);
    y += rowStep;
    drawRow("", tr(STR_GATHERING_DATA));
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  const auto& status = *status_;

  drawSection(tr(STR_SEC_VERSION), 5 + (kExperimentalBoard ? 1 : 0));
  drawRow(tr(STR_FW_VERSION), status.version);
  drawRow(tr(STR_DISPLAY_SDK), status.displaySdk);
  drawRow(tr(STR_DEVICE), std::string(status.deviceType) + " (" + std::to_string(status.displayWidth) + " x " +
                              std::to_string(status.displayHeight) + " px)");
  if (kExperimentalBoard) drawRow(tr(STR_BOARD_SUPPORT), tr(STR_BOARD_EXPERIMENTAL));
  drawRow(tr(STR_DISPLAY_CONTROLLER), status.displayController);
  // The profile, not just "X3"/"X4": the per-batch panel variants select different
  // sibling profiles, and that distinction is what makes two field reports comparable.
  drawRow(tr(STR_DIAG_BOARD_PROFILE), status.boardProfile);

  // TEST BUILD for #1180, not for merge: what the X3 panel's VCOM auto-measure and temperature sensor read, for a
  // photograph. English only, like the other diagnostic values.
  const freeink::X3VcomDiag& vcom = freeink::x3VcomDiag();
  if (vcom.supported) {
    drawSection("Panel (#1180 test)", vcom.measured && !vcomMeasuring_ ? 8 : 2);
    const uint8_t setVcom = vcomPicked_ != 0 ? vcomPicked_ : vcom.setVcom;
    char setCode[8];
    snprintf(setCode, sizeof(setCode), "0x%02X", setVcom);
    drawRow("VCOM set", std::string(setCode) + " (" + vcomVolts(setVcom) + " V)" +
                            (setVcom == freeink::kX3StockVcom ? " stock" : ""));
    if (vcomMeasuring_) {
      drawRow("VCOM measured", "measuring, about 45 s");
    } else if (!vcom.measured) {
      drawRow("VCOM measured", sdStatusReady_ ? "Confirm: measure" : "Confirm twice");
    } else {
      char codes[32];
      snprintf(codes, sizeof(codes), "0x%02X 0x%02X 0x%02X at 0x%02X", vcom.readings[0], vcom.readings[1],
               vcom.readings[2], vcom.measuredAt);
      drawRow("VCOM 10 s", codes);
      drawRow("", vcomVolts(vcom.readings[0]) + " " + vcomVolts(vcom.readings[1]) + " " + vcomVolts(vcom.readings[2]) +
                      " V");
      char median[40];
      snprintf(median, sizeof(median), "0x%02X (%s V) %s", vcom.median, vcomVolts(vcom.median).c_str(),
               // What fits beside the value: "ok", or the check it failed.
               vcom.usable() ? "ok"
               : !vcom.agree ? "spread"
               : !vcom.timed ? "time"
                             : "range");
      drawRow("Median", median);
      char shorter[24];
      snprintf(shorter, sizeof(shorter), "0x%02X (%s V)", vcom.reading3s, vcomVolts(vcom.reading3s).c_str());
      drawRow("VCOM 3 s", shorter);
      snprintf(shorter, sizeof(shorter), "0x%02X (%s V)", vcom.reading5s, vcomVolts(vcom.reading5s).c_str());
      drawRow("VCOM 5 s", shorter);
      char times[24];
      snprintf(times, sizeof(times), "%u %u %u ms", static_cast<unsigned>(vcom.runMs[0]),
               static_cast<unsigned>(vcom.runMs[1]), static_cast<unsigned>(vcom.runMs[2]));
      drawRow("Measure time", times);
      char temp[40];
      snprintf(temp, sizeof(temp), "%d / %d C (%02X%02X %02X%02X)", static_cast<int8_t>(vcom.tempBefore[0]),
               static_cast<int8_t>(vcom.tempAfter[0]), vcom.tempBefore[0], vcom.tempBefore[1], vcom.tempAfter[0],
               vcom.tempAfter[1]);
      drawRow("Panel temp", temp);
    }
  }

  drawSection(tr(STR_SEC_CHIP), 2);
  drawRow(tr(STR_CHIP), status.chipVersion);
  drawRow(tr(STR_CPU), std::to_string(status.cpuFreqMHz) + " " + tr(STR_MHZ));

  drawSection(tr(STR_SEC_MEMORY), 1);
  drawRow(tr(STR_MEM_COMBINED),
          formatBytesTriple(status.freeHeapBytes, status.minFreeHeapBytes, status.maxAllocHeapBytes));

  const bool hasArea = status.flashArea != FlashArea::Backend::None;
  const bool onPartition = status.flashArea == FlashArea::Backend::Partition;
  const bool emergency = !FlashArea::asExpected();  // a smaller partition than ours too, though it is the area
  drawSection(tr(STR_SEC_FLASH), 4 + (hasArea ? 1 : 0) + (onPartition ? 0 : 1) + (emergency ? 1 : 0));
  drawRow(tr(STR_APP_PARTITION), formatBytes(status.flashAppPartitionSize));
  drawRow(tr(STR_FLASH_TOTAL), formatBytes(status.flashBytes));
  // What a report of an English interface (with its pack on the card) or of TrueType fonts that do not load needs
  // first: where the flash area is, the partition table's `spiffs` partition, and why the language pack is not in use.
  drawRow(tr(STR_FLASH_AREA), flashAreaValue(status));
  if (!onPartition) drawRow("", spiffsValue(status));  // a continuation row: the value column is half the screen
  if (emergency) drawRow("", tr(STR_FLASH_EMERGENCY_TITLE));
  if (hasArea) {
    drawRow(tr(STR_FONT_CACHE), (status.fontCacheUsedBytes > 0 ? formatBytes(status.fontCacheUsedBytes) : "-") +
                                    std::string(" / ") + formatBytes(status.fontCacheTotalBytes));
  }
  drawRow(tr(STR_LANGUAGE), languageValue());

  // Uptime, light sleep, battery, and deep sleep when known.
  const bool hasGauge = status.gauge.designMah > 0;
  drawSection(tr(STR_SEC_RUNTIME), 3 + (status.deepSleepSeconds > 0 ? 1 : 0) + (hasGauge ? 1 : 0));
  const uint32_t h = status.uptimeSeconds / 3600;
  const uint32_t m = (status.uptimeSeconds % 3600) / 60;
  const uint32_t s = status.uptimeSeconds % 60;
  char uptimeBuf[16];
  snprintf(uptimeBuf, sizeof(uptimeBuf), "%uh %02um %02us", h, m, s);
  drawRow(tr(STR_UPTIME), uptimeBuf);

  // Power behaviour. Light sleep is the share of uptime the chip was actually
  // halted between input polls — the readable stand-in for average current, since
  // the CDC guard means it can never be observed over a serial monitor. Deep sleep
  // is the length of the sleep this boot woke from, blank when unknowable.
  char sleepBuf[32];
  snprintf(sleepBuf, sizeof(sleepBuf), "%um %02us (%u%%)", status.lightSleepSeconds / 60, status.lightSleepSeconds % 60,
           status.lightSleepPercent);
  drawRow(tr(STR_LIGHT_SLEEP), sleepBuf);

#if SHOW_SLEEP_DIAGNOSTICS
  // Why it did not sleep. Only non-zero reasons are listed, so a healthy device
  // shows a short line rather than a wall of zeroes. "0 tries" is the meaningful
  // distinct case: the idle branch was never reached, so no guard is to blame.
  {
    const auto& raw = status.lightSleepRaw;
    char buf[24];
    snprintf(buf, sizeof(buf), "%u tries", raw.attempts);
    drawRow(tr(STR_SLEEP_DECLINED), buf);

    // Reasons go on their own continuation rows (blank label), wrapped to the
    // buffer width: the value column is only half the screen, so packing them
    // onto the row above truncated the list exactly when several guards had
    // fired and the detail mattered most. Healthy devices list nothing here.
    const struct {
      const char* name;
      uint32_t count;
    } reasons[] = {{"lock", raw.rejLock},        {"wifi", raw.rejWifi},     {"usb", raw.rejUsb},
                   {"front", raw.rejFrontlight}, {"dbnc", raw.rejDebounce}, {"idf", raw.rejIdf},
                   {"rfsh", raw.rejRefresh},     {"ble", raw.rejRadio},     {"tch", raw.rejTouch}};
    int n = 0;
    buf[0] = '\0';
    for (const auto& r : reasons) {
      if (r.count == 0) {
        continue;
      }
      char item[16];
      const int len = snprintf(item, sizeof(item), "%s %u", r.name, r.count);
      if (n > 0 && n + 2 + len >= static_cast<int>(sizeof(buf))) {
        drawRow("", buf);  // flush the full line and start the next
        n = 0;
        buf[0] = '\0';
      }
      n += snprintf(buf + n, sizeof(buf) - n, "%s%s", n > 0 ? ", " : "", item);
    }
    if (n > 0) {
      drawRow("", buf);
    }
  }
#endif  // SHOW_SLEEP_DIAGNOSTICS

  if (status.deepSleepSeconds > 0) {
    const uint32_t dh = status.deepSleepSeconds / 3600;
    const uint32_t dm = (status.deepSleepSeconds % 3600) / 60;
    const uint32_t ds = status.deepSleepSeconds % 60;
    snprintf(sleepBuf, sizeof(sleepBuf), "%uh %02um %02us", dh, dm, ds);
    drawRow(tr(STR_DEEP_SLEEP), sleepBuf);
  }

  std::string batteryLabel = std::to_string(status.batteryPercent) + "%";
  if (status.charging) {
    batteryLabel += " (";
    batteryLabel += tr(STR_CHARGING);
    batteryLabel += ")";
  }
  drawRow(tr(STR_BATTERY), batteryLabel);
  // The gauge's own numbers behind that percentage: remaining / full charge, and the design capacity the full charge
  // is learned from. A design capacity of 3000 mAh is TI's default, not the cell (see SystemStatus::gauge).
  if (hasGauge) {
    char capacityBuf[28];
    snprintf(capacityBuf, sizeof(capacityBuf), "%u / %u / %u mAh", static_cast<unsigned>(status.gauge.remainingMah),
             static_cast<unsigned>(status.gauge.fullChargeMah), static_cast<unsigned>(status.gauge.designMah));
    drawRow(tr(STR_GAUGE_CAPACITY), capacityBuf);
  }

  drawSection(tr(STR_SEC_STORAGE), 1);
  if (!sdStatusReady_) {
    const char* sdMessage = sdLoadRequested_ ? tr(STR_READING) : tr(STR_SD_UPDATE_PROMPT);
    drawRow(tr(STR_SD_CARD), sdMessage);
  } else if (status.sdTotalBytes > 0) {
    drawRow(tr(STR_SD_CARD), formatBytes(status.sdUsedBytes) + " / " + formatBytes(status.sdTotalBytes));
  } else {
    drawRow(tr(STR_SD_CARD), tr(STR_NOT_SET));
  }

  pageCount_ = layoutPage + 1;
  const bool paged = pageCount_ > 1;
  // With more than one page the header's subtitle says "1 / 2" instead of the
  // version, which is the first row anyway: a reader has to know there IS a
  // second page before they will look for the way to reach it.
  const std::string pageOfPages = std::to_string(page_ + 1) + " / " + std::to_string(pageCount_);
  drawHeader(paged ? pageOfPages.c_str() : CROSSPOINT_VERSION);

  // Draw logo centered horizontally, vertically centered in the space between
  // the last data row and the button hints -- on the last page only, where y is
  // still the cursor of the page on screen. drawImage handles coordinate
  // transformation internally so plain content-rect coordinates are used here.
  constexpr int kLogoSize = 120;
  const int hintsTop = contentRect.y + contentRect.height - metrics.buttonHintsHeight;
  const int logoY = y + (hintsTop - y - kLogoSize) / 2;
  const int logoX = contentRect.x + (contentRect.width - kLogoSize) / 2;
  if (layoutPage == page_ && logoY >= 0 && logoY + kLogoSize <= hintsTop) {
    renderer.drawImage(Logo120, logoX, logoY, kLogoSize, kLogoSize);
  }

  // TEST BUILD for #1180: Confirm measures the panel once the card's numbers are in.
  const char* confirmLabel = !sdStatusReady_ ? tr(STR_UPDATE) : (vcom.supported && !vcomMeasuring_ ? "Measure" : "");
  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), confirmLabel, paged ? tr(STR_PREV) : "", paged ? tr(STR_NEXT) : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  if (vcom.supported && !vcomMeasuring_) GUI.drawSideButtonHints(renderer, "VCOM", "VCOM");

  renderer.displayBuffer();
}
