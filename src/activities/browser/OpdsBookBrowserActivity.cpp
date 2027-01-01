#include "OpdsBookBrowserActivity.h"

#include <BookKey.h>
#include <Epub.h>
#include <FreePath.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <I18n.h>
#include <JpegToBmpConverter.h>
#include <LcpLicense.h>
#include <LcpService.h>
#include <Logging.h>
#include <Memory.h>
#include <OpdsAcquisition.h>
#include <OpdsFeedParser.h>
#include <OpdsSearchTemplate.h>
#include <OpenSearchDescription.h>
#include <WiFi.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>

#include "BookCacheReset.h"
#include "CrossPointSettings.h"
#include "LcpStore.h"
#include "MappedInputManager.h"
#include "OpdsFormatLabel.h"
#include "SilentRestart.h"
#include "activities/NetworkMemoryTrim.h"
#include "activities/network/NetworkMode.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "components/themes/ButtonHintStrip.h"
#include "components/themes/ListTouchBand.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "network/LcpClient.h"
#include "network/WifiSessionEnd.h"
#include "util/OpdsFilename.h"
#include "util/OpdsLoginScope.h"
#include "util/OpdsOlderCopy.h"
#include "util/OpdsScratch.h"
#include "util/StringUtils.h"
#include "util/UrlUtils.h"

namespace {
// The catalog draws CATALOG_ROW_HEIGHT rows from the top of the body below the header
// (UITheme::getBodyRect) down to its foot; catalogRowsPerPage() turns that into the page both the
// render and paging use.
constexpr int CATALOG_ROW_HEIGHT = 30;
constexpr int FORMAT_ITEM_HEIGHT = 30;
constexpr int FORMAT_LIST_TOP_OFFSET = 20;
constexpr int FORMAT_LIST_BOTTOM_PADDING = 20;

int formatItemsPerPage(const Rect& body) {
  const int midY = body.y + body.height / 2;
  const int listTop = midY + FORMAT_LIST_TOP_OFFSET;
  const int listBottom = body.y + body.height - FORMAT_LIST_BOTTOM_PADDING;
  const int rawAvailableHeight = listBottom - listTop;
  const int availableHeight = rawAvailableHeight > FORMAT_ITEM_HEIGHT ? rawAvailableHeight : FORMAT_ITEM_HEIGHT;
  const int itemsPerPage = availableHeight / FORMAT_ITEM_HEIGHT;
  return itemsPerPage > 0 ? itemsPerPage : 1;
}

// A tap or a swipe anywhere on the screen. One that is found is taken whole: the rest of its contact
// reaches nothing that runs after the activity's loop() (ActivityManager's list, light-panel and
// hint-strip dispatch).
bool takeTapOrSwipe(const MappedInputManager& input) {
  int x = 0;
  int y = 0;
  if (!input.wasScreenTapped(x, y) && input.wasSwipe() == MappedInputManager::SwipeDir::None) return false;
  input.suppressTouchContact();
  return true;
}

// A feed's relative links are relative to the feed (RFC 3986 5.2), not to the catalog's first URL:
// a feed in another folder names its siblings as "next.json". Made absolute before the entry is
// cached, so every later use (open, download, cover) has the right one.
void resolveEntryLinks(OpdsEntry& entry, const std::string& feedUrl) {
  const auto resolve = [&feedUrl](std::string& href) {
    if (!href.empty()) href = UrlUtils::buildUrl(feedUrl, href);
  };
  resolve(entry.href);
  resolve(entry.imageHref);
  for (auto& link : entry.acquisitionLinks) resolve(link.href);
}
}  // namespace

void OpdsBookBrowserActivity::onEnter() {
  Activity::onEnter();

  state = BrowserState::CHECK_WIFI;
  entries.clear();
  OpdsScratch::prepare();
  wayBack.clear();
  backFromLoading = false;
  currentPath = "";  // Root path - user provides full URL in settings
  searchTemplate.clear();
  selectorIndex = 0;
  selectedBookIndex = -1;
  formatSelectorIndex = 0;
  formatSelectionLabels.clear();
  memoryTrimmed = false;
  errorMessage.clear();
  statusMessage = tr(STR_CHECKING_WIFI);
  requestUpdate();

  // The root page of an earlier visit opens at once, without a network round-trip: Wi-Fi connects at the first step
  // from it. Not where a search waits and the kept page names none: its description may have failed to load that day.
  if (OpdsRootPage::open(server.url, entries, searchTemplate) && (initialQuery_.empty() || initialSearchReady())) {
    LOG_DBG("OPDS", "Root page from the card: %u entries", static_cast<unsigned>(entries.size()));
    if (initialSearchReady()) return;  // loop() starts it
    state = BrowserState::BROWSING;
    requestUpdate();
    return;
  }

  checkAndConnectWifi();
}

void OpdsBookBrowserActivity::onExit() {
  Activity::onExit();

  entries.clear();
  formatSelectionLabels.clear();
  // Before the restart below, which does not return where it happens. Every way out ends here: Back
  // to the server list or File Transfer, Home, sleep, and a browser buried under a child when the
  // stack is replaced (ActivityManager calls onExit() on those too).
  OpdsScratch::clear();
  // Left at the passphrase, by sleep for one: as cancelled there.
  dropPendingLoan(false);

  if (WiFi.getMode() != WIFI_MODE_NULL) {
    // Where the heap allows (the PSRAM boards), the navigation leave() queued runs in this boot.
    if (wifi_session::end("OPDS") == wifi_session::Exit::CarryOn) return;
    if (leavingToFileTransfer) {
      silentRestartToFileTransferOpds();
    } else {
      silentRestart();
    }
  }
}

