#pragma once

#include <cstddef>
#include <new>

// Where every screen's memory comes from: the base of Activity.
//
// The heap may have no room for a screen, and the build has no exceptions: a failed `new` restarts the device. This one
// tells the reader ("Not enough memory", over whatever screen is there) and gives null, and a new-expression that gets
// null from its class's own `new` constructs nothing. So std::make_unique<SomeActivity>(...) may come back empty, for
// every activity there is and without a check at each place that opens one: hand it on as it is.
// Activity::startActivityForResult() and ActivityManager::replaceActivity() then stay where they are. Only code that
// uses the new screen before it opens it, or changes something for it, has to ask: it makes the screen with
// makeUniqueNoThrow, which says that it may be empty (cppcheck takes make_unique's for never null). Loop task only, as
// navigation is.
//
// Only the screen itself. A screen whose onEnter() takes more than a little (rows, labels) says how much in
// Activity::heapToEnter(), and the manager asks hasRoomFor() before it opens it: one without room is dropped, and is an
// empty pointer from there on. What a constructor allocates is as any other allocation.
//
// matcha-reader PR #1162 (Eszter Schuffert) keeps its main screens from restarting so, with one check a screen.
class ScreenMemory {
 public:
  // What a screen takes from the heap as it opens, itself not counted.
  struct HeapNeed {
    size_t total = 0;
    size_t block = 0;  // the largest single piece of it
  };
  // Whether the heap holds `need`, and room beside it to draw the screen. If not, the reader is told as above.
  static bool hasRoomFor(const HeapNeed& need);

  static void* operator new(size_t size) noexcept;
  static void* operator new(size_t size, const std::nothrow_t&) noexcept { return operator new(size); }
  static void operator delete(void* screen) noexcept;

 protected:
  ~ScreenMemory() = default;
};
