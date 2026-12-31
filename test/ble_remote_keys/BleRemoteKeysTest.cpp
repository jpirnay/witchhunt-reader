// A Bluetooth LE remote's keys as Page Forward / Page Back presses (src/BleRemoteKeys.h).

#include <gtest/gtest.h>

#include "BleRemoteKeys.h"

using BleRemoteKeys::Edge;
using BleRemoteKeys::Press;
using BleRemoteKeys::Router;
using BleRemoteKeys::Target;

namespace {

Edge press(const uint32_t code, const uint32_t atMs, const uint8_t keycode) {
  return Edge{code, true, false, atMs, keycode};
}
Edge release(const uint32_t code, const uint32_t atMs, const bool wasRest = false) {
  return Edge{code, false, wasRest, atMs, 0};
}

}  // namespace

// The keys CrossPoint's remotes turn pages with (lib/BlePageTurner, pageActionFor): Enter, Backspace and the consumer
// track keys too, and Volume Up forward as there.
TEST(BleRemoteKeys, KeyboardAndConsumerKeysTurnPages) {
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x4F), Target::PageForward);  // Right Arrow
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x51), Target::PageForward);  // Down Arrow
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x4E), Target::PageForward);  // Page Down
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x2C), Target::PageForward);  // Space
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x28), Target::PageForward);  // Enter
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0xE9), Target::PageForward);  // Volume Up
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0xB5), Target::PageForward);  // Scan Next Track
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x50), Target::PageBack);     // Left Arrow
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x52), Target::PageBack);     // Up Arrow
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x4B), Target::PageBack);     // Page Up
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x2A), Target::PageBack);     // Backspace
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0xEA), Target::PageBack);     // Volume Down
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0xB6), Target::PageBack);     // Scan Previous Track
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x04), Target::None);         // 'a'
  EXPECT_EQ(BleRemoteKeys::targetForUsage(0x00), Target::None);
}

// The Free2 (Kobo/PC firmware, left/right mode) as measured on an X4 Pro: report 1, byte 2, release 56-90 ms after
// the press.
TEST(BleRemoteKeys, Free2TapIsOnePressAtItsRelease) {
  Router router;
  router.setRemote("Free2-M");
  Press out{};
  EXPECT_FALSE(router.feed(press(0x010250, 1984623, 0x50), out));
  ASSERT_TRUE(router.feed(release(0x010250, 1984713), out));
  EXPECT_EQ(out.target, Target::PageBack);
  EXPECT_FALSE(out.hold);
  EXPECT_EQ(out.atMs, 1984713u);
  EXPECT_FALSE(router.feed(press(0x01024F, 1986363, 0x4F), out));
  ASSERT_TRUE(router.feed(release(0x01024F, 1986423), out));
  EXPECT_EQ(out.target, Target::PageForward);
}

TEST(BleRemoteKeys, HoldFromTheHardwareButtonsThreshold) {
  Router router;
  Press out{};
  router.feed(press(0x01024F, 1000, 0x4F), out);
  ASSERT_TRUE(router.feed(release(0x01024F, 1000 + BleRemoteKeys::kHoldMs - 1), out));
  EXPECT_FALSE(out.hold);
  router.feed(press(0x01024F, 5000, 0x4F), out);
  ASSERT_TRUE(router.feed(release(0x01024F, 5000 + BleRemoteKeys::kHoldMs), out));
  EXPECT_TRUE(out.hold);
  router.feed(press(0x01024F, 9000, 0x4F), out);
  ASSERT_TRUE(router.feed(release(0x01024F, 10200), out));
  EXPECT_TRUE(out.hold);
  EXPECT_EQ(out.atMs, 10200u);
}

