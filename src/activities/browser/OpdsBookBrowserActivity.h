#pragma once
#include <OpdsEntry.h>
#include <TlsPolicy.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

#include "../Activity.h"
#include "../ListController.h"
#include "OpdsBackTo.h"
#include "OpdsServerStore.h"
#include "network/HttpDownloader.h"
#include "network/LcpClient.h"
#include "util/OpdsEntryList.h"
#include "util/OpdsLoan.h"
#include "util/OpdsWayBack.h"

/**
 * Activity for browsing and downloading books from an OPDS server, OPDS 1.x (Atom) or 2.0 (JSON).
 * Supports navigation through catalog hierarchy and downloading EPUBs.
 */
class OpdsBookBrowserActivity final : public Activity {
 public:
  enum class BrowserState {
    CHECK_WIFI,
    WIFI_SELECTION,
    LOADING,
    BROWSING,
    BOOK_DETAIL,
    FORMAT_SELECTION,
    DOWNLOADING,
    ERROR,
    SEARCH_INPUT
  };

  explicit OpdsBookBrowserActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, OpdsServer server,
                                   OpdsBackTo backTo, std::string initialQuery = {})
      : Activity("OpdsBookBrowser", renderer, mappedInput),
        server(std::move(server)),
        backTo(backTo),
        initialQuery_(std::move(initialQuery)) {}

  void onEnter() override;
  bool usesWifi() const override { return true; }
  void onExit() override;
  // Tap on a row -> move the selection there; ActivityManager synthesizes Confirm. Serves
  // BOTH of this screen's lists (the entry list and the format picker), keyed on state.
  ListRowTap::Result selectListRow(int index) override;
  // A swipe pages whichever list is on screen; it never reaches Left/Right (Search and Info).
  bool pageList(ListPageDirection direction) override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  BrowserState state = BrowserState::LOADING;
  OpdsEntryList entries;  // the page on screen
  OpdsWayBack wayBack;    // to the pages before it
  std::string currentPath;
  bool backFromLoading = false;  // Back came while a page arrived: loop() goes back
  bool errorOverList = false;    // the error on screen stands over `entries`: Back returns to them
  std::string searchTemplate;
  bool memoryTrimmed = false;
  bool coverAvailable = false;
  std::atomic<int> selectorIndex{0};
  int selectedBookIndex = -1;
  std::atomic<int> formatSelectorIndex{0};
  std::vector<std::string> formatSelectionLabels;
  std::string errorMessage;
  std::string statusMessage;
  size_t downloadProgress = 0;
  size_t downloadTotal = 0;
  // "Format not supported" over the list or the book detail, after Confirm on a book the catalog
  // offers only in formats the reader cannot open. The next press, tap or swipe only takes it down.
  bool formatNotice = false;

  OpdsServer server;  // Copied at construction — safe even if the store changes during browsing
  OpdsBackTo backTo;
  // Set by leave() on its way to File Transfer, so onExit()'s reboot lands there and not on Home.
  bool leavingToFileTransfer = false;
  // The search the browser was opened for (an author's other books): loop() starts it once a page has named the
  // template for it.
  std::string initialQuery_;
  bool initialSearchReady() const { return !initialQuery_.empty() && !searchTemplate.empty(); }

  void drawFormatNotice() const;
  // The TLS policy of every request to this catalog (see the definition).
  crosspoint::TlsPolicy catalogTlsPolicy() const;
  struct CatalogLogin {
    std::string username;
    std::string password;
  };
  // The catalog's login for a request to url: empty unless url is on the catalog's own origin.
  CatalogLogin loginFor(const std::string& url) const;
  void dismissFormatNotice();

  void checkAndConnectWifi();
  void launchWifiSelection();
  void onWifiSelectionComplete(bool connected);
  // The page at currentPath, under "Loading".
  void loadFeed();
  void fetchFeed(const std::string& path);
  void navigateTo(const std::string& address);
  void navigateBack();
  // Back from the top of the catalog: to backTo.
  void leave();
  // For work that holds loop(): whether Back was pressed, or its label tapped, since the last look.
  bool backAsked();
  void downloadBook(const OpdsEntry& book, const OpdsAcquisitionLink& acquisition);
  // A download's progress callback: zeroes the bar, redraws it every 3 s, and stops the download when Back is
  // pressed.
  HttpDownloader::ProgressCallback downloadProgressCallback();
  void downloadCoverSidecar(const std::string& imageHref, const std::string& bookPath);

  // A library loan between its download and its unlock (network/LcpClient.h).
  struct PendingLoan {
    OpdsLoan file;          // the encrypted EPUB, and the earlier loan of it that stays until this one opens
    std::string license;    // as the catalog sent it: the unlock passes it on whole
    std::string provider;   // the library, whose passphrase LcpStore remembers
    std::string hint;       // the library's prompt for that passphrase
    std::string imageHref;  // the cover, fetched once the loan opens
  };
  PendingLoan pendingLoan;
  // The license at licenseUrl, fulfilled by the LCP service into the encrypted EPUB at bookPath.
  HttpDownloader::DownloadError fulfilLoan(const std::string& licenseUrl, const std::string& bookPath);
  void unlockLoan();
  // The loan was not unlocked: what stays of it (dropOpdsLoan()). False when there was none or it went.
  bool dropPendingLoan(bool neverOpens);
  LcpClient::Unlock requestUnlock(const std::string& userKeyHex);
  void promptLoanPassphrase(bool retry);
  void finishLoan(LcpClient::Unlock result);
  void chooseBookFormat(const OpdsEntry& book);
  void fetchOsdTemplate(const std::string& osdUrl);
  void launchSearch();
  void performSearch(const std::string& query);
  void fetchCoverForEntry(const OpdsEntry& entry);
  bool preventAutoSleep() override;

  int catalogRowsPerPage() const;
  // Rows per page as the last render drew them. Paging runs on the loop task, where the renderer's
  // orientation can be mid-flip to Portrait for a hint strip, so input reads what render published.
  std::atomic<int> catalogPageRows{1};
  std::atomic<int> formatPageRows{1};
  // The top row of the page the last render drew, published for listWindow().
  std::atomic<int> catalogTop{0};
  std::atomic<int> formatTop{0};
  void showBookDetail(const OpdsEntry& entry);
  // What render() reads changes under the RenderLock, a state together with what it draws: the render task takes turns
  // with this one, and a frame on its way would draw from a text or a list being changed.
  void showList();  // the page of the catalog, the format picker closed
  void showError(const char* message, bool overList = false);
  // The caller asks for the frame: at once, or waiting for it.
  void setStatus(BrowserState next, const std::string& message);

  // Short Left/Right on the catalog: Search where the feed offers one, Info on a book, and never a
  // step (an action that does not apply leaves its side doing nothing). The format picker keeps
  // the default pair.
  static constexpr ListDeclaration kCatalogDeclaration{{true, StrId::STR_SEARCH}, {true, StrId::STR_INFO}};
  static constexpr ListDeclaration kFormatDeclaration{};

  struct CatalogHost final : ListHost {
    explicit CatalogHost(OpdsBookBrowserActivity& browser) : browser(browser) {}
    int listCount() const override;
    ListWindow listWindow() const override;
    bool listPagesAligned() const override { return true; }
    int listSelected() const override;
    void listSelect(int row) override;
    bool listActionAvailable(ListGrammar::Side side, int row) const override;
    void onListActivate(int row, bool longPress) override;
    void onListBack() override;
    void onListHome() override;
    void onListAction(ListGrammar::Side side, int row) override;
    OpdsBookBrowserActivity& browser;
  };

  struct FormatHost final : ListHost {
    explicit FormatHost(OpdsBookBrowserActivity& browser) : browser(browser) {}
    int listCount() const override;
    ListWindow listWindow() const override;
    bool listPagesAligned() const override { return true; }
    int listSelected() const override;
    void listSelect(int row) override;
    void onListActivate(int row, bool longPress) override;
    void onListBack() override;
    void onListHome() override;
    OpdsBookBrowserActivity& browser;
  };

  // Each controller below holds a reference to its host.
  CatalogHost catalogHost{*this};
  FormatHost formatHost{*this};
  ListController catalogList{mappedInput, buttonEvents, catalogHost, kCatalogDeclaration};
  ListController formatList{mappedInput, buttonEvents, formatHost, kFormatDeclaration};
};