void OpdsBookBrowserActivity::loop() {
  if (state == BrowserState::WIFI_SELECTION || state == BrowserState::SEARCH_INPUT) {
    return;
  }

  if (std::exchange(backFromLoading, false)) {
    navigateBack();
    return;
  }

  if (initialSearchReady()) {
    // Taken out first: the page of results names a template too, and would start the search anew.
    const std::string query = std::exchange(initialQuery_, {});
    performSearch(query);
    return;
  }

  if (formatNotice && (state == BrowserState::BROWSING || state == BrowserState::BOOK_DETAIL)) {
    // The next press, tap or swipe only takes the notice down. It would act on the screen below
    // otherwise, and Back there leaves the feed, which is the place in the catalog this notice exists
    // to keep. Touch is read here, ahead of ActivityManager's list dispatch, for both screens: that
    // dispatch reaches only a screen that recorded rows, and the book detail records none.
    ButtonEventManager::ButtonEvent event;
    if (buttonEvents.consumeEvent(event) || takeTapOrSwipe(mappedInput)) dismissFormatNotice();
    return;
  }
  formatNotice = false;  // the screen it stood over is gone

  if (state == BrowserState::BROWSING) {
    catalogList.update();
    return;
  }

  if (state == BrowserState::FORMAT_SELECTION) {
    formatList.update();
    return;
  }

  // The states below are not lists, but they read button events too, never levels: every press is
  // also queued as an event, and a list reads that queue once it is back on screen, so a press read
  // here by level would be handled a second time there.
  ButtonEventManager::ButtonEvent event;
  while (buttonEvents.consumeEvent(event)) {
    const auto button = event.button;
    if (state == BrowserState::ERROR) {
      if (button == MappedInputManager::Button::Confirm) {
        checkAndConnectWifi();
        return;
      }
      if (button == MappedInputManager::Button::Back) {
        errorOverList ? showList() : navigateBack();
        return;
      }
    } else if (state == BrowserState::CHECK_WIFI || state == BrowserState::LOADING) {
      if (button == MappedInputManager::Button::Back) {
        state == BrowserState::CHECK_WIFI ? leave() : navigateBack();
        return;
      }
    } else if (state == BrowserState::BOOK_DETAIL) {
      if (button == MappedInputManager::Button::Back ||
          MappedInputManager::isDirection(button, MappedInputManager::Direction::Right)) {
        showList();
        return;
      }
      if (button == MappedInputManager::Button::Confirm) {
        const auto entry = entries.at(selectorIndex);
        // A book the reader cannot open keeps its detail screen under the notice.
        if (!entry.acquisitionLinks.empty()) showList();
        chooseBookFormat(entry);
        return;
      }
    }
    // DOWNLOADING never has presses to read here: the download runs inside loop(), reads Back by level
    // to abort, and drains the queue when it returns.
  }
}

// A catalog list is something you READ, so it has to be allowed to sleep like any
// other list. Only the states with work in flight hold the device awake.
// WIFI_SELECTION and SEARCH_INPUT are the two states where a child activity owns
// the screen and therefore owns its own override; they stay true here to cover the
// gap either side of the handover, when this activity is still the current one.
bool OpdsBookBrowserActivity::preventAutoSleep() {
  switch (state) {
    case BrowserState::CHECK_WIFI:
    case BrowserState::WIFI_SELECTION:
    case BrowserState::LOADING:
    case BrowserState::DOWNLOADING:
    case BrowserState::SEARCH_INPUT:
      return true;
    case BrowserState::BROWSING:
    case BrowserState::BOOK_DETAIL:
    case BrowserState::FORMAT_SELECTION:
    case BrowserState::ERROR:
      return false;
  }
  return false;
}

int OpdsBookBrowserActivity::catalogRowsPerPage() const {
  const int rows = UITheme::getBodyRect(renderer, true, true).height / CATALOG_ROW_HEIGHT;
  return std::max(1, std::min(rows, ListTouchBand::kMaxRows));
}

void OpdsBookBrowserActivity::showBookDetail(const OpdsEntry& entry) {
  setStatus(BrowserState::LOADING, tr(STR_LOADING));
  requestUpdateAndWait();
  fetchCoverForEntry(entry);
  state = BrowserState::BOOK_DETAIL;
  requestUpdate();
}

void OpdsBookBrowserActivity::showList() {
  {
    RenderLock lock(*this);
    state = BrowserState::BROWSING;
    selectedBookIndex = -1;
    formatSelectionLabels.clear();
  }
  requestUpdate();
}

void OpdsBookBrowserActivity::showError(const char* message, const bool overList) {
  errorOverList = overList;
  {
    RenderLock lock(*this);
    state = BrowserState::ERROR;
    errorMessage = message;
    selectedBookIndex = -1;
    formatSelectionLabels.clear();
  }
  requestUpdate();
}

void OpdsBookBrowserActivity::setStatus(const BrowserState next, const std::string& message) {
  RenderLock lock(*this);
  state = next;
  statusMessage = message;
  downloadProgress = 0;
  downloadTotal = 0;
}

int OpdsBookBrowserActivity::CatalogHost::listCount() const { return static_cast<int>(browser.entries.size()); }

ListWindow OpdsBookBrowserActivity::CatalogHost::listWindow() const {
  ListWindow window;
  window.top = browser.catalogTop.load();
  window.drawn = browser.catalogPageRows.load();
  return window;
}

int OpdsBookBrowserActivity::CatalogHost::listSelected() const { return browser.selectorIndex; }

void OpdsBookBrowserActivity::CatalogHost::listSelect(const int row) {
  browser.selectorIndex = row;
  browser.requestUpdate();
}

bool OpdsBookBrowserActivity::CatalogHost::listActionAvailable(const ListGrammar::Side side, const int row) const {
  if (side == ListGrammar::Side::Left) return !browser.searchTemplate.empty();
  // Bounds first: an empty feed has no entry to read.
  return row >= 0 && row < listCount() && browser.entries.at(row).type == OpdsEntryType::BOOK;
}

void OpdsBookBrowserActivity::CatalogHost::onListActivate(const int row, bool /*longPress*/) {
  if (row < 0 || row >= listCount()) return;
  const auto entry = browser.entries.at(row);
  if (entry.href.empty()) {  // every entry leads somewhere: the card did not give this one
    browser.showError(tr(STR_SD_CARD_ERROR), /*overList=*/true);
    return;
  }
  entry.type == OpdsEntryType::BOOK ? browser.chooseBookFormat(entry) : browser.navigateTo(entry.href);
}

void OpdsBookBrowserActivity::CatalogHost::onListBack() { browser.navigateBack(); }

void OpdsBookBrowserActivity::CatalogHost::onListHome() { browser.onGoHome(); }

void OpdsBookBrowserActivity::CatalogHost::onListAction(const ListGrammar::Side side, const int row) {
  if (side == ListGrammar::Side::Left) {
    browser.launchSearch();
    return;
  }
  browser.showBookDetail(browser.entries.at(row));
}

int OpdsBookBrowserActivity::FormatHost::listCount() const {
  return static_cast<int>(browser.formatSelectionLabels.size());
}

ListWindow OpdsBookBrowserActivity::FormatHost::listWindow() const {
  ListWindow window;
  window.top = browser.formatTop.load();
  window.drawn = browser.formatPageRows.load();
  return window;
}

int OpdsBookBrowserActivity::FormatHost::listSelected() const { return browser.formatSelectorIndex; }

void OpdsBookBrowserActivity::FormatHost::listSelect(const int row) {
  browser.formatSelectorIndex = row;
  browser.requestUpdate();
}

