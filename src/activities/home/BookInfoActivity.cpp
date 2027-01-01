#include "BookInfoActivity.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <KOReaderDocumentId.h>
#include <Logging.h>
#include <Txt.h>
#include <Xtc.h>

#include <algorithm>
#include <cstdio>

#include "ReadingStats.h"
#include "activities/reader/ReaderActivity.h"
#include "components/BookProgressPresentation.h"
#include "components/TapZones.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/ByteSize.h"

namespace {

std::string formatReadingDuration(uint32_t totalSeconds) {
  const uint32_t h = totalSeconds / 3600;
  const uint32_t m = (totalSeconds % 3600) / 60;
  char buf[24];
  if (h > 0) {
    snprintf(buf, sizeof(buf), "%uh %02um", h, m);
  } else {
    snprintf(buf, sizeof(buf), "%um", m);
  }
  return buf;
}

// The thumbnail of a picture lying beside the book, which goes before the book's own cover, as on Home. Empty when
// there is none. By width and height, not thumb_<H>.bmp: that file may hold the book's own cover already.
std::string pictureBesideBook(const std::string& bookPath, const int height) {
  if (ReaderActivity::sidecarCoverPath(bookPath).empty()) return {};
  const int width = height * 3 / 5;  // thumbnails are 6:10
  if (ReaderActivity::ensureCoverThumb(bookPath, width, height) != ThumbResult::Ok) return {};
  return UITheme::getCoverThumbPath(ReaderActivity::coverThumbPlaceholder(bookPath), width, height);
}

// Between the rule over the description and its first line.
constexpr int RULE_GAP = 4;

}  // namespace

std::string BookInfoActivity::formatFileSize(const size_t bytes) {
  char buf[16];
  if (bytes < 1024) {
    snprintf(buf, sizeof(buf), "%u B", static_cast<unsigned>(bytes));
  } else if (bytes < 1024 * 1024) {
    byte_size::formatTenths(buf, sizeof(buf), bytes, byte_size::KB, "KB");
  } else {
    byte_size::formatTenths(buf, sizeof(buf), bytes, byte_size::MB, "MB");
  }
  return buf;
}

void BookInfoActivity::renderLoading() {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);

  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_INFO));

  const int contentTop = UITheme::getBodyRect(renderer, true, false).y;
  renderer.drawText(UI_12_FONT_ID, contentRect.x + metrics.contentSidePadding, contentTop, tr(STR_LOADING));

  renderer.displayBuffer();
}

void BookInfoActivity::loadData() {
  loadSucceeded = false;
  loadError.clear();

  // Get file size
  HalFile f = Storage.open(filePath.c_str());
  if (f) {
    fileSizeBytes = f.fileSize();
    f.close();
  }

  const int coverHeight = UITheme::getInstance().getMetrics().homeCoverHeight;

  // Load epub metadata — builds cache if missing, which also gives us cover
  if (FsHelpers::hasEpubExtension(filePath)) {
    Epub epub(filePath, "/.crosspoint");
    if (!epub.load(true, true)) {
      loadError = tr(STR_LOAD_EPUB_FAILED);
      LOG_ERR("BookInfo", "Failed to load EPUB metadata: %s", filePath.c_str());
      return;
    }

    title = epub.getTitle();
    author = epub.getAuthor();
    series = epub.getSeries();
    seriesIndex = epub.getSeriesIndex();
    description = epub.getDescription();

    coverBmpPath = pictureBesideBook(filePath, coverHeight);
    if (coverBmpPath.empty()) {
      // Generate thumbnail if not present yet, then record its path
      const std::string thumbPath = epub.getThumbBmpPath(coverHeight);
      if (!Storage.exists(thumbPath.c_str())) epub.generateThumbBmp(coverHeight);
      if (Storage.exists(thumbPath.c_str())) coverBmpPath = thumbPath;
    }
    loadSucceeded = true;
  } else if (FsHelpers::hasXtcExtension(filePath)) {
    Xtc xtc(filePath, "/.crosspoint");
    if (!xtc.load()) {
      loadError = tr(STR_LOAD_XTC_FAILED);
      LOG_ERR("BookInfo", "Failed to load XTC metadata: %s", filePath.c_str());
      return;
    }
    title = xtc.getTitle();
    author = xtc.getAuthor();

    coverBmpPath = pictureBesideBook(filePath, coverHeight);
    if (coverBmpPath.empty()) {
      const std::string thumbPath = xtc.getThumbBmpPath(coverHeight);
      if (!Storage.exists(thumbPath.c_str())) xtc.generateThumbBmp(coverHeight);
      if (Storage.exists(thumbPath.c_str())) coverBmpPath = thumbPath;
    }
    loadSucceeded = true;
  } else if (FsHelpers::hasTextBookExtension(filePath)) {
    // The file name, or what a metadata sidecar says; no scan of the text for it.
    Epub epub(filePath, "/.crosspoint");
    if (!epub.loadForMetadata()) {
      loadError = tr(STR_ERROR_GENERAL_FAILURE);
      LOG_ERR("BookInfo", "Failed to load the metadata of a text: %s", filePath.c_str());
      return;
    }
    title = epub.getTitle();
    author = epub.getAuthor();
    series = epub.getSeries();
    seriesIndex = epub.getSeriesIndex();
    description = epub.getDescription();

    coverBmpPath = pictureBesideBook(filePath, coverHeight);
    if (coverBmpPath.empty()) {
      const Txt txt(filePath, "/.crosspoint");
      if (txt.generateThumbBmp(coverHeight)) coverBmpPath = txt.getThumbBmpPath(coverHeight);
    }
    loadSucceeded = true;
  } else {
    loadError = tr(STR_ERROR_GENERAL_FAILURE);
    LOG_ERR("BookInfo", "Unsupported file type for book info: %s", filePath.c_str());
  }

  // Pull any recorded reading history for this book. Keyed by the same
  // filename-based document id the reader uses when recording sessions.
  if (loadSucceeded) {
    const std::string docId = KOReaderDocumentId::calculateFromFilename(filePath);
    ReadingStatsStore::BookQuery stats;
    if (READING_STATS.queryBook(docId, stats) == ReadingStatsStore::ReadResult::Ok && stats.found) {
      hasReadingStats = stats.book.totalSeconds > 0 || stats.book.sessions > 0;
      statTotalSeconds = stats.book.totalSeconds;
      statProgress = stats.book.progress;
      statLastReadEpoch = stats.book.lastReadEpoch;
    }
  }
}

void BookInfoActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    renderLoading();
  }
  loadData();
  requestUpdate(true);
}

void BookInfoActivity::nextPage() {
  if (page + 1 < pageCount) {
    page++;
    requestUpdate(true);
  }
}

void BookInfoActivity::previousPage() {
  if (page > 0) {
    page--;
    requestUpdate(true);
  }
}

// Prev/Next are labelled on the front strip and this screen draws no side hints, so they stay there
// whichever way the device is held — only which of the two comes first on screen moves, and
// frontStripPrevious/Next answer that exactly the way mapLabels() does.
void BookInfoActivity::loop() {
  // A description too long for the overview turns by tapping the two halves of the screen, the way a book page does.
  // Bounded to what the hint strip leaves rather than using the reader's full-height zones, which would claim the taps
  // meant for the strip. From the overview there is one way to go, so all of it goes there.
  int tapX = 0;
  int tapY = 0;
  if (pageCount > 1 && mappedInput.hasTouch() && mappedInput.wasScreenTapped(tapX, tapY)) {
    const Rect area = UITheme::getContentRect(renderer, true, false);
    switch (TapZones::halfOfBand(tapX, tapY, area.x, area.y, area.width, area.height)) {
      case TapZones::Half::Previous:
        if (page > 0) {
          previousPage();
        } else {
          nextPage();
        }
        return;
      case TapZones::Half::Next:
        nextPage();
        return;
      case TapZones::Half::None:
        break;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  } else if (mappedInput.wasReleased(MappedInputManager::frontStripPrevious())) {
    previousPage();
  } else if (mappedInput.wasReleased(MappedInputManager::frontStripNext())) {
    nextPage();
  }
}

void BookInfoActivity::render(RenderLock&&) {
  const int shownPage = page;  // loop() may turn on while this draws
  if (shownPage > 0) {
    renderDescriptionPage(shownPage);
    return;
  }

  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);

  // Header. Measured, like the body under it, from the content area's top: opened over the reader,
  // this screen is in the book's orientation, where the hint strip can hold the logical top.
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_INFO));

  const int contentTop = UITheme::getBodyRect(renderer, true, false).y;
  const int contentBottom = contentRect.y + contentRect.height - metrics.verticalSpacing;
  const int textX = contentRect.x + metrics.contentSidePadding;
  const int textWidth = contentRect.width - metrics.contentSidePadding * 2;
  const int lineHeightSmall = renderer.getLineHeight(UI_10_FONT_ID);
  const int lineHeightLarge = renderer.getLineHeight(UI_12_FONT_ID);

  if (!loadSucceeded) {
    const auto lastSlash = filePath.find_last_of('/');
    const std::string fileName = (lastSlash == std::string::npos) ? filePath : filePath.substr(lastSlash + 1);
    const auto titleLines = renderer.wrappedText(UI_12_FONT_ID, fileName.c_str(), textWidth, 2);
    const auto errorLines = renderer.wrappedText(
        UI_10_FONT_ID, loadError.empty() ? tr(STR_ERROR_GENERAL_FAILURE) : loadError.c_str(), textWidth, 3);

    int y = contentTop + metrics.verticalSpacing;
    for (const auto& line : titleLines) {
      if (y + lineHeightLarge > contentBottom) break;
      renderer.drawText(UI_12_FONT_ID, textX, y, line.c_str(), true, EpdFontFamily::BOLD);
      y += lineHeightLarge;
    }
    y += metrics.verticalSpacing;
    for (const auto& line : errorLines) {
      if (y + lineHeightSmall > contentBottom) break;
      renderer.drawText(UI_10_FONT_ID, textX, y, line.c_str());
      y += lineHeightSmall;
    }

    if (fileSizeBytes > 0 && y + lineHeightSmall <= contentBottom) {
      y += metrics.verticalSpacing;
      const std::string sizeLine = std::string(tr(STR_FILE_SIZE)) + ": " + formatFileSize(fileSizeBytes);
      renderer.drawText(UI_10_FONT_ID, textX, y, sizeLine.c_str());
    }

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  // Reserve space so description always gets at least a few lines below the cover block
  const int descReserve = description.empty() ? 0 : (3 * lineHeightSmall + 2 * metrics.verticalSpacing);
  const int topSectionMaxH = contentBottom - contentTop - descReserve;

  // --- Top section: cover (left) + title/author/series (right) ---
  int topSectionBottom = contentTop;
  int metaX = textX;
  int metaWidth = textWidth;

  if (!coverBmpPath.empty()) {
    HalFile coverFile = Storage.open(coverBmpPath.c_str());
    if (coverFile) {
      Bitmap bmp(coverFile);
      if (bmp.parseHeaders() == BmpReaderError::Ok && bmp.getWidth() > 0 && bmp.getHeight() > 0) {
        // Natural aspect ratio, capped to available height
        int coverDisplayH = std::min(bmp.getHeight(), topSectionMaxH);
        int coverDisplayW = bmp.getWidth() * coverDisplayH / bmp.getHeight();
        // Also cap width at half the text area
        if (coverDisplayW > textWidth / 2) {
          coverDisplayW = textWidth / 2;
          coverDisplayH = bmp.getHeight() * coverDisplayW / bmp.getWidth();
        }
        renderer.drawBitmap(bmp, textX, contentTop, coverDisplayW, coverDisplayH);
        topSectionBottom = contentTop + coverDisplayH;

        const int gap = metrics.contentSidePadding;
        metaX = textX + coverDisplayW + gap;
        metaWidth = textWidth - coverDisplayW - gap;
      }
      coverFile.close();
    }
  }

  // Title/author/series in right column (or full width when no cover)
  int metaY = contentTop;

  if (!title.empty()) {
    const auto lines = renderer.wrappedText(UI_12_FONT_ID, title.c_str(), metaWidth, 4);
    for (const auto& line : lines) {
      if (metaY + lineHeightLarge > contentBottom) break;
      renderer.drawText(UI_12_FONT_ID, metaX, metaY, line.c_str(), true, EpdFontFamily::BOLD);
      metaY += lineHeightLarge;
    }
    metaY += 4;
  }

  if (!author.empty()) {
    const auto lines = renderer.wrappedText(UI_10_FONT_ID, author.c_str(), metaWidth, 2);
    for (const auto& line : lines) {
      if (metaY + lineHeightSmall > contentBottom) break;
      renderer.drawText(UI_10_FONT_ID, metaX, metaY, line.c_str());
      metaY += lineHeightSmall;
    }
    metaY += 2;
  }

  if (!series.empty()) {
    std::string seriesLine = series;
    if (!seriesIndex.empty()) seriesLine += " #" + seriesIndex;
    const auto lines = renderer.wrappedText(UI_10_FONT_ID, seriesLine.c_str(), metaWidth, 2);
    for (const auto& line : lines) {
      if (metaY + lineHeightSmall > contentBottom) break;
      renderer.drawText(UI_10_FONT_ID, metaX, metaY, line.c_str());
      metaY += lineHeightSmall;
    }
    metaY += 2;
  }

  if (fileSizeBytes > 0) {
    const std::string sizeStr = formatFileSize(fileSizeBytes);
    metaY += metrics.verticalSpacing;
    if (metaY + lineHeightSmall <= contentBottom) {
      renderer.drawText(UI_10_FONT_ID, metaX, metaY, sizeStr.c_str());
      metaY += lineHeightSmall;
    }
  }

  // Reading stats: a few compact "label: value" rows below the file size, shown
  // only for books with recorded history.
  if (hasReadingStats) {
    metaY += metrics.verticalSpacing;
    const auto drawStatRow = [&](const char* label, const std::string& value) {
      if (value.empty()) return;
      const std::string row = std::string(label) + ": " + value;
      // Beside a cover the longer translations take a second line.
      for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, row.c_str(), metaWidth, 2)) {
        if (metaY + lineHeightSmall > contentBottom) return;
        renderer.drawText(UI_10_FONT_ID, metaX, metaY, line.c_str());
        metaY += lineHeightSmall;
      }
    };

    char pctBuf[8];
    snprintf(pctBuf, sizeof(pctBuf), "%u%%", statProgress);
    drawStatRow(tr(STR_READING_STATS_PROGRESS), pctBuf);
    drawStatRow(tr(STR_READING_STATS_TOTAL_TIME), formatReadingDuration(statTotalSeconds));
    drawStatRow(tr(STR_READING_STATS_LAST_READ), BookProgressPresentation::formatLastRead(statLastReadEpoch));
  }

  topSectionBottom = std::max(topSectionBottom, metaY);

  // --- Description: full width below the top section, what fits of it. The pages after this one have it whole ---
  int pages = 1;  // counted here and told at the end: loop() reads the count while this draws
  if (!description.empty()) {
    const int ruleY = topSectionBottom + metrics.verticalSpacing;
    const int textY = ruleY + RULE_GAP;
    bool whole = false;
    if (textY + lineHeightSmall <= contentBottom) {
      renderer.drawLine(textX, ruleY, textX + textWidth, ruleY);
      const int maxLines = (contentBottom - textY) / lineHeightSmall;
      int y = textY;
      for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, description.c_str(), textWidth, maxLines,
                                                   EpdFontFamily::REGULAR, &whole)) {
        renderer.drawText(UI_10_FONT_ID, textX, y, line.c_str());
        y += lineHeightSmall;
      }
    }
    if (!whole) {
      // All of it, which is not much: the OPF parser ends a description after 1,000 letters.
      if (descLines.empty()) descLines = renderer.wrappedText(UI_10_FONT_ID, description.c_str(), textWidth, 1000);
      const int linesPerPage = layOutDescriptionPage().linesPerPage;
      if (linesPerPage > 0) pages += (static_cast<int>(descLines.size()) + linesPerPage - 1) / linesPerPage;
    }
  }

  pageCount = pages;

  drawHints(shownPage);
  renderer.displayBuffer();
}

