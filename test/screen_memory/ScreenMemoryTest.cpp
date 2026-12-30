// A screen the heap has no room for (src/activities/ScreenMemory.h): std::make_unique gives an empty pointer and the
// reader is told, where the build without exceptions would restart the device.

#include <Memory.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include "activities/ScreenMemory.h"
#include "util/ToggleNotice.h"

namespace {
bool heapFull = false;
int constructed = 0;
int destroyed = 0;
int notices = 0;
std::string noticeText;
ToggleNotice::Stays noticeStays = ToggleNotice::Stays::Briefly;
}  // namespace

// The screens' memory comes from the non-throwing form; the test program's own from the other.
void* operator new(const size_t size, const std::nothrow_t&) noexcept { return heapFull ? nullptr : std::malloc(size); }

namespace ToggleNotice {
void showMessage(const char* text, const Stays stays, bool, void (*)()) {
  notices++;
  noticeText = text;
  noticeStays = stays;
}
}  // namespace ToggleNotice

namespace {

// As Activity is built, and a screen on it: a virtual destructor, a name by value, a second base beside it.
class Screen : public ScreenMemory {
 public:
  explicit Screen(std::string name) : name_(std::move(name)) { constructed++; }
  virtual ~Screen() { destroyed++; }
  std::string name_;
};

struct Callbacks {
  virtual ~Callbacks() = default;
  int calls = 0;
};

class BookScreen final : public Screen, public Callbacks {
 public:
  BookScreen(std::string name, std::unique_ptr<int> book) : Screen(std::move(name)), book_(std::move(book)) {}
  std::unique_ptr<int> book_;
};

class ScreenMemoryTest : public testing::Test {
 protected:
  void SetUp() override {
    heapFull = false;
    constructed = destroyed = notices = 0;
    noticeText.clear();
  }
  void TearDown() override { heapFull = false; }
};

TEST_F(ScreenMemoryTest, AScreenWithoutRoomIsAnEmptyPointerAndTheReaderIsTold) {
  auto book = std::make_unique<int>(7);
  heapFull = true;
  const std::unique_ptr<Screen> screen = std::make_unique<BookScreen>("Book", std::move(book));
  heapFull = false;

  EXPECT_FALSE(screen);
  EXPECT_EQ(constructed, 0);
  EXPECT_EQ(notices, 1);
  EXPECT_EQ(noticeText, "Not enough memory");
  // Over another screen too: the one on the way to it leaves next.
  EXPECT_EQ(noticeStays, ToggleNotice::Stays::MustBeSeen);
  // Not taken: a constructor that did not run moved nothing out of what it was given.
  ASSERT_TRUE(book);
  EXPECT_EQ(*book, 7);
}

TEST_F(ScreenMemoryTest, TheFormThatSaysItMayBeEmptyIsTheSame) {
  heapFull = true;
  const std::unique_ptr<Screen> refused = makeUniqueNoThrow<Screen>("Menu");
  heapFull = false;
  EXPECT_FALSE(refused);
  EXPECT_EQ(notices, 1);

  const std::unique_ptr<Screen> opened = makeUniqueNoThrow<Screen>("Menu");
  EXPECT_TRUE(opened);
  EXPECT_EQ(notices, 1);
}

// What a screen says it opens with is asked for before it opens: the heap in all, and its largest block.
TEST_F(ScreenMemoryTest, WhatAScreenOpensWithIsAskedForBefore) {
  {
    const HostFreeHeap free(20000);
    const HostLargestFreeBlock largest(8000);
    EXPECT_TRUE(ScreenMemory::hasRoomFor({}));
    EXPECT_TRUE(ScreenMemory::hasRoomFor({9000, 4000}));
    EXPECT_EQ(notices, 0);

    EXPECT_FALSE(ScreenMemory::hasRoomFor({9000, 8000})) << "no block that large";
    EXPECT_FALSE(ScreenMemory::hasRoomFor({19000, 4000})) << "nothing left to draw the screen with";
    EXPECT_EQ(notices, 2);
    EXPECT_EQ(noticeText, "Not enough memory");
    EXPECT_EQ(noticeStays, ToggleNotice::Stays::MustBeSeen);
  }
  // A screen that says nothing opens as before, however little there is.
  const HostFreeHeap free(100);
  const HostLargestFreeBlock largest(100);
  EXPECT_TRUE(ScreenMemory::hasRoomFor({}));
  EXPECT_EQ(notices, 2);
}

TEST_F(ScreenMemoryTest, AScreenWithRoomOpensAndGoesAsAnyOther) {
  std::unique_ptr<Screen> screen = std::make_unique<BookScreen>("Book", std::make_unique<int>(7));
  ASSERT_TRUE(screen);
  EXPECT_EQ(screen->name_, "Book");
  EXPECT_EQ(notices, 0);
  screen.reset();  // through the base, as ActivityManager lets a screen go
  EXPECT_EQ(constructed, 1);
  EXPECT_EQ(destroyed, 1);
}

}  // namespace