void OpdsBookBrowserActivity::FormatHost::onListActivate(const int row, bool /*longPress*/) {
  const auto entry = browser.entries.at(browser.selectedBookIndex);
  if (row < 0) return;
  if (row >= static_cast<int>(entry.acquisitionLinks.size())) {  // the card did not give the entry
    browser.showError(tr(STR_SD_CARD_ERROR), /*overList=*/true);
    return;
  }
  browser.downloadBook(entry, entry.acquisitionLinks[row]);
}

void OpdsBookBrowserActivity::FormatHost::onListBack() { browser.showList(); }

void OpdsBookBrowserActivity::FormatHost::onListHome() { browser.onGoHome(); }

void OpdsBookBrowserActivity::render(RenderLock&&) {
  renderer.clearScreen();

  // The two lists, the catalog and the format picker, label their side buttons; every other state
  // uses Back and Confirm alone, so it keeps the full width.
  const bool showsList = state == BrowserState::BROWSING || state == BrowserState::FORMAT_SELECTION;
  // Every state draws below the theme header, so nothing here sits at a y of its own: a constant
  // one ends up inside the header once the header outgrows it (Lyra, a larger UI font).
  const Rect body = UITheme::getBodyRect(renderer, true, showsList);
  const int midY = body.y + body.height / 2;

  // Show server name in header if available, otherwise generic title
  const char* headerTitle = server.name.empty() ? tr(STR_OPDS_BROWSER) : server.name.c_str();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, true, showsList), headerTitle);

  if (state == BrowserState::CHECK_WIFI) {
    GUI.drawBodyText(renderer, body, midY, statusMessage.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == BrowserState::LOADING) {
    GUI.drawBodyText(renderer, body, midY, statusMessage.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == BrowserState::ERROR) {
    const int below = GUI.drawBodyText(renderer, body, midY - 20, tr(STR_ERROR_MSG));
    GUI.drawBodyText(renderer, body, std::max(midY + 10, below), errorMessage.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_RETRY), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == BrowserState::DOWNLOADING) {
    renderer.drawCenteredText(UI_10_FONT_ID, midY - 40, tr(STR_DOWNLOADING));
    // Trim long titles to keep them within the content bounds.
    auto title = renderer.truncatedText(UI_10_FONT_ID, statusMessage.c_str(), body.width - 40);
    renderer.drawCenteredText(UI_10_FONT_ID, midY - 10, title.c_str());
    if (downloadTotal > 0) {
      const int barWidth = body.width - 100;
      constexpr int barHeight = 20;
      const int barX = body.x + 50;
      const int barY = midY + 20;
      GUI.drawProgressBar(renderer, Rect{barX, barY, barWidth, barHeight}, downloadProgress, downloadTotal);
    }
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == BrowserState::FORMAT_SELECTION) {
    const auto entry = entries.at(selectedBookIndex);
    auto title = renderer.truncatedText(UI_10_FONT_ID, entry.title.c_str(), body.width - 40);
    renderer.drawCenteredText(UI_10_FONT_ID, midY - 40, title.c_str(), true, EpdFontFamily::BOLD);
    if (!entry.author.empty()) {
      auto author = renderer.truncatedText(UI_10_FONT_ID, entry.author.c_str(), body.width - 40);
      renderer.drawCenteredText(UI_10_FONT_ID, midY - 10, author.c_str());
    }

    const int listTop = midY + 20;
    const int itemsPerPage = formatItemsPerPage(body);
    formatPageRows.store(itemsPerPage);
    const int selected = formatSelectorIndex;  // one for the frame: a press may move it meanwhile
    const int pageStartIndex = selected / itemsPerPage * itemsPerPage;
    formatTop.store(pageStartIndex);
    // Format rows published for touch. This screen has TWO lists in two different states, and
    // only one is on screen at a time; the recorders are cleared at the top of each render pass,
    // so whichever state painted last is the only one a tap can reach.
    ListTouchBand::recordUniformRows(
        body.x, body.width - 1, listTop - 2, FORMAT_ITEM_HEIGHT, pageStartIndex,
        std::min(itemsPerPage, static_cast<int>(entry.acquisitionLinks.size()) - pageStartIndex));
    renderer.fillRect(body.x, listTop + (selected - pageStartIndex) * FORMAT_ITEM_HEIGHT - 2, body.width - 1,
                      FORMAT_ITEM_HEIGHT);
    for (int i = pageStartIndex;
         i < static_cast<int>(entry.acquisitionLinks.size()) && i < pageStartIndex + itemsPerPage; i++) {
      const char* label = i < static_cast<int>(formatSelectionLabels.size()) ? formatSelectionLabels[i].c_str() : "";
      auto item = renderer.truncatedText(UI_10_FONT_ID, label, body.width - 40);
      renderer.drawText(UI_10_FONT_ID, body.x + 20, listTop + (i - pageStartIndex) * FORMAT_ITEM_HEIGHT, item.c_str(),
                        i != selected);
    }

    formatList.drawHints(renderer, tr(STR_BACK), tr(STR_DOWNLOAD));
    renderer.displayBuffer();
    return;
  }

  if (state == BrowserState::BOOK_DETAIL) {
    const auto entry = entries.at(selectorIndex);
    const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
    const int fmtY = body.y + body.height - lineH - 4;

    // Cover: draw on the left if available
    int coverColW = 0;
    if (coverAvailable) {
      HalFile bmpFile;
      if (Storage.openFileForRead("OPDS", OpdsScratch::kCoverBmp, bmpFile)) {
        Bitmap bmp(bmpFile);
        if (bmp.parseHeaders() == BmpReaderError::Ok && bmp.getWidth() > 0 && bmp.getHeight() > 0) {
          const int coverAreaH = fmtY - body.y - 4;
          int coverH = std::min(bmp.getHeight(), coverAreaH);
          int coverW = bmp.getWidth() * coverH / bmp.getHeight();
          if (coverW > body.width / 3) {
            coverW = body.width / 3;
            coverH = bmp.getHeight() * coverW / bmp.getWidth();
          }
          renderer.drawBitmap(bmp, body.x, body.y, coverW, coverH);
          coverColW = coverW + 6;
        }
        bmpFile.close();
      }
    }

    // Text column (right of cover, or full width)
    const int textX = body.x + coverColW + 10;
    const int textW = body.width - coverColW - 20;
    int y = body.y;

    auto title = renderer.truncatedText(UI_10_FONT_ID, entry.title.c_str(), textW, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, textX, y, title.c_str(), true, EpdFontFamily::BOLD);
    y += lineH + 2;

    if (!entry.author.empty()) {
      auto author = renderer.truncatedText(UI_10_FONT_ID, entry.author.c_str(), textW);
      renderer.drawText(UI_10_FONT_ID, textX, y, author.c_str());
      y += lineH + 2;
    }

    renderer.drawLine(body.x + coverColW, y, body.x + body.width - 1, y);
    y += 5;

    if (!entry.summary.empty()) {
      const int maxLines = (fmtY - 8 - y) / lineH;
      if (maxLines > 0) {
        const auto lines = renderer.wrappedText(UI_10_FONT_ID, entry.summary.c_str(), textW, maxLines);
        for (const auto& line : lines) {
          renderer.drawText(UI_10_FONT_ID, textX, y, line.c_str());
          y += lineH;
        }
      }
    }

    if (!entry.acquisitionLinks.empty()) {
      std::string fmts;
      for (const auto& link : entry.acquisitionLinks) {
        if (!fmts.empty()) fmts += " · ";
        fmts += link.formatKey;
      }
      auto fmtsStr = renderer.truncatedText(UI_10_FONT_ID, fmts.c_str(), body.width - 20);
      renderer.drawCenteredText(UI_10_FONT_ID, fmtY, fmtsStr.c_str());
    } else {
      // Offered only in formats the reader cannot open (see OpdsEntry::acquisitionLinks).
      GUI.drawBodyText(renderer, body, fmtY, tr(STR_FORMAT_NOT_SUPPORTED));
    }

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_DOWNLOAD), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    drawFormatNotice();
    renderer.displayBuffer();
    return;
  }

  // Browsing state. The selected entry's type decides the Confirm label; the Left/Right labels
  // come from the catalog's declaration (Search / Info, or the page glyph alone).
  const int selected = selectorIndex;  // one for the frame: a press may move it meanwhile
  OpdsEntryList::Reader page(entries);
  const bool selectedIsBook = !entries.empty() && page.at(selected).type == OpdsEntryType::BOOK;
  catalogList.drawHints(renderer, tr(STR_BACK), selectedIsBook ? tr(STR_DOWNLOAD) : tr(STR_OPEN));

  if (entries.empty()) {
    GUI.drawBodyText(renderer, body, midY, tr(STR_NO_ENTRIES));
    renderer.displayBuffer();
    return;
  }

  const int rowsPerPage = catalogRowsPerPage();
  catalogPageRows.store(rowsPerPage);
  const auto pageStartIndex = selected / rowsPerPage * rowsPerPage;
  catalogTop.store(pageStartIndex);
  // Entry rows published for touch, from the same top as the fill below, which is where the row
  // visibly is.
  ListTouchBand::recordUniformRows(body.x, body.width - 1, body.y - 2, CATALOG_ROW_HEIGHT, pageStartIndex,
                                   std::min<int>(rowsPerPage, static_cast<int>(entries.size()) - pageStartIndex));
  renderer.fillRect(body.x, body.y + (selected % rowsPerPage) * CATALOG_ROW_HEIGHT - 2, body.width - 1,
                    CATALOG_ROW_HEIGHT);

  for (size_t i = pageStartIndex; i < entries.size() && i < static_cast<size_t>(pageStartIndex + rowsPerPage); i++) {
    const auto entry = page.at(i);

    // Format display text with type indicator
    std::string displayText;
    if (entry.type == OpdsEntryType::NAVIGATION) {
      displayText = "> " + entry.title;  // Folder/navigation indicator
    } else {
      // Book: "Title - Author" or just "Title"; a book in formats the reader cannot open says so in
      // place of the author (the detail screen still shows both). From witchling-reader 111f6ecc.
      displayText = entry.title;
      if (entry.acquisitionLinks.empty()) {
        displayText += " - ";
        displayText += tr(STR_FORMAT_NOT_SUPPORTED);
      } else if (!entry.author.empty()) {
        displayText += " - " + entry.author;
      }
    }

    auto item = renderer.truncatedText(UI_10_FONT_ID, displayText.c_str(), body.width - 40);
    renderer.drawText(UI_10_FONT_ID, body.x + 20, body.y + (i % rowsPerPage) * CATALOG_ROW_HEIGHT, item.c_str(),
                      i != static_cast<size_t>(selected));
  }

  drawFormatNotice();
  renderer.displayBuffer();
}

