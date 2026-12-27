#pragma once

#include <I18n.h>

#include "ReadingStats.h"

// What a statistics screen with nothing to show says. "No data" for a history the card did not give looked like one
// that was gone.
inline StrId noStatsText(const ReadingStatsStore::ReadResult result) {
  switch (result) {
    case ReadingStatsStore::ReadResult::NoMemory:
      return StrId::STR_MEMORY_ERROR;
    case ReadingStatsStore::ReadResult::IoError:
    case ReadingStatsStore::ReadResult::Corrupt:
      return StrId::STR_SD_CARD_ERROR;
    case ReadingStatsStore::ReadResult::Ok:
    case ReadingStatsStore::ReadResult::Stale:  // only for rows, which are then read again
      break;
  }
  return StrId::STR_READING_STATS_NO_DATA;
}
