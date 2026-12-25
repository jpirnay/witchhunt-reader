// UsbHostReturn (lib/hal/UsbHostReturn.h): when the reader leaves the USB bus for a moment, so that a computer back
// from standby takes it up again. HalGPIO::updateUsbState() asks it once per loop pass; these tests replay such passes.

#include <gtest/gtest.h>

#include "hal/UsbHostReturn.h"

namespace {

using Step = UsbHostReturn::Step;

constexpr unsigned long kPassMs = 10;

struct Loop {
  UsbHostReturn usb;
  unsigned long now = 1000;
  int detaches = 0;
  int attaches = 0;
  unsigned long detachedAt = 0;
  unsigned long attachedAt = 0;

  void pass(const bool link, const bool reads) {
    switch (usb.update(link, reads, now)) {
      case Step::Detach:
        detaches++;
        detachedAt = now;
        break;
      case Step::Attach:
        attaches++;
        attachedAt = now;
        break;
      case Step::None:
        break;
    }
    now += kPassMs;
  }

  // `ms` of loop passes that all see the same.
  void run(const bool link, const bool reads, const unsigned long ms) {
    for (unsigned long t = 0; t < ms; t += kPassMs) pass(link, reads);
  }

  // The computer sleeps: no frames, and the idle loop halts the chip between two passes.
  void standby(const unsigned long ms) {
    for (unsigned long t = 0; t < ms; t += kPassMs) {
      pass(false, false);
      usb.noteSlept();
    }
  }
};

TEST(UsbHostReturn, AComputerBackFromStandbySeesTheReaderLeaveAndComeBackOnce) {
  Loop loop;
  loop.run(true, true, 5000);
  loop.standby(34000);
  const unsigned long back = loop.now;
  loop.run(true, false, 60000);
  EXPECT_EQ(1, loop.detaches);
  EXPECT_EQ(1, loop.attaches);
  EXPECT_EQ(back + UsbHostReturn::kSettleMs, loop.detachedAt);
  EXPECT_EQ(loop.detachedAt + UsbHostReturn::kDetachedMs, loop.attachedAt);
}

TEST(UsbHostReturn, EveryStandbyIsAnswered) {
  Loop loop;
  loop.run(true, false, 1000);
  for (int i = 0; i < 3; ++i) {
    loop.standby(5000);
    loop.run(true, false, 20000);
  }
  EXPECT_EQ(3, loop.detaches);
  EXPECT_EQ(3, loop.attaches);
}

TEST(UsbHostReturn, TheLinkCountsAsUpWhileTheHostTakesTheReaderUpAgain) {
  // No frames come between the detach and the host's reset of the port: a chip that slept then would answer nothing.
  Loop loop;
  loop.run(true, false, 1000);
  loop.standby(5000);
  loop.run(true, false, UsbHostReturn::kSettleMs);
  EXPECT_FALSE(loop.usb.holdsLink());
  loop.pass(true, false);
  ASSERT_EQ(1, loop.detaches);
  EXPECT_TRUE(loop.usb.holdsLink());
  loop.run(false, false, UsbHostReturn::kDetachedMs + 1000);
  EXPECT_EQ(1, loop.attaches);
  EXPECT_TRUE(loop.usb.holdsLink());
  loop.run(false, false, UsbHostReturn::kEnumerateMs);
  EXPECT_FALSE(loop.usb.holdsLink());  // the host never came: the reader may sleep
}

TEST(UsbHostReturn, AHostThatReadsKeepsItsLink) {
  // A system that parks an idle port, and wakes it because a program opened it: the link works, leave it alone.
  Loop loop;
  loop.run(true, false, 1000);
  loop.standby(5000);
  loop.run(true, false, 200);
  loop.pass(true, true);
  loop.run(true, false, 60000);
  EXPECT_EQ(0, loop.detaches);
}

TEST(UsbHostReturn, AReadFromBeforeTheReturnSaysNothing) {
  // The flag stays set until somebody clears it; the one of the first pass can be older than the standby.
  Loop loop;
  loop.run(true, false, 1000);
  loop.standby(5000);
  loop.pass(true, true);
  loop.run(true, false, 60000);
  EXPECT_EQ(1, loop.detaches);
}

TEST(UsbHostReturn, ALinkThatDropsWhileItSettlesStartsAnew) {
  Loop loop;
  loop.run(true, false, 1000);
  loop.standby(5000);
  loop.run(true, false, UsbHostReturn::kSettleMs / 2);
  loop.run(false, false, 100);
  const unsigned long back = loop.now;
  loop.run(true, false, 60000);
  EXPECT_EQ(1, loop.detaches);
  EXPECT_EQ(back + UsbHostReturn::kSettleMs, loop.detachedAt);
}

TEST(UsbHostReturn, AReaderThatNeverSleptIsLeftAlone) {
  Loop loop;
  loop.run(true, false, 5000);
  loop.run(false, false, 60000);
  loop.run(true, false, 60000);
  EXPECT_EQ(0, loop.detaches);
}

TEST(UsbHostReturn, TheFirstPlugOfASleepingReaderIsLeftAlone) {
  // It slept on battery since boot: the host is enumerating it right now.
  Loop loop;
  loop.standby(60000);
  loop.run(true, false, 60000);
  EXPECT_EQ(0, loop.detaches);
}

TEST(UsbHostReturn, TheClockMayWrap) {
  Loop loop;
  loop.now = static_cast<unsigned long>(-1) - 6400;
  loop.run(true, false, 1000);
  loop.standby(5000);
  loop.run(true, false, 60000);
  EXPECT_EQ(1, loop.detaches);
  EXPECT_EQ(1, loop.attaches);
}

}  // namespace