crosspoint::TlsPolicy OpdsBookBrowserActivity::catalogTlsPolicy() const {
  // A catalog without a login is public: its feeds, covers and books carry nothing secret, so a
  // certificate the curated roots cannot verify is passed (and logged) rather than the catalog
  // left unreachable. One with a username or a password is always verified; HttpDownloader checks
  // the credentials again (crosspoint::planTls()). The user's skip setting reaches both alike.
  return server.username.empty() && server.password.empty() ? HttpDownloader::TlsPolicy::VerifiedThenUnverified
                                                            : HttpDownloader::TlsPolicy::Verified;
}

OpdsBookBrowserActivity::CatalogLogin OpdsBookBrowserActivity::loginFor(const std::string& url) const {
  // A feed's links may name any host (a CDN, a mirror, a feed someone else wrote), and the login is
  // the catalog's: it goes only to the origin of the catalog's own URL.
  if (OpdsLoginScope::reaches(server.url, url)) {
    return {server.username, server.password};
  }
  if (!server.username.empty() || !server.password.empty()) {
    LOG_DBG("OPDS", "Not the catalog's origin, sent without its login: %s", url.c_str());
  }
  return {};
}

void OpdsBookBrowserActivity::drawFormatNotice() const {
  // On top of the frame this render composed, which its own displayBuffer() then ships: neither
  // ship here nor re-seed from the displayed frame (see PopupShip::Caller).
  if (formatNotice)
    GUI.drawPopup(renderer, tr(STR_FORMAT_NOT_SUPPORTED), /*overlayDisplayedFrame=*/false, PopupShip::Caller);
}

void OpdsBookBrowserActivity::dismissFormatNotice() {
  formatNotice = false;
  buttonEvents.drain();  // the rest of that press (a list hears Up/Down under two names)
  requestUpdate();
}

