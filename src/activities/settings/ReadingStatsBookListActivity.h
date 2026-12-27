#pragma once

#include <I18n.h>

#include <cstdint>
#include <vector>

#include "ReadingStats.h"
#include "activities/TabbedUiListActivity.h"

// Phase-2 sub-screen: scrollable list of all books with recorded reading time, in two tabs: Most
// read (by total time) and Recent (by when last read, a book never read with the clock set at the
// end). The tab last shown is kept for the session. Selecting a row pushes
// ReadingStatsBookDetailActivity.
//
// The history is never loaded: one scan of the stats file gives the tab's order (one IndexEntry a
// book, at most kMaxBooks), and only the rows around the window on screen are decoded, each read at
// its offset (util/ListRowCache.h decides which).
class ReadingStatsBookListActivity final : public TabbedUiListActivity {
 public:
  bool drawsBookText() const override { return true; }
  explicit ReadingStatsBookListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : TabbedUiListActivity("ReadingStatsBookList", renderer, mappedInput) {}

  void onEnter() override;

 private:
  // Until the first render publishes how many rows it drew, decode as if this many did. Opening on
  // the first row that decodes twice as many (the window and the one after it): more than any
  // panel shows, so the opening screen is fully decoded.
  static constexpr int kOpeningRows = 10;

  int listCount() const override { return static_cast<int>(index_.size()); }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  [[nodiscard]] const char* footerConfirmLabel() const override;
  [[nodiscard]] int tabCount() const override;
  [[nodiscard]] const char* tabLabel(int slot) const override;
  // Reads the new tab's order; onTabSelected() swaps it in, and onSelectionChanged() decodes the rows it opens on.
  void prepareTab(int slot) override;
  void onTabSelected(int slot) override;
  // The per-tick coverage check: a render can draw a window the rows were not decoded for.
  bool handleCustomInput() override;
  void onSelectionChanged(int index) override;
  // A page turn knows the row the next render starts from; it hands it to onSelectionChanged().
  void showPositionPage(int position, int topPosition) override;

  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);

  // Rows are decoded on the loop task and swapped in under RenderLock; the render only reads them.
  std::vector<ReadingStatsStore::IndexEntry> index_;
  uint32_t indexSeq_ = 0;  // the history's generation index_ was taken at
  std::vector<BookReadingStats> rows_;
  ReadingStatsStore::ReadResult rowsResult_ = ReadingStatsStore::ReadResult::Ok;  // not Ok: rows_ has only the times
  int rowsFirst_ = 0;
  // The top row a page turn in progress has set, for the onSelectionChanged() it calls; -1 otherwise.
  int pageTop_ = -1;
  // Render task only: the row the provider is filling. The list reads a row's strings before it
  // asks for the next row, so one buffer of each serves every row.
  char labelBuf_[128] = {};
  char valueBuf_[24] = {};

  // What the list says while it has no books.
  StrId emptyText_ = StrId::STR_READING_STATS_NO_DATA;

  // The history in a tab's order, without books if it cannot be read.
  struct Order {
    ReadingStatsStore::Summary summary;
    ReadingStatsStore::ReadResult result = ReadingStatsStore::ReadResult::Ok;
  };
  // Read by prepareTab() for onTabSelected(). Loop task only.
  Order prepared_;

  static Order readOrder(int slot);
  // `order` is the list from now on, and no row of it is decoded. Under the render lock.
  void showOrder(Order&& order);
  // Reads the selected tab's order afresh and drops the decoded rows.
  void rebuildIndex();
  // Decodes the rows the next render draws, and a window either side, unless they are held.
  // `selected` is a row, or -1 while the tab bar holds focus; `windowTop` is a row.
  void ensureRowsFor(int selected, int windowTop);
  // The rows the last render drew, or kOpeningRows before any render has published.
  int windowRows() const;
  // Rows [first, first + page) of the index. Stale: the history changed since it was taken. Whatever the result, `rows`
  // has one for each; without an Ok they hold the time alone.
  ReadingStatsStore::ReadResult readRows(int first, int page, std::vector<BookReadingStats>& rows) const;
  const BookReadingStats* rowAt(int index) const;
};
