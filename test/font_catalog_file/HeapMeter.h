#pragma once

#include <cstddef>

// What the code under test holds on the heap, while a HeapMeter stands: the most at once, past what was held when it
// was made. What the in-memory card takes for its own files (HalFile::atWork) does not count.
class HeapMeter {
 public:
  HeapMeter();
  ~HeapMeter();
  HeapMeter(const HeapMeter&) = delete;
  HeapMeter& operator=(const HeapMeter&) = delete;

  static size_t peak();
  static size_t held();
  // Every nothrow allocation from now on fails.
  static void refuse(bool on);
};