void OpdsBookBrowserActivity::fetchFeed(const std::string& path) {
  if (server.url.empty()) {
    showError(tr(STR_NO_SERVER_URL));
    return;
  }

  // Trim memory once per session before the first TLS connection, regardless of
  // whether we arrived here via the WiFi-first path or directly from a cache hit.
  if (!memoryTrimmed) {
    trimMemoryForNetworkSession(renderer, "OPDS");
    memoryTrimmed = true;
  }

  // Root feed: path is empty (first open or back-to-root navigation).
  const bool isRootFeed = path.empty();

  const std::string url = UrlUtils::buildUrl(server.url, path);
  LOG_DBG("OPDS", "Fetching: %s", url.c_str());

  // Nothing draws the list from here on: the screen is on "Loading" (loadFeed()).
  const auto fail = [this](const char* message) {
    entries.clear();
    Storage.remove(OpdsScratch::kFeed);
    showError(message);
  };

  // Stage the feed body to SD first so wolfSSL/TLS buffers are freed before OpdsFeedParser and
  // OpdsEntryList allocate on the C3 heap, and so downloadToFile() can use Range chunks on tight
  // heaps and report the final post-redirect URL for resolving relative links.
  std::string finalUrl;
  {
    const CatalogLogin login = loginFor(url);
    const HttpDownloader::DownloadError fetched = HttpDownloader::downloadToFile(
        url, OpdsScratch::kFeed,
        [this](unsigned int, unsigned int) {
          backFromLoading = backFromLoading || backAsked();
          return !backFromLoading;
        },
        login.username, login.password, catalogTlsPolicy(), {}, {}, nullptr, &finalUrl);
    if (backFromLoading || fetched == HttpDownloader::ABORTED) {
      // loop() goes back, under "Loading" as it stands. The press is answered with that.
      buttonEvents.drain();
      entries.clear();
      Storage.remove(OpdsScratch::kFeed);
      return;
    }
    if (fetched != HttpDownloader::OK) {
      if (fetched == HttpDownloader::FILE_ERROR) {
        fail(tr(STR_SD_CARD_ERROR));
      } else {
        fail(fetched == HttpDownloader::AUTH_ERROR ? tr(STR_AUTH_FAILED) : tr(STR_FETCH_FEED_FAILED));
      }
      return;
    }
  }

  const std::string& baseUrl = finalUrl.empty() ? url : finalUrl;

  if (!entries.begin()) {
    fail(tr(STR_SD_CARD_ERROR));
    return;
  }

  OpdsFeedParser parser;
  // Without the release key the LCP service enrols no reader, so a loan is not offered at all.
  parser.offerLoans = LcpClient::officialBuild();
  parser.onEntryParsed = [&](OpdsEntry entry) {
    resolveEntryLinks(entry, baseUrl);
    entries.add(entry);
  };

  {
    FsFile feedFile;
    if (!Storage.openFileForRead("OPDS", OpdsScratch::kFeed, feedFile)) {
      fail(tr(STR_SD_CARD_ERROR));
      return;
    }
    uint8_t buf[512];
    bool readError = false;
    while (!backFromLoading && !entries.failed()) {
      const int n = feedFile.read(buf, sizeof(buf));
      if (n < 0) {
        readError = true;
        break;
      }
      if (n == 0) break;
      parser.write(buf, static_cast<size_t>(n));
      backFromLoading = backFromLoading || backAsked();
    }
    feedFile.close();
    Storage.remove(OpdsScratch::kFeed);
    if (backFromLoading) {
      buttonEvents.drain();
      entries.clear();
      return;
    }
    if (readError || entries.failed()) {
      fail(tr(STR_SD_CARD_ERROR));
      return;
    }
    parser.flush();
  }

  if (parser.error()) {
    fail(tr(STR_PARSE_FEED_FAILED));
    return;
  }

  // yxml has fixed-capacity buffers; a non-zero mask means a field (commonly a
  // long acquisition href with query params, or a long title) was silently
  // truncated. Log it so field cases that exceed the bounds are diagnosable.
  if (const uint32_t trunc = parser.truncationFlags()) {
    LOG_ERR("OPDS", "Feed parse truncated some fields (flags=0x%lx)", static_cast<unsigned long>(trunc));
  }
  // The JSON tokenizer's counterpart: a value longer than its buffer (a link, a title) is dropped.
  if (const uint32_t dropped = parser.droppedValues()) {
    LOG_ERR("OPDS", "OPDS 2.0 feed: %lu values too long to read", static_cast<unsigned long>(dropped));
  }

  searchTemplate = parser.getSearchTemplate();
  if (!searchTemplate.empty()) {
    searchTemplate = UrlUtils::buildUrl(baseUrl, searchTemplate);
  } else if (!parser.getOsdUrl().empty()) {
    fetchOsdTemplate(UrlUtils::buildUrl(baseUrl, parser.getOsdUrl()));
  }

  const auto& nextUrl = parser.getNextPageUrl();
  const auto& prevUrl = parser.getPrevPageUrl();
  if (!prevUrl.empty()) {
    entries.addInFront(
        OpdsEntry{OpdsEntryType::NAVIGATION, tr(STR_PREV_PAGE), "", UrlUtils::buildUrl(baseUrl, prevUrl), ""});
  }
  if (!nextUrl.empty()) {
    entries.add(OpdsEntry{OpdsEntryType::NAVIGATION, tr(STR_NEXT_PAGE), "", UrlUtils::buildUrl(baseUrl, nextUrl), ""});
  }
  if (!entries.finish(searchTemplate)) {
    fail(tr(STR_SD_CARD_ERROR));
    return;
  }
  if (isRootFeed) OpdsRootPage::keep(server.url, entries);

  if (initialSearchReady()) return;  // loop() starts it: from here it would run inside this page's own fetch
  initialQuery_.clear();             // the catalog offers no search: not on a later page either, one opened by hand

  if (entries.empty()) {
    showError(tr(STR_NO_ENTRIES));
    return;
  }
  selectorIndex = 0;
  showList();
}

void OpdsBookBrowserActivity::navigateTo(const std::string& address) {
  if (!wayBack.push(currentPath)) {
    showError(tr(STR_SD_CARD_ERROR), /*overList=*/true);
    return;
  }
  currentPath = address;
  checkAndConnectWifi();
}

void OpdsBookBrowserActivity::navigateBack() {
  if (wayBack.empty()) {
    leave();
    return;
  }
  wayBack.pop(currentPath);  // the catalog's first page where the card does not give the one before
  checkAndConnectWifi();
}

bool OpdsBookBrowserActivity::backAsked() {
  // Keys keep their events through this (ButtonEventManager reads the sampler's edges). A tap is seen for one update()
  // only, and it becomes a key press in ActivityManager, which does not run meanwhile.
  mappedInput.update();
  return mappedInput.wasPressed(MappedInputManager::Button::Back) ||
         ButtonHintStrip::takesTapFor(mappedInput, mappedInput.rawIndex(MappedInputManager::Button::Back));
}

void OpdsBookBrowserActivity::leave() {
  switch (backTo) {
    case OpdsBackTo::FileTransfer:
      leavingToFileTransfer = true;
      activityManager.goToFileTransfer(NetworkMode::OPDS_BROWSER);
      return;
    case OpdsBackTo::Home:
      onGoHome();
      return;
  }
}

