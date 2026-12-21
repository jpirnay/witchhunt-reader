#pragma once

// What a 16-level sleep picture owes the panel, kept on the card across deep sleep (the Picco's SE0400).
//
// Such a picture drives its pixels further toward black than toward white, and the driver returns the difference before
// the next frame (Ssd2677Driver::exitGray16()). It needs the picture's levels for that, which deep sleep loses from
// PSRAM: a sleep picture's drive then stays on the panel and adds up sleep after sleep. So the levels go to the card,
// and the drive goes back just before the next sleep picture, not at the wake: it takes up to three refreshes, which
// nobody waits for on the way to sleep. A panel that owes nothing this way has none of this in its build
// (HalDisplay::kMayOweGray16Drive).
namespace SleepPictureDrive {

// The picture last drawn is still up and deep sleep is next: writes what it owes. Nothing when it was drawn in fewer
// levels; what an earlier picture owes then stays on the card.
void keepOverSleep();

// The next frame is a 16-level picture: hands the driver what the last one owes, and takes it off the card.
void giveBackWithNextFrame();

}  // namespace SleepPictureDrive