TEST(BleRemoteKeys, NothingForAStatusByteAStrayReleaseOrAnUnknownKey) {
  Router router;
  Press out{};
  router.feed(press(0x010250, 100, 0x50), out);
  EXPECT_FALSE(router.feed(release(0x010250, 160, /*wasRest=*/true), out));
  EXPECT_FALSE(router.feed(release(0x010250, 200), out));  // that press is over
  EXPECT_FALSE(router.feed(release(0x010251, 300), out));  // never pressed
  router.feed(press(0x010204, 400, 0x04), out);            // 'a'
  EXPECT_FALSE(router.feed(release(0x010204, 460), out));
}

TEST(BleRemoteKeys, ASecondPressTakesOver) {
  Router router;
  Press out{};
  router.feed(press(0x010250, 100, 0x50), out);
  router.feed(press(0x01024F, 150, 0x4F), out);
  EXPECT_FALSE(router.feed(release(0x010250, 200), out));
  ASSERT_TRUE(router.feed(release(0x01024F, 210), out));
  EXPECT_EQ(out.target, Target::PageForward);
}

// The SDK's profiles: the Free3's third button by its raw code under any report id, the BOOX Keypage's codes on
// report 3 only; anything else falls back to the decoded key. The Free3's third button is its chapter key (CrossPoint
// turns chapters on it): a hold of Page Forward on a tap, of Page Back on its own hold code, however short the press.
TEST(BleRemoteKeys, ProfilesDecideByRawCode) {
  Router router;
  Press out{};
  router.setRemote("Free3-R");
  router.feed(press(0x050102, 100, 0), out);
  ASSERT_TRUE(router.feed(release(0x050102, 150), out));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_TRUE(out.hold);
  router.feed(press(0x000008, 200, 0), out);
  ASSERT_TRUE(router.feed(release(0x000008, 250), out));
  EXPECT_EQ(out.target, Target::PageBack);
  EXPECT_TRUE(out.hold);
  router.feed(press(0x01024F, 300, 0x4F), out);  // its page buttons: the keyboard decode
  ASSERT_TRUE(router.feed(release(0x01024F, 360), out));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_FALSE(out.hold);

  router.setRemote("BOOX Keypage");
  router.feed(press(0x030002, 400, 0), out);
  ASSERT_TRUE(router.feed(release(0x030002, 450), out));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_FALSE(out.hold);
  router.feed(press(0x030008, 500, 0), out);
  ASSERT_TRUE(router.feed(release(0x030008, 550), out));
  EXPECT_EQ(out.target, Target::PageBack);
  EXPECT_FALSE(out.hold);
  router.feed(press(0x020002, 600, 0), out);  // another report id: not the profile's
  EXPECT_FALSE(router.feed(release(0x020002, 650), out));
}

TEST(BleRemoteKeys, ANewRemoteForgetsAPressInFlight) {
  Router router;
  Press out{};
  router.setRemote("Free2-M");
  router.feed(press(0x010250, 100, 0x50), out);
  router.setRemote(nullptr);
  EXPECT_FALSE(router.feed(release(0x010250, 160), out));
}

// --- Taught keys (BleRemoteKeyTable.h) and Swap Remote Keys ---

namespace {

using BleRemoteKeys::CaughtKey;
using BleRemoteKeys::KeyTable;
using BleRemoteKeys::Slot;

// One press and its release, 60 ms apart (a tap) unless told otherwise; the press the router made of it.
bool tap(Router& router, const uint32_t code, const uint8_t keycode, Press& out, const uint32_t heldMs = 60) {
  static uint32_t now = 100000;
  now += 1000;
  router.feed(press(code, now, keycode), out);
  return router.feed(release(code, now + heldMs), out);
}

}  // namespace

// The Free2 on its Kobo/PC firmware: right key Left Arrow (0x010250), left key Right Arrow (0x01024F).
constexpr uint32_t kFree2Right = 0x010250;
constexpr uint32_t kFree2Left = 0x01024F;