// Opens a screen to allow the user to choose which format they want to download
// if multiple formats are available. If only one format is available, the
// download is started immediately.
void OpdsBookBrowserActivity::chooseBookFormat(const OpdsEntry& book) {
  if (book.acquisitionLinks.empty()) {
    // The catalog offers this book only in formats the reader cannot open (PDF, MOBI, ...). Said
    // over the screen it was chosen from, not on the error screen, whose Back leaves the feed.
    formatNotice = true;
    requestUpdate();
    return;
  }

  if (book.acquisitionLinks.size() == 1) {
    downloadBook(book, book.acquisitionLinks[0]);
    return;
  }

  auto labels = buildOpdsFormatSelectionLabels(book.acquisitionLinks, server.url);
  {
    RenderLock lock(*this);
    selectedBookIndex = selectorIndex;
    formatSelectorIndex = 0;
    formatSelectionLabels = std::move(labels);
    state = BrowserState::FORMAT_SELECTION;
  }
  requestUpdate();
}

// Downloads the selected book's acquisition link and saves it to the SD card.
void OpdsBookBrowserActivity::downloadBook(const OpdsEntry& book, const OpdsAcquisitionLink& acquisition) {
  const bool loan = acquisition.formatKey == "lcp";
  if (loan && !LcpClient::officialBuild()) {
    // Said before anything is fetched: the LCP service enrols no reader whose build carries no release key.
    showError(tr(STR_LCP_OFFICIAL_BUILD), /*overList=*/true);
    return;
  }

  setStatus(BrowserState::DOWNLOADING, book.title);
  requestUpdate(true);

  const std::string downloadUrl = UrlUtils::buildUrl(server.url, acquisition.href);
  const char* folder = SETTINGS.opdsDownloadFolder;  // "" => SD root
  bool haveFolder = folder[0] != '\0';
  if (haveFolder && !Storage.exists(folder) && !Storage.mkdir(folder)) {
    // exists()-guard first: mkdir's return-on-existing is unconfirmed, and every
    // existing caller checks exists() before mkdir. On real failure, fall back
    // to SD root so the download is never lost.
    LOG_ERR("OPDS", "mkdir failed for %s, using SD root", folder);
    haveFolder = false;
  }

  // downloadToFile() needs a std::string, and titles are unbounded (a fixed
  // char[] would truncate). Cold path (a multi-second download follows), so one
  // reserve'd, in-place-appended owning string is the right call.
  std::string wantedName;
  wantedName.reserve(96);
  if (haveFolder) wantedName += folder;
  wantedName += '/';
  wantedName += opdsBookFilename(book.author, book.title, static_cast<OpdsFilenameFormat>(SETTINGS.opdsFilenameFormat),
                                 acquisition.fileExtension);
  // Beside a file of that name first: only the book itself tells whether it is the same one.
  std::string filename = FreePath::of(wantedName);
  if (filename.empty()) {
    LOG_ERR("OPDS", "No free name for %s", wantedName.c_str());
    showError(tr(STR_DOWNLOAD_FAILED), /*overList=*/true);
    return;
  }
  LOG_DBG("OPDS", "Downloading: %s -> %s", downloadUrl.c_str(), filename.c_str());

  HttpDownloader::DownloadError result;
  if (loan) {
    result = fulfilLoan(downloadUrl, filename);
  } else {
    const CatalogLogin login = loginFor(downloadUrl);
    result = HttpDownloader::downloadToFile(downloadUrl, filename, downloadProgressCallback(), login.username,
                                            login.password, catalogTlsPolicy());
  }
  // The download read Back by level to abort. Drop the events it left behind, or that same press
  // would reach the catalog afterwards as an event and leave the feed.
  buttonEvents.drain();

  if (result == HttpDownloader::OK) {
    FsFile downloadedFile;
    if (!Storage.openFileForRead("OPDS", filename, downloadedFile) || downloadedFile.size() == 0) {
      LOG_ERR("OPDS", "Downloaded file is empty or unreadable: %s", filename.c_str());
      if (downloadedFile) {
        downloadedFile.close();
      }
      Storage.remove(filename.c_str());
      showError(tr(STR_DOWNLOAD_FAILED), /*overList=*/true);
      return;
    }
    downloadedFile.close();

    // The package documents are read off the heap with the Wi-Fi up: without a block for them both copies stay.
    LOG_DBG("OPDS", "Before the look for an older copy: largest free block %u",
            static_cast<unsigned>(ESP.getMaxAllocHeap()));
    std::string olderCopy = opdsOlderCopy(filename, wantedName, loan);
    // A loan takes the earlier one's place once it is unlocked (finishLoan()).
    const bool replaced = !loan && !olderCopy.empty() && replaceBookFile(filename, olderCopy);
    if (replaced) filename = olderCopy;
    LOG_DBG("OPDS", "Download complete: %s", filename.c_str());

    if (loan) {
      // A key left under this name is of a loan that is gone, and opens nothing of the new file.
      const std::string oldKey = bookkey::keyPath(filename);
      if (Storage.exists(oldKey.c_str())) Storage.remove(oldKey.c_str());
      pendingLoan.file = {filename, std::move(olderCopy)};
      // Its cover once it is unlocked: a loan the service cannot open is deleted again.
      pendingLoan.imageHref = book.imageHref;
    } else if (acquisition.mimeType == "application/epub+zip") {
      downloadCoverSidecar(book.imageHref, filename);
    }
    // A redownload replaces a book that may have been opened: its layout and covers were about the old bytes. What is
    // kept for a name that was free is of a file that is gone. The shared helper clears every format's cache folder.
    clearBookCacheIfNeeded(
        filename, replaced || filename == wantedName ? BookCache::Keep::ReadingState : BookCache::Keep::Nothing);
    if (loan) {
      unlockLoan();
      return;
    }
    showList();
  } else if (result == HttpDownloader::ABORTED) {
    showList();
  } else {
    showError(result == HttpDownloader::AUTH_ERROR ? tr(STR_AUTH_FAILED) : tr(STR_DOWNLOAD_FAILED), /*overList=*/true);
  }
}

HttpDownloader::ProgressCallback OpdsBookBrowserActivity::downloadProgressCallback() {
  downloadProgress = 0;
  downloadTotal = 0;
  return [this, lastUpdateMs = uint32_t{0}](const unsigned int downloaded, const unsigned int total) mutable {
    downloadProgress = downloaded;
    downloadTotal = total;
    const uint32_t now = millis();
    if (now - lastUpdateMs >= 3000) {
      lastUpdateMs = now;
      requestUpdate(true);
    }
    return !backAsked();
  };
}

