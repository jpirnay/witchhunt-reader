// An answer from the network collected in memory (HttpDownloader::fetchUrl into a string): it may not outgrow its
// limit or the heap, where a string that cannot grow restarts the device.

#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "BoundedText.h"

namespace {

bool append(std::string& out, const std::string& piece, const size_t maxBytes) {
  return BoundedText::append(out, reinterpret_cast<const uint8_t*>(piece.data()), piece.size(), maxBytes);
}

TEST(BoundedText, CollectsPiecesUpToTheLimit) {
  std::string out;
  EXPECT_TRUE(append(out, "abcd", 8));
  EXPECT_TRUE(append(out, "efgh", 8));
  EXPECT_EQ(out, "abcdefgh");
}

TEST(BoundedText, RefusesThePieceThatPassesTheLimit) {
  std::string out;
  ASSERT_TRUE(append(out, "abcd", 8));
  EXPECT_FALSE(append(out, "efghi", 8));
  EXPECT_EQ(out, "abcd");
  // Nothing wraps around when the text is at its limit, or already past it.
  EXPECT_FALSE(append(out, "e", 4));
  EXPECT_FALSE(append(out, "e", 2));
  EXPECT_TRUE(append(out, "", 4));
}

TEST(BoundedText, RefusesWhatTheHeapHasNoBlockFor) {
  std::string out;
  ASSERT_TRUE(append(out, std::string(1000, 'x'), 64 * 1024));
  const HostLargestFreeBlock fragmented(1500);
  EXPECT_FALSE(append(out, std::string(1500, 'y'), 64 * 1024));
  EXPECT_EQ(out, std::string(1000, 'x'));
}

}  // namespace
