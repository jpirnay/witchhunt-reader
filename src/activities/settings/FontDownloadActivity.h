#pragma once

#include <cstdint>
#include <string>

#include "FontInstaller.h"
#include "activities/UiListActivity.h"
#include "network/HttpDownloader.h"
#include "util/FontCatalog.h"
#include "util/FontCatalogFile.h"
#include "util/FontDownloadRules.h"

// Adapted from upstream crosspoint-reader's FontDownloadActivity
// (develop @ cdac66ffe, src/activities/settings/FontDownloadActivity.cpp).
// Only the family list's FreeInkUI skeleton is theirs. The list on the card, resume, the v1
// manifest, the delete prompt and the reboot on exit are ours; their groups, string arena,
// mandatory CRC and delete-on-abort are not taken.
class FontDownloadActivity final : public UiListActivity {
 public:
  // What an offer wants downloaded as soon as the list is loaded: a UI language pack by its code ("de"), a CJK
  // interface pack ("ChineseUI") and a reading font ("NotoSerifDevanagari") by their family's name, a hyphenation pack
  // by its language ("de"), or more than one, in that order. Or, for Check for updates, every installed language and
  // hyphenation pack with an update (`packUpdates`), as Update all takes them. Empty for the plain Font Manager.
  struct Wanted {
    char language[4] = {};
    char pack[3] = {};
    char interfacePack[FontInstaller::MAX_FAMILY_NAME_LEN + 1] = {};
    char font[FontInstaller::MAX_FAMILY_NAME_LEN + 1] = {};
    bool packUpdates = false;
  };
  // Where leaving leads: Home, for Home's offer; the open book (APP_STATE.openEpubPath), for a book's offer;
  // Settings, for the plain Font Manager and the offers made there (a picked interface language, Check for updates).
  // The C3s restart there; the PSRAM boards go there in this boot while the heap allows (leave(), onExit()).
  enum class ReturnTo : uint8_t { Home, Book, Settings };
  FontDownloadActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Wanted& wanted, ReturnTo returnTo);
  // The plain Font Manager, opened from Settings, where Back leads: also after a join backed out of, it used to
  // restart to Home.
  explicit FontDownloadActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : FontDownloadActivity(renderer, mappedInput, Wanted{}, ReturnTo::Settings) {}

  void onEnter() override;
  bool usesWifi() const override { return true; }
  void onExit() override;
  bool preventAutoSleep() override { return state_ == LOADING_MANIFEST || state_ == DOWNLOADING; }
  bool skipLoopDelay() override { return true; }

 private:
  enum State {
    WIFI_SELECTION,
    LOADING_MANIFEST,
    FAMILY_LIST,
    DOWNLOADING,
    COMPLETE,
    ERROR,
  };

  State state_ = WIFI_SELECTION;
  Wanted wanted_;  // downloaded once the list is loaded; consumed by its first use
  ReturnTo returnTo_ = ReturnTo::Home;
  FontInstaller fontInstaller_;

  // HTTP/TLS session shared across all files of a single downloadFamily()
  // call. Each family install pays the TLS handshake once (on its first
  // file); subsequent files reuse the open keep-alive connection.
  // NOT shared with the manifest fetch: that closes its TLS connection
  // before the manifest is read, so the reader has the heap to itself.
  HttpDownloader::Session httpSession_;

  std::string baseUrl_;
  // The manifest's families, on the card: here is one at a time, while it is downloaded or deleted, and rows_, the ones
  // on screen. In memory the list was one block, 20 KB for 126 families, that had to be freed for each download's TLS
  // session and found again, whole, beside the open one. hasResumableDownload: a __staging dir from an interrupted
  // download exists for this not-yet-installed family, and the next confirm resumes it rather than restarting.
  // The loop task writes it and changes a family's state; count() changes only while no list is shown.
  FontCatalogFile catalog_;
  // Filled by the render task as it draws the list. Dropped by the loop task under RenderLock.
  mutable FontCatalogRows rows_;

  enum class PendingFontAction {
    None,
    Download,
    Delete,
  };

  size_t currentFileIndex_ = 0;
  size_t currentFileTotal_ = 0;
  size_t fileProgress_ = 0;
  size_t fileTotal_ = 0;
  int downloadingFamilyIndex_ = 0;
  // Of the family being downloaded, for the render path: its name, and whether Retry resumes it. A
  // fixed buffer: a valid family name always fits, and it takes no heap.
  char downloadingFamilyName_[FontInstaller::MAX_FAMILY_NAME_LEN + 1] = {};
  bool downloadingFamilyHasResumable_ = false;
  PendingFontAction pendingErrorAction_ = PendingFontAction::None;
  std::string errorMessage_;
  // Shown under "Font installed!": why an installed family is not among the font choices. Points at a translation, so
  // it takes no heap. Set by an install, cleared when the next one starts (activateIndex, Retry), so a batch keeps
  // any family's note.
  const char* completeNote_ = nullptr;
  // What the last install was, for its screen: "Font installed!", "Hyphenation installed!", "Language installed!", or
  // "Update complete" for an Update all of more than one kind.
  enum class Completed : uint8_t { Font, Hyphenation, Language, Update };
  Completed completed_ = Completed::Font;
  bool cancelRequested_ = false;
  // A UI language pack was installed or deleted: the active language's strings are read again when this screen is
  // left without a restart (onExit()), as the restart read them at the next start.
  bool languagePacksChanged_ = false;
  // In downloadEach(): an install leaves the registry's discovery to its end, rather than scanning every font folder
  // again per family while TLS holds the heap.
  bool inBatch_ = false;
  bool batchInstalledFont_ = false;
  int previousActionCount_ = 0;
  // What the two action rows offer, counted as the list is written and kept up with each family's
  // state, and the rows' labels ("Download all (12.3 MB)"). Read by the render task: changed under RenderLock.
  FontDownloadRules::ListTotals totals_;
  char downloadAllLabel_[64] = {};
  char updateAllLabel_[64] = {};
  // A row's download size, formatted for the row being laid out: the list reads its strings before asking for the
  // next row (fui::ListProps::rowProvider), so one buffer is enough.
  mutable char rowSize_[16] = {};
  int lastProgressPercent_ = -1;
  unsigned long lastProgressUpdateMs_ = 0;

  // --- The family list (UiListActivity) ---
  // Back from the list leaves for returnTo_ (leave()), not the base's plain finish().
  void onBackButton() override { leave(); }
  int listCount() const override { return state_ == FAMILY_LIST ? listItemCount() : 0; }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  // Every state but the family list: COMPLETE and ERROR read their own events, the others none.
  bool handleCustomInput() override;
  // The header in every state, and the status screens' text outside the family list.
  void drawChrome() override;
  // The list's hint strips in the family list; Back and Retry/Resume on the status screens.
  void drawFooter() override;
  [[nodiscard]] const char* footerConfirmLabel() const override;
  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);

  // Back, and a join backed out of: to returnTo_. Every offer replaced its screen with this one (PackOffer::ask(),
  // OtaUpdateActivity::updatePacks()), which drops the stack, so a plain finish() would go Home; only the plain Font
  // Manager is pushed over Settings. The C3s finish() and restart to returnTo_ from onExit().
  void leave();
  void onWifiSelectionComplete(bool success);
  // Selects the rows of wanted_ and downloads what is not installed: the language pack, the families, then the
  // hyphenation pack, each once the one before is in place; or updates the packs, for Check for updates. Once.
  void downloadWanted();
  // Selects the row of the family at `index` and downloads it when it is not installed. True when it is installed
  // after.
  bool downloadRow(size_t index, FontCatalog& family);
  bool fetchAndParseManifest();
  // Downloads the family at `index` of the list, and notes there what became of it.
  void downloadFamily(size_t index);
  // The same for a family already read (FontCatalogFile::read() or find()).
  void downloadFamily(size_t index, FontCatalog& family);
  // Internal: the transfer and the install. Sets the state flags of `family`; the caller notes them in the list.
  void downloadFamilyImpl(FontCatalog& family);
  void downloadAll();
  // Every family FontDownloadRules::updateAllTakes() takes: the Update all row's, or `packsOnly` for Check for updates.
  void updateAll(bool packsOnly);
  // Downloads every family that `take` accepts, one after the other, until one fails or Back stops it (state_ and
  // cancelRequested_ say so), then has the registry discovered once if a font family was installed. Returns the kinds
  // among them, 0 for none.
  static constexpr uint8_t kFonts = 1 << 0;
  static constexpr uint8_t kLanguages = 1 << 1;
  static constexpr uint8_t kHyphenation = 1 << 2;
  uint8_t downloadEach(FontCatalogFile::Match take, const void* ctx);
  // The transfer's input pump: true once Back has been pressed, read as an event.
  bool backPressedDuringTransfer();

  // Reads the family at `index`. False, the screen in ERROR and `action` what Retry repeats, when the card or the heap
  // does not give it.
  bool readFamily(size_t index, FontCatalog& family, PendingFontAction action);
  // Notes the state flags of `family` in the list. `others` are the totals without it, from before they changed.
  void noteFamily(size_t index, const FontCatalog& family, const FontDownloadRules::ListTotals& others);
  // ERROR, with what Retry repeats for downloadingFamilyIndex_ (None: Retry goes back to the list).
  void showError(PendingFontAction action, std::string message);
  static const char* messageFor(FontCatalogFile::ReadStatus status);
  bool hasDownloadCandidates() const { return totals_.downloads > 0; }
  bool hasUpdateCandidates() const { return totals_.updates > 0; }
  int actionCount() const { return (hasDownloadCandidates() ? 1 : 0) + (hasUpdateCandidates() ? 1 : 0); }
  bool isDownloadAllRow(const int row) const { return hasDownloadCandidates() && row == 0; }
  bool isUpdateAllRow(const int row) const { return hasUpdateCandidates() && row == (hasDownloadCandidates() ? 1 : 0); }
  // The family a list row shows; -1 for an action row or a row past the list.
  int familyIndexFromList(const int listIndex) const {
    const int familyIndex = listIndex - actionCount();
    return familyIndex >= 0 && familyIndex < static_cast<int>(catalog_.count()) ? familyIndex : -1;
  }
  int listItemCount() const { return catalog_.count() == 0 ? 0 : static_cast<int>(catalog_.count()) + actionCount(); }
  // Formats the action rows' labels from totals_. Under RenderLock.
  void formatActionRows();
  // Loop task only: moves the selection through the nav when the action rows come or go.
  void syncSelectedIndexForNewActionCount();

  void promptDeleteFamily(size_t index, const FontCatalog& family);
  void deleteFamilyAtIndex(size_t index);

  static void formatSize(size_t bytes, char* out, size_t outSize);
};