TEST(BleRemoteKeys, ATaughtKeyPressesItsSlotsButton) {
  Router router;
  router.setRemote("Free2-M");
  KeyTable keys;
  keys.learn(Slot::PageForward, kFree2Right, 0x50);
  keys.learn(Slot::PageBack, kFree2Left, 0x4F);
  router.setKeys(keys);
  Press out{};
  ASSERT_TRUE(tap(router, kFree2Right, 0x50, out));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_FALSE(out.hold);
  ASSERT_TRUE(tap(router, kFree2Left, 0x4F, out));
  EXPECT_EQ(out.target, Target::PageBack);
  // A taught key held long is the button's long press, as a built-in one.
  ASSERT_TRUE(tap(router, kFree2Right, 0x50, out, BleRemoteKeys::kHoldMs));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_TRUE(out.hold);
}

// A video-app remote that describes itself as a touch screen: the SDK names a swipe by its direction, with that arrow
// key beside it, and a tap by its place alone (freeink-sdk, TouchGesture.h).
TEST(BleRemoteKeys, SwipesTurnPagesAndATapWaitsToBeTaught) {
  constexpr uint32_t kSwipeRight = 0x02FE01, kSwipeLeft = 0x02FE02, kSwipeUp = 0x02FE03, kSwipeDown = 0x02FE04;
  constexpr uint32_t kTapCentre = 0x02FE14;
  Router router;
  router.setRemote("Remote");
  Press out{};
  ASSERT_TRUE(tap(router, kSwipeRight, 0x4F, out));
  EXPECT_EQ(out.target, Target::PageForward);
  ASSERT_TRUE(tap(router, kSwipeDown, 0x51, out));
  EXPECT_EQ(out.target, Target::PageForward);
  ASSERT_TRUE(tap(router, kSwipeLeft, 0x50, out));
  EXPECT_EQ(out.target, Target::PageBack);
  ASSERT_TRUE(tap(router, kSwipeUp, 0x52, out));
  EXPECT_EQ(out.target, Target::PageBack);
  EXPECT_FALSE(tap(router, kTapCentre, 0, out));

  KeyTable keys;
  keys.learn(Slot::Back, kTapCentre, 0);
  router.setKeys(keys);
  ASSERT_TRUE(tap(router, kTapCentre, 0, out));
  EXPECT_EQ(out.target, Target::Back);
  ASSERT_TRUE(tap(router, kSwipeRight, 0x4F, out));
  EXPECT_EQ(out.target, Target::PageForward);
}

// Teaching one of the Free2's reversed keys must not leave both turning forward (CrossPoint's maps do until the second
// is taught): the taught key takes the built-in ones' place in its slot, so the other key is silent until taught.
TEST(BleRemoteKeys, ATaughtKeyTakesTheBuiltInKeysPlace) {
  Router router;
  router.setRemote("Free2-M");
  KeyTable keys;
  keys.learn(Slot::PageForward, kFree2Right, 0x50);
  router.setKeys(keys);
  Press out{};
  ASSERT_TRUE(tap(router, kFree2Right, 0x50, out));
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_FALSE(tap(router, kFree2Left, 0x4F, out));  // Right Arrow: built-in Page Forward, a taught key's slot now
  EXPECT_FALSE(tap(router, 0x010251, 0x51, out));    // Down Arrow: built-in Page Forward too, also replaced
  ASSERT_TRUE(tap(router, 0x010252, 0x52, out));     // Up Arrow: built-in Page Back, a slot nothing was taught to
  EXPECT_EQ(out.target, Target::PageBack);
}

TEST(BleRemoteKeys, HoldSlotsAndConfirmAndBack) {
  Router router;
  router.setRemote("Free3-R");
  KeyTable keys;
  keys.learn(Slot::PageForwardHold, 0x020101, 0);
  keys.learn(Slot::Confirm, 0x020102, 0);
  keys.learn(Slot::Back, 0x020104, 0);
  router.setKeys(keys);
  Press out{};
  ASSERT_TRUE(tap(router, 0x020101, 0, out));  // a tap of a hold slot's key is a long press however short
  EXPECT_EQ(out.target, Target::PageForward);
  EXPECT_TRUE(out.hold);
  ASSERT_TRUE(tap(router, 0x020102, 0, out));
  EXPECT_EQ(out.target, Target::Confirm);
  ASSERT_TRUE(tap(router, 0x020104, 0, out));
  EXPECT_EQ(out.target, Target::Back);
  // The Free3's third button: the SDK profile's held Page Forward, whose slot a taught key now holds.
  EXPECT_FALSE(tap(router, 0x050102, 0, out));
  // Its hold code is Page Back held: no key taught there, so the profile still decides.
  ASSERT_TRUE(tap(router, 0x000008, 0, out));
  EXPECT_EQ(out.target, Target::PageBack);
  EXPECT_TRUE(out.hold);
}

