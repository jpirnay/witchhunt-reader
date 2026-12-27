#pragma once

#include <I18n.h>

#include <string>

#include "ReadingStats.h"
#include "activities/Activity.h"

// Phase-2 sub-screen: per-book reading stats with a 30-day sparkline keyed on
// that book's own day buckets. Constructed with the docId of the book to
// display; resolved against ReadingStatsStore on each render so a session
// that finishes while this screen is open updates the next time we redraw.
// Confirm removes the book from the history (after a confirmation) and closes
// the screen.
class ReadingStatsBookDetailActivity final : public Activity {
 public:
  bool drawsBookText() const override { return true; }
  ReadingStatsBookDetailActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string docId)
      : Activity("ReadingStatsBookDetail", renderer, mappedInput), docId(std::move(docId)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  // The book, read once on entry. render() draws from it.
  ReadingStatsStore::BookQuery query_;
  StrId emptyText_ = StrId::STR_READING_STATS_NO_DATA;  // what it says without one

  std::string docId;

  bool canRemove() const;
  void confirmRemove();
};