// The cover an EPUB's entry shows, saved beside the book (docs/sidecar-files.md). A failure loses only the cover.
void OpdsBookBrowserActivity::downloadCoverSidecar(const std::string& imageHref, const std::string& bookPath) {
  if (imageHref.empty()) return;
  const std::string coverUrl = UrlUtils::buildUrl(server.url, imageHref);

  std::string baseFilename = bookPath;
  size_t dotPos = baseFilename.find_last_of('.');
  if (dotPos != std::string::npos) {
    baseFilename.resize(dotPos);
  }

  std::string_view cleanHref(imageHref);
  cleanHref = cleanHref.substr(0, cleanHref.find_first_of("?#"));
  const char* const ext = FsHelpers::checkFileExtension(cleanHref, ".png") ? ".png" : ".jpg";
  std::string sidecarPath = baseFilename + ext;

  // The bar starts again for the cover; it would otherwise stand at the book's 100%.
  auto progress = downloadProgressCallback();
  requestUpdate(true);

  const CatalogLogin coverLogin = loginFor(coverUrl);
  const auto coverDlResult = HttpDownloader::downloadToFile(
      coverUrl, sidecarPath, std::move(progress), coverLogin.username, coverLogin.password, catalogTlsPolicy());
  buttonEvents.drain();
  if (coverDlResult != HttpDownloader::OK) {
    LOG_ERR("OPDS", "Failed to download cover from %s (err %d)", coverUrl.c_str(), (int)coverDlResult);
    Storage.remove(sidecarPath.c_str());
  }
}

namespace {

// The license document at path, whole. False when it is empty, larger than any license, or the heap
// holds no block for it.
bool readLicense(const char* path, std::string& out) {
  constexpr size_t MAX_LICENSE_BYTES = 32 * 1024;  // a license is a few KB: its links, its signature
  FsFile file;
  if (!Storage.openFileForRead("OPDS", path, file)) return false;
  const size_t size = file.size();
  if (size == 0 || size > MAX_LICENSE_BYTES || !heapHasBlockFor(size + 1)) {
    LOG_ERR("OPDS", "License of %u bytes not read", static_cast<unsigned>(size));
    return false;
  }
  out.resize(size);
  return file.read(out.data(), size) == static_cast<int>(size);
}

bool isZip(const std::string& path) {
  FsFile file;
  uint8_t magic[4] = {};
  return Storage.openFileForRead("OPDS", path, file) && file.read(magic, sizeof(magic)) == sizeof(magic) &&
         memcmp(magic, "PK\x03\x04", sizeof(magic)) == 0;
}

}  // namespace

HttpDownloader::DownloadError OpdsBookBrowserActivity::fulfilLoan(const std::string& licenseUrl,
                                                                  const std::string& bookPath) {
  // The license, with the catalog's login, through a file: a download comes in chunks on a tight heap,
  // and a file's size is known before it is read in.
  static constexpr char LICENSE_PATH[] = "/.crosspoint/loan.lcpl";
  const CatalogLogin login = loginFor(licenseUrl);
  auto result = HttpDownloader::downloadToFile(licenseUrl, LICENSE_PATH, downloadProgressCallback(), login.username,
                                               login.password, catalogTlsPolicy());
  std::string license;
  if (result == HttpDownloader::OK && !readLicense(LICENSE_PATH, license)) result = HttpDownloader::HTTP_ERROR;
  Storage.remove(LICENSE_PATH);
  if (result != HttpDownloader::OK) return result;

  lcp::License parsed;
  if (!lcp::parseLicense(license.data(), license.size(), &parsed)) {
    LOG_ERR("OPDS", "Not an LCP license: %s", licenseUrl.c_str());
    return HttpDownloader::HTTP_ERROR;
  }

  // The LCP service answers the license with the encrypted EPUB, the license inside it. It sees the
  // license, never the catalog's login.
  result = HttpDownloader::postToFile(lcp::FULFILL_URL, OpdsAcquisition::LCP_LICENSE_TYPE, license, bookPath,
                                      downloadProgressCallback(), crosspoint::TlsPolicy::Strict);
  if (result != HttpDownloader::OK) return result;
  if (!isZip(bookPath)) {
    LOG_ERR("OPDS", "The LCP service's answer is no EPUB");
    Storage.remove(bookPath.c_str());
    return HttpDownloader::HTTP_ERROR;
  }

  pendingLoan.license = std::move(license);
  pendingLoan.provider = std::move(parsed.provider);
  pendingLoan.hint = std::move(parsed.hint);
  return HttpDownloader::OK;
}

// With the user key that last opened a loan from this library, if the reader has one, else with the
// passphrase asked for.
void OpdsBookBrowserActivity::unlockLoan() {
  const std::string saved = LcpStore::userKeyFor(pendingLoan.provider);
  if (!saved.empty()) {
    const LcpClient::Unlock result = requestUnlock(saved);
    if (result != LcpClient::Unlock::WRONG_PASSPHRASE) {
      finishLoan(result);
      return;
    }
    LOG_INF("OPDS", "The saved passphrase of %s no longer opens its loans", pendingLoan.provider.c_str());
  }
  promptLoanPassphrase(false);
}

LcpClient::Unlock OpdsBookBrowserActivity::requestUnlock(const std::string& userKeyHex) {
  setStatus(BrowserState::DOWNLOADING, tr(STR_LCP_UNLOCKING));
  requestUpdate(true);
  return LcpClient::unlock(pendingLoan.license, userKeyHex, pendingLoan.file.path);
}

void OpdsBookBrowserActivity::promptLoanPassphrase(const bool retry) {
  // A license's hint is its library's own prompt for the passphrase.
  std::string title = retry                       ? tr(STR_LCP_WRONG_PASSPHRASE)
                      : !pendingLoan.hint.empty() ? pendingLoan.hint
                                                  : tr(STR_LCP_PASSPHRASE);
  auto keyboard =
      std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, std::move(title), "", 0, InputType::Password);
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    if (result.isCancelled) {
      // Downloading it again asks again.
      dropPendingLoan(false);
      showList();
      return;
    }
    const std::string userKeyHex = LcpClient::userKeyHex(std::get<KeyboardResult>(result.data).text);
    const LcpClient::Unlock unlock = requestUnlock(userKeyHex);
    if (unlock == LcpClient::Unlock::WRONG_PASSPHRASE) {
      promptLoanPassphrase(true);
      return;
    }
    // The next loan from this library opens without asking.
    if (unlock == LcpClient::Unlock::OK) LcpStore::rememberUserKey(pendingLoan.provider, userKeyHex);
    finishLoan(unlock);
  });
}

bool OpdsBookBrowserActivity::dropPendingLoan(const bool neverOpens) {
  const bool stayed = !pendingLoan.file.path.empty() && dropOpdsLoan(pendingLoan.file, neverOpens);
  pendingLoan = {};
  return stayed;
}