// Swap Remote Keys turns the built-in keys round, before the taught keys' check: with it on, a Free2 whose right key
// alone was taught still turns back on its left key.
TEST(BleRemoteKeys, SwapTurnsOnlyTheBuiltInKeys) {
  Router router;
  router.setRemote("Free2-M");
  router.setSwap(true);
  Press out{};
  ASSERT_TRUE(tap(router, kFree2Right, 0x50, out));  // Left Arrow, swapped
  EXPECT_EQ(out.target, Target::PageForward);
  ASSERT_TRUE(tap(router, kFree2Left, 0x4F, out));
  EXPECT_EQ(out.target, Target::PageBack);

  KeyTable keys;
  keys.learn(Slot::PageForward, kFree2Right, 0x50);
  router.setKeys(keys);
  ASSERT_TRUE(tap(router, kFree2Right, 0x50, out));  // taught: not swapped again
  EXPECT_EQ(out.target, Target::PageForward);
  ASSERT_TRUE(tap(router, kFree2Left, 0x4F, out));  // built in, swapped to Page Back, whose slot is free
  EXPECT_EQ(out.target, Target::PageBack);
}

TEST(BleRemoteKeys, AKeyStandsInForOneButton) {
  KeyTable keys;
  keys.learn(Slot::PageForward, kFree2Right, 0x50);
  keys.learn(Slot::Confirm, kFree2Right, 0x50);
  EXPECT_FALSE(keys.learned(Slot::PageForward));
  EXPECT_TRUE(keys.learned(Slot::Confirm));
  EXPECT_EQ(keys.slotOf(kFree2Right), static_cast<int>(Slot::Confirm));
  EXPECT_EQ(keys.slotOf(0), -1);
  keys.clear(Slot::Confirm);
  EXPECT_FALSE(keys.any());
}

TEST(BleRemoteKeys, SetKeysForgetsAPressInFlight) {
  Router router;
  Press out{};
  router.feed(press(0x01024F, 100, 0x4F), out);
  router.setKeys(KeyTable{});
  EXPECT_FALSE(router.feed(release(0x01024F, 160), out));
  router.feed(press(0x01024F, 200, 0x4F), out);
  router.forgetPress();
  EXPECT_FALSE(router.feed(release(0x01024F, 260), out));
}

// The Remote Keys screen catches any key, one it would not press anything with too, at its release; a status byte's
// release does not count.
TEST(BleRemoteKeys, TheCatcherTakesAnyWholePress) {
  BleRemoteKeys::Catcher catcher;
  CaughtKey key;
  EXPECT_FALSE(catcher.feed(release(0x010204, 50), key));  // a release from before the catch
  EXPECT_FALSE(catcher.feed(press(0x010204, 100, 0x04), key));
  ASSERT_TRUE(catcher.feed(release(0x010204, 160), key));
  EXPECT_EQ(key.code, 0x010204u);
  EXPECT_EQ(key.keycode, 0x04);
  catcher.feed(press(0x030001, 200, 0), key);
  EXPECT_FALSE(catcher.feed(release(0x030001, 260, /*wasRest=*/true), key));
  catcher.feed(press(0x050102, 300, 0), key);
  ASSERT_TRUE(catcher.feed(release(0x050102, 2000), key));
  EXPECT_EQ(key.code, 0x050102u);
  EXPECT_EQ(key.keycode, 0);
}
