#pragma once

#include <I18n.h>

#include <cstdint>
#include <vector>

#include "ReadingStatsTypes.h"
#include "activities/UiListActivity.h"

// Reading Stats, day by day: every day the history holds reading time for (the newest
// ReadingStatsStore::kMaxGlobalDays of them), newest first, each with its date and that day's
// time. Opened from ReadingStatsActivity, by its Days hint or, on a touch board, by a tap on the
// 30-day chart, which opens the list on the day tapped. Read only.
class ReadingStatsDaysActivity final : public UiListActivity {
 public:
  // `focusDay`: a day index to open on; the list selects that day, or the nearest older one with
  // reading. 0 opens on the newest day.
  ReadingStatsDaysActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const uint16_t focusDay = 0)
      : UiListActivity("ReadingStatsDays", renderer, mappedInput), focusDay_(focusDay) {}

  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(days_.size()); }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  // A row is only read: Confirm does nothing, and its hint says nothing.
  void activateIndex(int /*index*/) override { app.clearTapFlash(); }
  [[nodiscard]] const char* footerConfirmLabel() const override { return ""; }

  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);

  uint16_t focusDay_ = 0;
  // Oldest first, as the store keeps them: row i is days_[size - 1 - i]. Read once, on entry,
  // before the first render; render() only reads it.
  std::vector<DayBucket> days_;
  StrId emptyText_ = StrId::STR_READING_STATS_NO_DATA;  // what the list says without any
  // The current year as struct tm counts it, or -1 while the clock is not set: a day of any other
  // year shows its year.
  int thisYear_ = -1;
  // Render task only: the row the provider is filling. The list reads a row's strings before it
  // asks for the next row, so one buffer of each serves every row.
  char labelBuf_[48] = {};
  char valueBuf_[24] = {};
};
