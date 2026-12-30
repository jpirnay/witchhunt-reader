#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>

#include "TouchGate.h"

namespace {

using TouchGate::Reach;
using TouchGate::reach;
using TouchGate::readerOwnsScreen;

// Whatever Touch Navigation says and whatever is on top: the way back must not depend on where the reader is.
TEST(TouchGate, TouchLockLeavesOnlyTheLightDrawersPull) {
  for (const bool navigationOn : {false, true}) {
    for (const bool readerOnTop : {false, true}) {
      EXPECT_EQ(reach(/*touchLocked=*/true, navigationOn, readerOnTop, /*drawerOnTop=*/false), Reach::LightDrawerPull)
          << "navigation " << navigationOn << " reader " << readerOnTop;
    }
  }
}

// Its button lifts the lock, and its bars and switches work meanwhile.
TEST(TouchGate, TheLightDrawerKeepsTouchUnderTouchLock) {
  for (const bool navigationOn : {false, true}) {
    for (const bool belowIsReader : {false, true}) {
      const bool readerOnTop = readerOwnsScreen(/*topIsReader=*/false, /*topIsOverlay=*/true, belowIsReader);
      EXPECT_EQ(reach(/*touchLocked=*/true, navigationOn, readerOnTop, /*drawerOnTop=*/true), Reach::Everything)
          << "navigation " << navigationOn << " over a book " << belowIsReader;
    }
  }
}

// MappedInputManager compares them: each lets through what the one before it does.
TEST(TouchGate, TheReachesAreInOrder) {
  EXPECT_LT(Reach::Nothing, Reach::LightDrawerPull);
  EXPECT_LT(Reach::LightDrawerPull, Reach::Everything);
}

TEST(TouchGate, TheReaderOnTopKeepsTouchWithNavigationOff) {
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/false, /*readerOnTop=*/true, false), Reach::Everything);
}

// Its menu, contents and dictionary are not the reader on top: they follow Touch Navigation.
TEST(TouchGate, OtherScreensFollowTouchNavigation) {
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/false, /*readerOnTop=*/false, false), Reach::Nothing);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/true, /*readerOnTop=*/false, false), Reach::Everything);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/true, /*readerOnTop=*/true, false), Reach::Everything);
}

TEST(TouchGate, TheReaderOwnsTheScreenWhateverIsBelowIt) {
  for (const bool belowIsReader : {false, true}) {
    EXPECT_TRUE(readerOwnsScreen(/*topIsReader=*/true, /*topIsOverlay=*/false, belowIsReader));
  }
}

// The light drawer pulled down over a page: Touch Navigation off must not leave it without touch, as it did when the
// gate asked only for the reader on top.
TEST(TouchGate, AnOverlayOverTheReaderTakesTouchWithNavigationOff) {
  const bool readerOnTop = readerOwnsScreen(/*topIsReader=*/false, /*topIsOverlay=*/true, /*belowIsReader=*/true);
  EXPECT_TRUE(readerOnTop);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/false, readerOnTop, /*drawerOnTop=*/true), Reach::Everything);
}

// The same drawer over Home or a menu is part of that screen, which Touch Navigation governs.
TEST(TouchGate, AnOverlayElsewhereFollowsTouchNavigation) {
  const bool readerOnTop = readerOwnsScreen(/*topIsReader=*/false, /*topIsOverlay=*/true, /*belowIsReader=*/false);
  EXPECT_FALSE(readerOnTop);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/false, readerOnTop, /*drawerOnTop=*/true), Reach::Nothing);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/true, readerOnTop, /*drawerOnTop=*/true), Reach::Everything);
}

// The screens the reader opens (menu, contents, dictionary) are no overlays: Touch Navigation off still silences them.
TEST(TouchGate, TheReadersOwnScreensAreNotItsOverlays) {
  const bool readerOnTop = readerOwnsScreen(/*topIsReader=*/false, /*topIsOverlay=*/false, /*belowIsReader=*/true);
  EXPECT_FALSE(readerOnTop);
  EXPECT_EQ(reach(false, /*touchNavigationOn=*/false, readerOnTop, /*drawerOnTop=*/false), Reach::Nothing);
}

// --- What can switch Touch Lock off again
// ------------------------------------------------------------------------------

// Stand-ins for the BUTTON_ACTION values: the gate is handed them, so any distinct numbers do.
constexpr uint8_t kConfirm = 40;
constexpr uint8_t kToggleLock = 41;
constexpr uint8_t kPageForward = 1;
constexpr uint8_t kBack = 39;

bool liftable(const bool fixedConfirmKey, std::initializer_list<uint8_t> keyActions, const bool slideSwitchIsTouch,
              const bool lightDrawer = false) {
  TouchGate::LockEscapes escapes;
  escapes.lightDrawer = lightDrawer;
  escapes.fixedConfirmKey = fixedConfirmKey;
  escapes.keyActions = keyActions.begin();
  escapes.keyActionCount = keyActions.size();
  escapes.slideSwitchIsTouch = slideSwitchIsTouch;
  return TouchGate::lockCanBeLifted(escapes, kConfirm, kToggleLock);
}

// A Confirm key, or a Home key in its place (X3, X4, X4 Pro, T5S3, Murphy): the Touch Lock row in Settings is always
// a key away, whatever the keys are bound to.
TEST(TouchLockEscape, AFixedConfirmKeyIsAlwaysAWayOut) {
  EXPECT_TRUE(liftable(/*fixedConfirmKey=*/true, {kPageForward, kBack}, /*slideSwitchIsTouch=*/false));
}

// Keys like the BOOX Picco's: Power, Up and Down, and a short Power is Confirm only by default.
TEST(TouchLockEscape, AKeyBoundToConfirmIsAWayOut) {
  EXPECT_TRUE(liftable(false, {kConfirm, kBack, kPageForward}, false));
}

TEST(TouchLockEscape, AKeyBoundToToggleTouchLockIsAWayOut) {
  EXPECT_TRUE(liftable(false, {kPageForward, kBack, kToggleLock}, false));
}

TEST(TouchLockEscape, TheSlideSwitchSetToTouchIsAWayOut) {
  EXPECT_TRUE(liftable(false, {kPageForward, kBack}, /*slideSwitchIsTouch=*/true));
}

// A lit board with no key for it, the BOOX Picco with its short Power bound to something else: the drawer's button.
TEST(TouchLockEscape, TheLightDrawerIsAWayOut) {
  EXPECT_TRUE(liftable(false, {kPageForward, kBack}, /*slideSwitchIsTouch=*/false, /*lightDrawer=*/true));
}

// No light, no key on Confirm or Toggle Touch Lock, no slide switch on touch: once touch is off, nothing
// could switch it on again, and the lock was saved and came back at every boot.
TEST(TouchLockEscape, NoWayOutWithoutAKeyOrTheSwitch) {
  EXPECT_FALSE(liftable(false, {kPageForward, kBack, kPageForward}, false));
  EXPECT_FALSE(liftable(false, {}, false));
}

}  // namespace
