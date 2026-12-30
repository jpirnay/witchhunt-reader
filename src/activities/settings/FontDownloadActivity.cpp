#include "FontDownloadActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cstring>

#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SdCardFontGlobals.h"
#include "SerialTestApi.h"
#include "SilentRestart.h"
#include "UiLanguage.h"
#include "activities/ActivityManager.h"
#include "activities/NetworkMemoryTrim.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HostedFonts.h"
#include "network/HttpDownloader.h"
#include "network/WifiSessionEnd.h"
#include "util/ByteSize.h"

namespace fui = freeink::ui;

FontDownloadActivity::FontDownloadActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Wanted& wanted,
                                           const ReturnTo returnTo)
    : UiListActivity("FontDownload", renderer, mappedInput),
      wanted_(wanted),
      returnTo_(returnTo),
      fontInstaller_(sdFontSystem.registry()),
      catalog_(hosted_fonts::kCatalogPath) {}

// --- Lifecycle ---

void FontDownloadActivity::onEnter() {
  UiListActivity::onEnter();
  // The heap gate for this screen (PR 5 Task 8): the activity now carries a UiAppHost, and the
  // TLS handshake below is the allocation that cannot afford it.
  LOG_DBG("FONT", "Activity %u B, of which UiAppHost %u B", static_cast<unsigned>(sizeof(*this)),
          static_cast<unsigned>(sizeof(::UiAppHost)));

  // Free the heap the WiFi stack needs before it is brought up, not after -
  // association itself is the allocation-heavy step, well ahead of TLS. On the C3s
  // that includes the per-category SettingInfo vectors of the SettingsActivity below
  // us, which fragment the heap; onExit() reboots there, so they are never needed again.
  // WifiSelectionActivity sets WIFI_STA itself, so no radio work happens here.
  releaseMemoryForDownload(renderer, "FONT");

  if (WiFi.status() == WL_CONNECTED) {
    onWifiSelectionComplete(true);
    return;
  }

  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void FontDownloadActivity::leave() {
  // The C3s restart to returnTo_ from onExit(): nothing is built here for a screen that restart discards, on the heap
  // the download left.
  if (HalCapabilities::restartsAfterWifiSession()) {
    finish();
    return;
  }
  switch (returnTo_) {
    case ReturnTo::Book:
      if (!APP_STATE.openEpubPath.empty()) {
        // As the restart's reader resume did: the book's first page with a HALF over this screen.
        activityManager.openBook(APP_STATE.openEpubPath);
        return;
      }
      activityManager.goHome();  // where the restart without a book led (silentRestart())
      return;
    case ReturnTo::Home:
      activityManager.goHome();
      return;
    case ReturnTo::Settings:
      // Pushed from Settings (the plain Font Manager), finish() goes back to its tab and row. Opened by replace (the
      // language picker's offer, Check for updates' pack update: PackOffer::ask(), OtaUpdateActivity::updatePacks())
      // nothing is below, and finish() would go Home: Settings again, where the restart led.
      if (activityManager.hasActivityBelow()) {
        finish();
      } else {
        activityManager.goToSettings();
      }
      return;
  }
}

void FontDownloadActivity::onExit() {
  // Routing closes first (UiListActivity::onExit()); a restart below never returns.
  UiListActivity::onExit();
  // Before the restart below, which runs no destructor.
  catalog_.remove();

  // The session ends here whether or not the radio is still up: a deep error path may have turned it off after the
  // TLS work. The C3s always restart, which also gives back the screens below that releaseMemoryForDownload() dropped;
  // the PSRAM boards kept those and go on in this boot while the heap allows, to where leave() (or a global action)
  // sent them.
  if (wifi_session::end("FONT") == wifi_session::Exit::CarryOn) {
    // The restart read a new or deleted UI language pack at the next start. Under the exclusive render lock that
    // onExit() runs in (reload() needs it held), after this screen is gone, so none of its strings outlive the swap.
    if (languagePacksChanged_) UiLanguage::reload();
    return;
  }
  // Opened by an offer: back where it was made. A book's opens hyphenated by the pack.
  if (returnTo_ == ReturnTo::Book && !APP_STATE.openEpubPath.empty()) silentRestartToReader();
  if (returnTo_ == ReturnTo::Settings) silentRestartToSettings();
  silentRestart();
}

void FontDownloadActivity::onWifiSelectionComplete(const bool success) {
  if (!success) {
    leave();
    return;
  }

  {
    RenderLock lock(*this);
    state_ = LOADING_MANIFEST;
  }
  requestUpdateAndWait();

  // Re-trim: the status screens rendered since onEnter can have repopulated the
  // font cache. Idempotent - the secondary buffer is already gone by now.
  releaseMemoryForDownload(renderer, "FONT");

  const bool loaded = fetchAndParseManifest();
  // The fetch held the loop task. Nothing pressed meanwhile may reach the list.
  buttonEvents.drain();
  if (!loaded) {
    {
      RenderLock lock(*this);
      state_ = ERROR;
    }
    requestUpdate();
    return;
  }

  {
    RenderLock lock(*this);
    previousActionCount_ = actionCount();
    state_ = FAMILY_LIST;
  }
  requestUpdate();
  downloadWanted();
}

namespace {

// What an offer asks for: a family by its name, or a pack by its file's.
struct Named {
  const char* name;
  bool pack;
  static bool matches(const void* ctx, const FontCatalog& one) {
    const Named& wanted = *static_cast<const Named*>(ctx);
    return strcmp(wanted.pack ? one.fileLocalName(0, 0) : one.name(0), wanted.name) == 0 && one.pack(0) == wanted.pack;
  }
};

}  // namespace

void FontDownloadActivity::downloadWanted() {
  const Wanted wanted = wanted_;
  wanted_ = Wanted{};
  if (wanted.packUpdates) {
    updateAll(/*packsOnly=*/true);
    requestUpdateAndWait();
    return;
  }
  char language[16] = {};
  if (wanted.language[0] != '\0') snprintf(language, sizeof(language), "%s.cplang", wanted.language);
  char hyphenation[16] = {};
  if (wanted.pack[0] != '\0') snprintf(hyphenation, sizeof(hyphenation), "hyph-%s.cphyph", wanted.pack);
  // The interface's language first, then the family: a book's script needs it to be drawn at all, its hyphenation
  // only to break lines.
  for (const char* name : {static_cast<const char*>(language), static_cast<const char*>(wanted.family),
                           static_cast<const char*>(hyphenation)}) {
    if (name[0] == '\0') continue;
    const Named named{name, name != wanted.family};
    size_t index = 0;
    FontCatalog family;
    const auto status = catalog_.find(index, family, &Named::matches, &named);
    if (status != FontCatalogFile::ReadStatus::Ok) {
      showError(PendingFontAction::None, messageFor(status));
      requestUpdate();
      return;
    }
    if (index == catalog_.count()) {
      LOG_ERR("FONT", "The font list holds no %s", name);
      return;
    }
    if (!downloadRow(index, family)) return;  // failed or cancelled: the rest waits for the list
  }
}

bool FontDownloadActivity::downloadRow(const size_t index, FontCatalog& family) {
  activeNav().requestSelection(actionCount() + static_cast<int>(index));
  if (family.installed(0)) return true;
  downloadFamily(index, family);
  requestUpdateAndWait();
  return state_ == COMPLETE;
}

// --- The list on the card ---

bool FontDownloadActivity::fetchAndParseManifest() {
  // Each family goes to the card as it is read, marked as the card holds it: installed, with an update
  // (FontInstaller::hasUpdate), or with an interrupted download to resume.
  struct Loading {
    const FontInstaller& installer;
    FontCatalogFile& catalog;
    FontDownloadRules::ListTotals totals;
  } loading{fontInstaller_, catalog_, {}};
  FontManifestReader::FamilyVisitor visitor;
  visitor.ctx = &loading;
  visitor.checked = [](void* ctx, const size_t largestBlock) {
    static_cast<Loading*>(ctx)->catalog.begin(largestBlock);
  };
  visitor.family = [](void* ctx, FontCatalog& one) {
    Loading& loading = *static_cast<Loading*>(ctx);
    loading.installer.markOnCard(one, 0);
    if (!one.installed(0)) {
      // Surface leftover staging from a previously interrupted download so the
      // UI can offer "Resume" instead of restarting from scratch.
      char stagingDir[128];
      FontInstaller::buildStagingDirPath(one.name(0), stagingDir, sizeof(stagingDir));
      one.setHasResumableDownload(0, Storage.exists(stagingDir));
    }
    loading.catalog.add(one);
    loading.totals.add(one);
  };

  StrId error = StrId::STR_SERVER_ERROR;
  switch (hosted_fonts::forEachFamily("FONT", visitor, baseUrl_)) {
    case hosted_fonts::Result::Ok:
      if (catalog_.finish()) {
        RenderLock lock(*this);
        totals_ = loading.totals;
        rows_.forget();
        formatActionRows();
        return true;
      }
      error = StrId::STR_SD_CARD_ERROR;
      break;
    case hosted_fonts::Result::NotDownloaded:
      error = StrId::STR_DOWNLOAD_FAILED;
      break;
    case hosted_fonts::Result::CardError:
      error = StrId::STR_SD_CARD_ERROR;
      break;
    case hosted_fonts::Result::NotAManifest:
    case hosted_fonts::Result::UnsupportedVersion:
      break;
    case hosted_fonts::Result::LowMemory:
      error = StrId::STR_DICT_LOW_MEMORY;
      break;
  }
  catalog_.remove();
  errorMessage_ = I18N.get(error);
  return false;
}

const char* FontDownloadActivity::messageFor(const FontCatalogFile::ReadStatus status) {
  return status == FontCatalogFile::ReadStatus::LowMemory ? tr(STR_DICT_LOW_MEMORY) : tr(STR_SD_CARD_ERROR);
}

void FontDownloadActivity::showError(const PendingFontAction action, std::string message) {
  RenderLock lock(*this);
  state_ = ERROR;
  pendingErrorAction_ = action;
  errorMessage_ = std::move(message);
}

bool FontDownloadActivity::readFamily(const size_t index, FontCatalog& family, const PendingFontAction action) {
  const auto status = catalog_.read(index, family);
  if (status == FontCatalogFile::ReadStatus::Ok) return true;
  {
    RenderLock lock(*this);
    downloadingFamilyIndex_ = static_cast<int>(index);
    downloadingFamilyHasResumable_ = false;
  }
  showError(action, messageFor(status));
  return false;
}

void FontDownloadActivity::noteFamily(const size_t index, const FontCatalog& family,
                                      const FontDownloadRules::ListTotals& others) {
  // Not noted, the list offers the family as before, and so do its totals.
  const bool noted = catalog_.setState(index, family);
  RenderLock lock(*this);
  rows_.forget();
  if (!noted) return;
  totals_ = others;
  totals_.add(family);
  formatActionRows();
  syncSelectedIndexForNewActionCount();
}

// --- Download ---

uint8_t FontDownloadActivity::downloadEach(const FontCatalogFile::Match take, const void* const ctx) {
  cancelRequested_ = false;
  inBatch_ = true;
  batchInstalledFont_ = false;
  uint8_t kinds = 0;
  FontCatalog family;
  for (size_t index = 0;; ++index) {
    const auto status = catalog_.find(index, family, take, ctx);
    if (status != FontCatalogFile::ReadStatus::Ok) {
      showError(PendingFontAction::None, messageFor(status));
      break;
    }
    if (index == catalog_.count()) break;
    kinds |= family.languagePack(0) ? kLanguages : family.hyphenation(0) ? kHyphenation : kFonts;
    downloadFamily(index, family);
    if (state_ == ERROR || cancelRequested_) break;
  }
  inBatch_ = false;
  if (batchInstalledFont_) fontInstaller_.refreshRegistry();
  return kinds;
}

void FontDownloadActivity::downloadAll() {
  // Not the CJK families, many MB each: their rows install them one at a time.
  const uint8_t kinds = downloadEach(
      [](const void*, const FontCatalog& one) { return FontDownloadRules::downloadAllTakes(one, 0); }, nullptr);
  if (state_ == ERROR || cancelRequested_ || kinds == 0) return;

  RenderLock lock(*this);
  completed_ = Completed::Font;  // "Download all" takes no pack (the manifest keeps them out of it)
  state_ = COMPLETE;
}

void FontDownloadActivity::updateAll(const bool packsOnly) {
  LOG_INF("FONT", "Updating all %s", packsOnly ? "packs" : "families");
  const uint8_t kinds = downloadEach(
      [](const void* ctx, const FontCatalog& one) {
        return FontDownloadRules::updateAllTakes(one, 0, *static_cast<const bool*>(ctx));
      },
      &packsOnly);
  // Nothing to update: the packs Check for updates counted are current by now (the Update all row is not offered
  // then). The list stays.
  if (state_ == ERROR || cancelRequested_ || kinds == 0) return;

  RenderLock lock(*this);
  // The batch's screen says what it installed: hyphenation, a language or a font when every update was of that kind,
  // "Update complete" for a mix (a language pack and a hyphenation pack, from Check for updates).
  completed_ = kinds == kHyphenation ? Completed::Hyphenation
               : kinds == kLanguages ? Completed::Language
               : kinds == kFonts     ? Completed::Font
                                     : Completed::Update;
  state_ = COMPLETE;
}

void FontDownloadActivity::formatActionRows() {
  char size[32];
  formatSize(totals_.downloadBytes, size, sizeof(size));
  snprintf(downloadAllLabel_, sizeof(downloadAllLabel_), "%s (%s)", tr(STR_DOWNLOAD_ALL), size);
  formatSize(totals_.updateBytes, size, sizeof(size));
  snprintf(updateAllLabel_, sizeof(updateAllLabel_), "%s (%s)", tr(STR_UPDATE_ALL), size);
}

// The action rows come and go with what is left to download or update, and every family row
// shifts with them. Keep the selection on the same family, or on the first family when the
// selected action row went. The selection is the nav's: requested from the loop task, never
// written by the render.
void FontDownloadActivity::syncSelectedIndexForNewActionCount() {
  const int currentActionCount = actionCount();
  if (currentActionCount == previousActionCount_) {
    return;
  }

  auto& current = activeNav();
  const int selected = current.selected.load();
  int newIndex = selected;
  if (selected >= previousActionCount_) {
    newIndex = selected - previousActionCount_ + currentActionCount;
  } else if (selected >= currentActionCount) {
    newIndex = currentActionCount;
  }
  newIndex = std::min(newIndex, std::max(0, listItemCount() - 1));

  previousActionCount_ = currentActionCount;
  if (newIndex != selected) current.requestSelection(newIndex);
}

void FontDownloadActivity::downloadFamily(const size_t index) {
  FontCatalog family;
  if (readFamily(index, family, PendingFontAction::Download)) downloadFamily(index, family);
}

void FontDownloadActivity::downloadFamily(const size_t index, FontCatalog& family) {
  FontDownloadRules::ListTotals others = totals_;
  others.remove(family);

  cancelRequested_ = false;
  {
    RenderLock lock(*this);
    state_ = DOWNLOADING;
    snprintf(downloadingFamilyName_, sizeof(downloadingFamilyName_), "%s", family.name(0));
    downloadingFamilyHasResumable_ = family.hasResumableDownload(0);
    downloadingFamilyIndex_ = static_cast<int>(index);
    currentFileIndex_ = 0;
    currentFileTotal_ = family.fileCount(0);
    fileProgress_ = 0;
    fileTotal_ = 0;
    // No list is shown until the download ends, and its TLS session needs the heap.
    rows_.release();
  }
  requestUpdateAndWait();

  // Before the first byte: a family the card cannot hold fails here, not at 90%. Retry (once space is freed) runs
  // downloadFamily() again.
  uint64_t freeBytes = 0;
  if (!FontInstaller::hasRoomFor(family.totalSize(0), &freeBytes)) {
    SerialTestApi::noteFontInstalled(family.name(0), false);
    char needed[32];
    char available[32];
    formatSize(family.totalSize(0) + FontDownloadRules::kSpaceMarginBytes, needed, sizeof(needed));
    formatSize(static_cast<size_t>(freeBytes), available, sizeof(available));
    char message[96];
    snprintf(message, sizeof(message), tr(STR_FONT_SPACE_NEEDED), needed, available);
    showError(PendingFontAction::Download, message);
    return;
  }

  // The list screens drew since the manifest loaded: give their glyph caches back too.
  releaseMemoryForDownload(renderer, "FONT");

  downloadFamilyImpl(family);
  SerialTestApi::noteFontInstalled(family.name(0), state_ == COMPLETE);
  // The transfer held the loop task. Its progress callback read Back as an event and dropped every
  // other press; clear whatever is still half-made, so nothing pressed during the transfer reaches
  // the list as a step or a second Confirm.
  buttonEvents.drain();

  // Whatever the outcome: a failed or cancelled download may have left files to resume from.
  noteFamily(index, family, others);
  RenderLock lock(*this);
  downloadingFamilyHasResumable_ = family.hasResumableDownload(0);
  if (cancelRequested_) state_ = FAMILY_LIST;
}

void FontDownloadActivity::downloadFamilyImpl(FontCatalog& family) {
  // `family` holds this one family, at index 0.
  const char* familyName = family.name(0);

  // httpSession_ does the TLS handshake on its first downloadToFile call;
  // subsequent files reuse the open keep-alive connection. If the server
  // dropped the connection during the idle gap (user browsing the family
  // list), the Session layer transparently reinitialises and retries once.
  char stagingDir[128];
  FontInstaller::buildStagingDirPath(familyName, stagingDir, sizeof(stagingDir));

  // Resume-aware staging: if a __staging dir is left over from a previous
  // interrupted download, keep it so files already on disk can be reused.
  // Files are individually re-verified below (size + CRC) before being
  // accepted, so half-written files are caught.
  if (!Storage.exists(stagingDir) && !Storage.mkdir(stagingDir)) {
    LOG_ERR("FONT", "Failed to create staging dir: %s", stagingDir);
    showError(PendingFontAction::Download, tr(STR_SD_CARD_ERROR));
    return;
  }

  for (size_t i = 0; i < family.fileCount(0); i++) {
    const char* fileName = family.fileName(0, i);
    const uint32_t expectedSize = family.fileSize(0, i);
    const bool hasCrc32 = family.fileHasCrc32(0, i);
    const uint32_t expectedCrc32 = family.fileCrc32(0, i);

    {
      RenderLock lock(*this);
      currentFileIndex_ = i;
      fileProgress_ = 0;
      fileTotal_ = expectedSize;
      lastProgressPercent_ = -1;
      lastProgressUpdateMs_ = 0;
    }
    requestUpdateAndWait();

    char stagedPath[128];
    snprintf(stagedPath, sizeof(stagedPath), "%s/%s", stagingDir, family.fileLocalName(0, i));

    // If this file is already present in staging from a previous run and
    // matches the manifest, skip the download. CRC32 is checked when the
    // manifest carries one (v2+); otherwise size + magic-byte check is the
    // best we can do.
    if (Storage.exists(stagedPath)) {
      FsFile f;
      bool sizeOk = false;
      if (Storage.openFileForRead("FONT", stagedPath, f)) {
        sizeOk = (f.fileSize() == expectedSize);
        f.close();
      }
      bool crcOk = !hasCrc32;
      if (sizeOk && hasCrc32) {
        uint32_t actualCrc = 0;
        if (FontInstaller::computeFileCrc32(stagedPath, actualCrc)) {
          crcOk = (actualCrc == expectedCrc32);
        }
      }
      if (sizeOk && crcOk && fontInstaller_.validateFontFile(stagedPath)) {
        LOG_DBG("FONT", "Resuming: reusing %s", stagedPath);
        fileProgress_ = expectedSize;
        fileTotal_ = expectedSize;
        continue;
      }
      LOG_DBG("FONT", "Resuming: re-downloading stale %s (sizeOk=%d crcOk=%d)", stagedPath, sizeOk, crcOk);
      Storage.remove(stagedPath);
    }

    // Make sure parent directories exist for the file
    std::string stagedPathStr(stagedPath);
    size_t lastSlash = stagedPathStr.find_last_of('/');
    if (lastSlash != std::string::npos) {
      Storage.mkdir(stagedPathStr.substr(0, lastSlash).c_str());
    }

    std::string url = baseUrl_ + fileName;

    auto result = HttpDownloader::downloadToFile(
        httpSession_, url, stagedPath,
        [this](unsigned int downloaded, unsigned int total) {
          fileProgress_ = downloaded;
          fileTotal_ = total;

          const unsigned long now = millis();
          int percent = 0;
          if (total > 0) {
            percent = static_cast<int>((static_cast<unsigned long long>(downloaded) * 100ULL + total / 2) / total);
          }
          const bool percentChanged = percent != lastProgressPercent_;
          const bool timeElapsed = lastProgressUpdateMs_ == 0 || now - lastProgressUpdateMs_ > 2000;
          if ((percentChanged && timeElapsed) || downloaded == total) {
            requestUpdate(true);
            lastProgressPercent_ = percent;
            lastProgressUpdateMs_ = now;
          }

          return !backPressedDuringTransfer();
        },
        "", "", HttpDownloader::TlsPolicy::Verified);

    if (result == HttpDownloader::ABORTED) {
      LOG_INF("FONT", "Download cancelled: %s", fileName);
      // Keep staging dir so the next launch can resume.
      Storage.remove(stagedPath);
      family.setHasResumableDownload(0, !family.installed(0));
      // downloadFamily() returns to the list, once the family's state is noted there.
      cancelRequested_ = true;
      return;
    }

    if (result != HttpDownloader::OK) {
      LOG_ERR("FONT", "Download failed: %s (%d)", fileName, result);
      // Drop just the file that failed; keep already-downloaded siblings so
      // the next retry resumes from here.
      Storage.remove(stagedPath);
      family.setHasResumableDownload(0, !family.installed(0));
      showError(PendingFontAction::Download, std::string(tr(STR_DOWNLOAD_FAILED)) + ": " + fileName);
      return;
    }

    // CRC32: matches upstream PR #1904 — catches truncated/torn writes.
    if (hasCrc32) {
      uint32_t actualCrc = 0;
      if (!FontInstaller::computeFileCrc32(stagedPath, actualCrc)) {
        // The file stays: it may be whole, and the next try checks it before it downloads it again.
        LOG_ERR("FONT", "Failed to read for CRC: %s", stagedPath);
        family.setHasResumableDownload(0, !family.installed(0));
        showError(PendingFontAction::Download, std::string(tr(STR_SD_CARD_ERROR)) + ": " + fileName);
        return;
      }
      if (actualCrc != expectedCrc32) {
        LOG_ERR("FONT", "CRC32 mismatch for %s: got %08x expected %08x", fileName, actualCrc, expectedCrc32);
        Storage.remove(stagedPath);
        family.setHasResumableDownload(0, !family.installed(0));
        showError(PendingFontAction::Download, std::string(tr(STR_DOWNLOAD_DAMAGED)) + ": " + fileName);
        return;
      }
    }

    if (!fontInstaller_.validateFontFile(stagedPath)) {
      LOG_ERR("FONT", "Invalid font file: %s", stagedPath);
      Storage.remove(stagedPath);
      family.setHasResumableDownload(0, !family.installed(0));
      showError(PendingFontAction::Download, std::string(tr(STR_DOWNLOAD_DAMAGED)) + ": " + fileName);
      return;
    }
  }

  if (family.pack(0)) {
    // A pack's file goes to its folder, not into a family folder: a hyphenation pack's to /.crosspoint/hyphenation/,
    // copied into the flash store there and then (HyphenationPacks::packInstalled), a UI language pack's to
    // /.crosspoint/lang/, read when the Font Manager is left: at the restart on the C3s, in onExit() elsewhere.
    if (!FontInstaller::installStagedPack(family, 0, stagingDir)) {
      showError(PendingFontAction::Download, tr(STR_SD_CARD_ERROR));
      return;
    }
    family.setInstalled(0, true);
    family.setHasUpdate(0, false);
    family.setHasResumableDownload(0, false);
    if (family.languagePack(0)) languagePacksChanged_ = true;
    RenderLock lock(*this);
    completed_ = family.languagePack(0) ? Completed::Language : Completed::Hyphenation;
    state_ = COMPLETE;
    return;
  }

  if (!FontInstaller::installStagedFamily(familyName, stagingDir)) {
    LOG_ERR("FONT", "Failed to put %s in place", stagingDir);
    Storage.removeDir(stagingDir);
    showError(PendingFontAction::Download, tr(STR_SD_CARD_ERROR));
    return;
  }

  // A batch discovers once, at its end, and nothing in it reads the registry before then.
  if (inBatch_) {
    batchInstalledFont_ = true;
  } else {
    fontInstaller_.refreshRegistry();
  }
  family.setInstalled(0, true);
  family.setHasUpdate(0, false);
  family.setHasResumableDownload(0, false);
  const bool notListed = fontInstaller_.installedButNotListed(family, 0);

  RenderLock lock(*this);
  if (notListed) {
    // On the card, but the registry does not list it: an outline family the glyph store cannot hold. The list shows
    // it installed, so it is not offered again; the note says why it is not in the font choices.
    LOG_INF("FONT", "%s installed but not listed: the glyph store cannot hold it", familyName);
    completeNote_ = tr(STR_FONT_NOT_LISTED);
  }
  state_ = COMPLETE;
}

// The transfer holds the loop task, so main.cpp's loop is not turning presses into events while
// it runs. Pump them here in main.cpp's order (sample the keys, then classify the edges) and
// report Back, whatever kind of press it was. Every other press is dropped, and downloadFamily()
// drains what is left once the transfer returns.
bool FontDownloadActivity::backPressedDuringTransfer() {
  mappedInput.update();
  buttonEvents.update();
  bool back = false;
  ButtonEventManager::ButtonEvent event;
  while (buttonEvents.consumeEvent(event)) {
    if (event.button == MappedInputManager::Button::Back) back = true;
  }
  return back;
}

void FontDownloadActivity::promptDeleteFamily(const size_t index, const FontCatalog& family) {
  const std::string body = family.name(0);
  startActivityForResult(std::make_unique<ConfirmationActivity>(renderer, mappedInput, tr(STR_DELETE_QUESTION), body),
                         [this, index](const ActivityResult& result) {
                           if (result.isCancelled) return;
                           deleteFamilyAtIndex(index);
                         });
}

void FontDownloadActivity::deleteFamilyAtIndex(const size_t index) {
  FontCatalog family;
  if (!readFamily(index, family, PendingFontAction::Delete)) return;

  const bool pack = family.pack(0);
  const auto result = pack ? FontInstaller::deletePack(family, 0) : fontInstaller_.deleteFamily(family.name(0));
  if (result != FontInstaller::Error::OK) {
    LOG_ERR("FONT", "Failed to delete %s (error %d)", family.name(0), static_cast<int>(result));
    downloadingFamilyIndex_ = static_cast<int>(index);
    showError(PendingFontAction::Delete, tr(STR_DELETE_FAILED));
    return;
  }

  if (!pack) fontInstaller_.refreshRegistry();
  if (family.languagePack(0)) languagePacksChanged_ = true;
  FontDownloadRules::ListTotals others = totals_;
  others.remove(family);
  family.setInstalled(0, false);
  family.setHasUpdate(0, false);
  noteFamily(index, family, others);
  {
    RenderLock lock(*this);
    pendingErrorAction_ = PendingFontAction::None;
    errorMessage_.clear();
    state_ = FAMILY_LIST;
  }
  requestUpdate();
}

// --- The family list ---

const char* FontDownloadActivity::headerTitle() const { return tr(STR_FONT_MANAGER); }

const char* FontDownloadActivity::footerConfirmLabel() const {
  if (state_ != FAMILY_LIST || catalog_.count() == 0) return "";
  const int selected = nav.selected.load();
  if (isDownloadAllRow(selected)) return tr(STR_DOWNLOAD);
  if (isUpdateAllRow(selected)) return tr(STR_UPDATE);
  const int familyIndex = familyIndexFromList(selected);
  if (familyIndex < 0) return "";
  const FontCatalogFile::Row* const row = rows_.at(catalog_, static_cast<size_t>(familyIndex));
  if (row == nullptr) return "";
  if (row->installed() && !row->hasUpdate()) return tr(STR_DELETE);
  if (row->hasUpdate()) return tr(STR_UPDATE);
  if (row->hasResumableDownload()) return tr(STR_RESUME);
  return tr(STR_DOWNLOAD);
}

void FontDownloadActivity::activateIndex(const int index) {
  if (state_ != FAMILY_LIST) return;
  // Activation starts a download or opens the delete prompt; a lingering tap flash would gray an
  // unrelated row once the list comes back.
  app.clearTapFlash();
  completeNote_ = nullptr;
  completed_ = Completed::Font;
  if (isDownloadAllRow(index)) {
    downloadAll();
  } else if (isUpdateAllRow(index)) {
    updateAll(/*packsOnly=*/false);
  } else {
    const int familyIndex = familyIndexFromList(index);
    if (familyIndex < 0) return;
    const auto listed = static_cast<size_t>(familyIndex);
    FontCatalog family;
    if (readFamily(listed, family, PendingFontAction::Download)) {
      if (family.installed(0) && !family.hasUpdate(0)) {
        promptDeleteFamily(listed, family);
        return;
      }
      downloadFamily(listed, family);
    }
  }
  requestUpdateAndWait();
}

bool FontDownloadActivity::handleCustomInput() {
  // The family list is the base's: its controller, its touch rows, its swipe.
  if (state_ == FAMILY_LIST) return false;

  ButtonEventManager::ButtonEvent event;
  while (buttonEvents.consumeEvent(event)) {
    const bool back = event.button == MappedInputManager::Button::Back;
    const bool confirm = event.button == MappedInputManager::Button::Confirm;
    if ((state_ == COMPLETE && (back || confirm)) || (state_ == ERROR && back)) {
      {
        RenderLock lock(*this);
        state_ = FAMILY_LIST;
      }
      requestUpdate();
      return true;
    }
    if (state_ == ERROR && confirm) {
      const bool listed =
          downloadingFamilyIndex_ >= 0 && static_cast<size_t>(downloadingFamilyIndex_) < catalog_.count();
      if (listed && pendingErrorAction_ != PendingFontAction::None) {
        const auto index = static_cast<size_t>(downloadingFamilyIndex_);
        if (pendingErrorAction_ == PendingFontAction::Delete) {
          deleteFamilyAtIndex(index);
          // The delete held the loop task; presses made meanwhile must not reach the list.
          buttonEvents.drain();
        } else {
          completeNote_ = nullptr;
          completed_ = Completed::Font;
          downloadFamily(index);
        }
        requestUpdateAndWait();
      } else if (catalog_.count() == 0) {
        // The font list is what failed: Retry fetches it again. From
        // crosspoint-reader #4253 (Leopoldo Pla Sempere).
        onWifiSelectionComplete(true);
      } else {
        {
          RenderLock lock(*this);
          state_ = FAMILY_LIST;
        }
        requestUpdate();
      }
      return true;
    }
    // Anything else is dropped: Wi-Fi selection and the manifest load take no presses, and a
    // transfer reads its own Back (backPressedDuringTransfer()).
  }
  return true;
}

// cppcheck-suppress constParameterCallback ; the signature is fui::ListProps::rowProvider's
void FontDownloadActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  const auto* self = static_cast<const FontDownloadActivity*>(ctx);
  const int row = index;
  item.label = "";
  item.actionValue = static_cast<int16_t>(row);
  if (self->isDownloadAllRow(row)) {
    item.label = self->downloadAllLabel_;
    return;
  }
  if (self->isUpdateAllRow(row)) {
    item.label = self->updateAllLabel_;
    return;
  }
  const int familyIndex = self->familyIndexFromList(row);
  if (familyIndex < 0) return;
  // Not read (logged): the row stays empty, and the next drawing asks again.
  const FontCatalogFile::Row* const family = self->rows_.at(self->catalog_, static_cast<size_t>(familyIndex));
  if (family == nullptr) return;
  item.label = family->name;
  if (family->description[0] != '\0') item.subtitle = family->description;
  if (family->hasUpdate()) {
    item.value = tr(STR_UPDATE_AVAILABLE);
  } else if (family->installed()) {
    item.value = tr(STR_INSTALLED);
  } else if (family->hasResumableDownload()) {
    item.value = tr(STR_RESUME);
  } else {
    // What the download takes: a CJK family is 1.6-7 MB, the others well under one.
    formatSize(family->totalSize, self->rowSize_, sizeof(self->rowSize_));
    item.value = self->rowSize_;
  }
}

void FontDownloadActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);

  // Only the family list lays out here: drawChrome() draws the other states.
  if (state_ != FAMILY_LIST) return;
  if (catalog_.count() == 0) {
    screen.centeredText(tr(STR_NO_FONTS_AVAILABLE), screen.theme().bodyText);
    return;
  }

  fui::ListProps props = listProps(screen);
  props.labelText = {};  // default label style, not the body-text preset
  props.rowProvider = &FontDownloadActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listItemCount());
  props.valueInset = 8;  // air between the status and the row edge
  addList(screen, props, /*hasSubtitle=*/true);
}

// --- The status screens ---

void FontDownloadActivity::formatSize(const size_t bytes, char* out, const size_t outSize) {
  if (bytes >= 1024 * 1024) {
    byte_size::formatTenths(out, outSize, bytes, byte_size::MB, "MB");
  } else if (bytes >= 1024) {
    snprintf(out, outSize, "%llu KB", static_cast<unsigned long long>(byte_size::rounded(bytes, byte_size::KB, 1)));
  } else {
    snprintf(out, outSize, "%zu B", bytes);
  }
}

void FontDownloadActivity::drawChrome() {
  UiListActivity::drawChrome();  // the header, through headerTitle(), in every state
  // The family list is buildScreen()'s; Wi-Fi selection shows its own screen on top of this one.
  if (state_ == FAMILY_LIST || state_ == WIFI_SELECTION) return;

  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();
  const auto lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const auto centerY = (pageHeight - lineHeight) / 2;

  const Rect content = UITheme::getContentRect(renderer, true, false);

  if (state_ == LOADING_MANIFEST) {
    GUI.drawBodyText(renderer, content, centerY, tr(STR_LOADING_FONT_LIST));
  } else if (state_ == DOWNLOADING) {
    std::string statusText = std::string(tr(STR_DOWNLOADING)) + " " + downloadingFamilyName_ + " (" +
                             std::to_string(currentFileIndex_ + 1) + "/" + std::to_string(currentFileTotal_) + ")";
    // Over the bar, growing upwards.
    const auto status = GUI.fitBodyText(renderer, content, statusText.c_str(), 3 * lineHeight);
    GUI.drawFittedText(renderer, content, centerY - BodyText::heightOf(renderer, status), status);

    const int percent = fileTotal_ > 0 ? static_cast<int>(uint64_t{fileProgress_} * 100 / fileTotal_) : 0;

    int barY = centerY + metrics.verticalSpacing;
    GUI.drawProgressBar(
        renderer,
        Rect{metrics.contentSidePadding, barY, pageWidth - metrics.contentSidePadding * 2, metrics.progressBarHeight},
        percent, 100);
  } else if (state_ == COMPLETE) {
    const int below = GUI.drawBodyText(renderer, content, centerY,
                                       completed_ == Completed::Hyphenation ? tr(STR_HYPHENATION_INSTALLED)
                                       : completed_ == Completed::Language  ? tr(STR_LANGUAGE_INSTALLED)
                                       : completed_ == Completed::Update    ? tr(STR_UPDATE_COMPLETE)
                                                                            : tr(STR_FONT_INSTALLED),
                                       {.bold = true});
    if (completeNote_ != nullptr) {
      GUI.drawBodyText(renderer, content, below + metrics.verticalSpacing, completeNote_);
    }
  } else if (state_ == ERROR) {
    const int below =
        GUI.drawBodyText(renderer, content, centerY - lineHeight, tr(STR_FONT_INSTALL_FAILED), {.bold = true});
    if (!errorMessage_.empty()) {
      GUI.drawBodyText(renderer, content, below + metrics.verticalSpacing, errorMessage_.c_str());
    }
  }
}

void FontDownloadActivity::drawFooter() {
  if (state_ == FAMILY_LIST) {
    drawListHints();
    return;
  }
  // Wi-Fi selection and the manifest load take no presses.
  if (state_ == WIFI_SELECTION || state_ == LOADING_MANIFEST) return;

  const char* confirmLabel = "";
  if (state_ == ERROR) {
    const bool canResume = pendingErrorAction_ == PendingFontAction::Download && downloadingFamilyHasResumable_;
    confirmLabel = canResume ? tr(STR_RESUME) : tr(STR_RETRY);
  }
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirmLabel, "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
