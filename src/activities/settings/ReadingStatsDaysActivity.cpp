#include "ReadingStatsDaysActivity.h"

#include <I18n.h>

#include <cstdio>
#include <ctime>
#include <utility>

#include "ReadingStats.h"
#include "components/BookProgressPresentation.h"
#include "components/DateNames.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void ReadingStatsDaysActivity::onEnter() {
  ReadingStatsStore::Summary summary;
  if (READING_STATS.querySummary(summary) != ReadingStatsStore::ReadResult::Ok) summary.globalDays.clear();
  const uint16_t today = currentLocalDayIndex();
  struct tm now{};
  {
    RenderLock lock(*this);
    days_ = std::move(summary.globalDays);
    thisYear_ = localDateOfDayIndex(today, now) ? now.tm_year : -1;
  }
  UiListActivity::onEnter();

  if (focusDay_ != 0 && !days_.empty()) {
    // Rows run newest first: the first row on or before the day asked for, else the oldest.
    int row = static_cast<int>(days_.size()) - 1;
    for (int i = 0; i < static_cast<int>(days_.size()); ++i) {
      if (days_[days_.size() - 1 - static_cast<size_t>(i)].dayIndex <= focusDay_) {
        row = i;
        break;
      }
    }
    nav.requestSelection(row);
  }
}

const char* ReadingStatsDaysActivity::headerTitle() const { return tr(STR_READING_STATS_TIME_PER_DAY); }

void ReadingStatsDaysActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  auto* self = static_cast<ReadingStatsDaysActivity*>(ctx);
  item.actionValue = static_cast<int16_t>(index);
  if (index >= self->days_.size()) return;
  const DayBucket& day = self->days_[self->days_.size() - 1 - index];

  // "Fri 18 Dec", as Home's clock names a date; another year's day adds its year.
  struct tm date{};
  if (localDateOfDayIndex(day.dayIndex, date)) {
    const char* weekday = I18N.get(DateNames::kShortDays[date.tm_wday]);
    const char* month = I18N.get(DateNames::kShortMonths[date.tm_mon]);
    if (date.tm_year == self->thisYear_) {
      snprintf(self->labelBuf_, sizeof(self->labelBuf_), "%s %d %s", weekday, date.tm_mday, month);
    } else {
      snprintf(self->labelBuf_, sizeof(self->labelBuf_), "%s %d %s %d", weekday, date.tm_mday, month,
               date.tm_year + 1900);
    }
    item.label = self->labelBuf_;
  } else {
    item.label = tr(STR_READING_STATS_UNKNOWN);
  }
  BookProgressPresentation::formatReadingDuration(day.seconds, self->valueBuf_, sizeof(self->valueBuf_));
  item.value = self->valueBuf_;
}

void ReadingStatsDaysActivity::buildScreen(UiScreen& screen) {
  layoutListArea(screen);
  if (days_.empty()) {
    screen.centeredText(tr(STR_READING_STATS_NO_DATA), screen.theme().bodyText);
    return;
  }
  fui::ListProps props = listProps(screen);
  props.labelText = {};  // default label style, as the book list
  props.rowProvider = &ReadingStatsDaysActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(days_.size());
  addList(screen, props);
}