BookInfoActivity::DescriptionLayout BookInfoActivity::layOutDescriptionPage() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentRect(renderer, true, false);
  const int width = content.width - metrics.contentSidePadding * 2;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);

  DescriptionLayout layout;
  // Cut sooner than on the overview, which has room for more of them.
  layout.title = renderer.wrappedText(UI_12_FONT_ID, title.c_str(), width, 2, EpdFontFamily::BOLD);
  layout.author = renderer.wrappedText(UI_10_FONT_ID, author.c_str(), width, 1);
  layout.titleY = content.y + metrics.verticalSpacing;
  layout.authorY = layout.titleY + static_cast<int>(layout.title.size()) * renderer.getLineHeight(UI_12_FONT_ID);
  layout.ruleY = layout.authorY + static_cast<int>(layout.author.size()) * lineHeight + metrics.verticalSpacing;
  layout.textY = layout.ruleY + RULE_GAP;
  const int bottom = content.y + content.height - metrics.verticalSpacing;
  layout.linesPerPage = std::max(0, bottom - layout.textY) / lineHeight;
  return layout;
}

// Without the theme's header, so that a small panel gives the description all the room there is.
void BookInfoActivity::renderDescriptionPage(const int shownPage) {
  renderer.clearScreen();

  const int padding = UITheme::getInstance().getMetrics().contentSidePadding;
  const Rect content = UITheme::getContentRect(renderer, true, false);
  const int textX = content.x + padding;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);

  const DescriptionLayout layout = layOutDescriptionPage();
  int y = layout.titleY;
  for (const auto& line : layout.title) {
    renderer.drawText(UI_12_FONT_ID, textX, y, line.c_str(), true, EpdFontFamily::BOLD);
    y += renderer.getLineHeight(UI_12_FONT_ID);
  }
  for (const auto& line : layout.author) renderer.drawText(UI_10_FONT_ID, textX, layout.authorY, line.c_str());
  renderer.drawLine(textX, layout.ruleY, content.x + content.width - padding, layout.ruleY);

  const int firstLine = (shownPage - 1) * layout.linesPerPage;
  const int endLine = std::min(static_cast<int>(descLines.size()), firstLine + layout.linesPerPage);
  y = layout.textY;
  for (int i = firstLine; i < endLine; ++i) {
    renderer.drawText(UI_10_FONT_ID, textX, y, descLines[i].c_str());
    y += lineHeight;
  }

  drawHints(shownPage);
  renderer.displayBuffer();
}

void BookInfoActivity::drawHints(const int shownPage) {
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", shownPage > 0 ? tr(STR_PREV) : "",
                                            shownPage + 1 < pageCount ? tr(STR_NEXT) : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
