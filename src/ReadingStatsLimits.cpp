#include "ReadingStatsLimits.h"

#include "CrossPointSettings.h"
#include "ReadingSessionTracker.h"

// Here rather than in the tracker, so the tracker and its host test need no settings.
ReadingSessionTracker::Limits ReadingSessionTracker::limits() {
  return {ReadingStatsLimits::minSessionSeconds(SETTINGS.minSessionTime),
          ReadingStatsLimits::idleTimeThresholdSeconds(SETTINGS.idleTimeThreshold)};
}