void OpdsBookBrowserActivity::finishLoan(const LcpClient::Unlock result) {
  const char* error = nullptr;
  switch (result) {
    case LcpClient::Unlock::OK: {
      const std::string& older = pendingLoan.file.older;
      const std::string olderOnCard = older.empty() ? std::string() : spellingOnCard(older);
      const std::string path = keepOpdsLoan(pendingLoan.file);
      // As for any newer copy: the layout and the covers were about the old bytes, the reading place stays.
      if (path != pendingLoan.file.path) {
        bookRespelled(olderOnCard, older);
        clearBookCacheIfNeeded(older, BookCache::Keep::ReadingState);
      }
      if (!path.empty()) {
        downloadCoverSidecar(pendingLoan.imageHref, path);
      } else {
        error = tr(STR_LCP_NOT_UNLOCKED);
      }
      pendingLoan = {};
      break;
    }
    case LcpClient::Unlock::UNSUPPORTED_PROFILE:
      // No passphrase opens it: the book goes.
      dropPendingLoan(true);
      error = tr(STR_LCP_UNSUPPORTED);
      break;
    case LcpClient::Unlock::NOT_OFFICIAL_BUILD:
      dropPendingLoan(false);
      error = tr(STR_LCP_OFFICIAL_BUILD);
      break;
    case LcpClient::Unlock::WRONG_PASSPHRASE:  // asked again before it gets here
    case LcpClient::Unlock::FAILED:
      // Beside an earlier loan nothing of this one was saved.
      error = dropPendingLoan(false) ? tr(STR_LCP_NOT_UNLOCKED) : tr(STR_DOWNLOAD_FAILED);
      break;
  }
  error ? showError(error, /*overList=*/true) : showList();
}

void OpdsBookBrowserActivity::fetchOsdTemplate(const std::string& osdUrl) {
  std::string content;
  // With the catalog's login, as its feeds: a server that asks for one asks here too.
  const CatalogLogin login = loginFor(osdUrl);
  if (!HttpDownloader::fetchUrl(osdUrl, content, login.username, login.password, catalogTlsPolicy())) {
    LOG_ERR("OPDS", "Failed to fetch OSD: %s", osdUrl.c_str());
    return;
  }

  const std::string templateUrl = OpenSearch::searchTemplate(content.data(), content.size());
  if (templateUrl.empty()) {
    LOG_INF("OPDS", "OSD has no Atom search template, so the catalog offers no search: %s", osdUrl.c_str());
    return;
  }
  searchTemplate = UrlUtils::buildUrl(osdUrl, templateUrl);
}

void OpdsBookBrowserActivity::launchSearch() {
  state = BrowserState::SEARCH_INPUT;
  requestUpdate();

  auto keyboard = std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_SEARCH));
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    showList();
    if (!result.isCancelled) performSearch(std::get<KeyboardResult>(result.data).text);
  });
}

void OpdsBookBrowserActivity::fetchCoverForEntry(const OpdsEntry& entry) {
  coverAvailable = false;
  Storage.remove(OpdsScratch::kCoverBmp);
  if (entry.imageHref.empty()) return;

  const std::string coverUrl = UrlUtils::buildUrl(server.url, entry.imageHref);
  LOG_DBG("OPDS", "Fetching cover: %s", coverUrl.c_str());

  const CatalogLogin login = loginFor(coverUrl);
  if (HttpDownloader::downloadToFile(coverUrl, OpdsScratch::kCoverJpg, nullptr, login.username, login.password,
                                     catalogTlsPolicy()) != HttpDownloader::OK) {
    LOG_DBG("OPDS", "Cover download failed");
    return;
  }

  const int coverMaxW = renderer.getScreenWidth() / 3;
  const int coverMaxH = coverMaxW * 4 / 3;

  HalFile src;
  if (!Storage.openFileForRead("OPDS", OpdsScratch::kCoverJpg, src)) return;
  HalFile dst;
  if (!Storage.openFileForWrite("OPDS", OpdsScratch::kCoverBmp, dst)) {
    src.close();
    return;
  }

  const bool ok = JpegToBmpConverter::jpegFileToBmpStreamWithSize(src, dst, coverMaxW, coverMaxH);
  src.close();
  dst.close();
  Storage.remove(OpdsScratch::kCoverJpg);

  if (ok) {
    coverAvailable = true;
    LOG_DBG("OPDS", "Cover ready");
  } else {
    Storage.remove(OpdsScratch::kCoverBmp);
    LOG_INF("OPDS", "Cover JPEG conversion failed (progressive JPEG unsupported; see JPG log for details)");
  }
}

void OpdsBookBrowserActivity::performSearch(const std::string& query) {
  if (query.empty() || searchTemplate.empty()) {
    showList();
    return;
  }

  // An OpenSearch template from an Atom feed or its description, or an OPDS 2.0 URI template.
  navigateTo(OpdsSearchTemplate::expand(searchTemplate, OpdsSearchTemplate::percentEncode(query)));
}

void OpdsBookBrowserActivity::checkAndConnectWifi() {
  // Already connected? Verify connection is valid by checking IP
  if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
    loadFeed();
    return;
  }
  launchWifiSelection();
}

void OpdsBookBrowserActivity::loadFeed() {
  setStatus(BrowserState::LOADING, tr(STR_LOADING));
  // Now: the fetch holds this task for seconds, and the page before it stood there as if nothing had been pressed. The
  // first one also gives the fonts' caches and the second framebuffer away, which this frame is drawn with.
  if (memoryTrimmed) {
    requestUpdate(true);
  } else {
    requestUpdateAndWait();
  }
  fetchFeed(currentPath);
}

void OpdsBookBrowserActivity::launchWifiSelection() {
  state = BrowserState::WIFI_SELECTION;
  requestUpdate();

  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void OpdsBookBrowserActivity::onWifiSelectionComplete(const bool connected) {
  if (connected) {
    loadFeed();
  } else {
    // Leave WiFi up; onExit's session end (wifi_session::end()) tears it down.
    showError(tr(STR_WIFI_CONN_FAILED));
  }
}

ListRowTap::Result OpdsBookBrowserActivity::selectListRow(const int index) {
  // Two lists, two states. `state` is read on the loop task and may have moved on since the render
  // that recorded the band, so it decides which list a tap means.
  if (state == BrowserState::FORMAT_SELECTION) return formatList.tapRow(index);
  if (state == BrowserState::BROWSING) return catalogList.tapRow(index);
  return ListRowTap::Result::Rejected;
}

bool OpdsBookBrowserActivity::pageList(const ListPageDirection direction) {
  const int step = direction == ListPageDirection::Forward ? 1 : -1;
  if (state == BrowserState::BROWSING) {
    catalogList.page(step);
  } else if (state == BrowserState::FORMAT_SELECTION) {
    formatList.page(step);
  }
  return true;
}
