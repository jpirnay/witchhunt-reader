#pragma once

#include <cstdint>

// What a long press off the corners lands on, as the screen under it sees it (Activity::longPressSpotAt()).
// GestureEventManager decides from it which binding answers the press.
enum class LongPressSpot : uint8_t {
  // Nothing of the screen's own: the long-tap zone the press lies in answers.
  Zone,
  // Something the screen acts on itself, as a tap on it would (a link): no binding claims the press.
  Screen,
  // A word of the page: the "Long tap on text" binding answers, and when that is left alone, the zone.
  Text,
};
