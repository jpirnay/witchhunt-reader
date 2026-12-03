#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "MdHeadingRecords.h"

namespace {
template <typename T>
void put(std::string& s, const T v) {
  s.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

std::string bytesOf(const std::vector<MdHeading>& headings) {
  FsFile f = FsFile::forReadWrite();
  MdHeadingRecords::write(f, headings);
  f.seek(0);
  std::string bytes(f.size(), '\0');
  f.read(bytes.data(), bytes.size());
  return bytes;
}

// One heading's record, hand-built.
std::string oneRecord(const uint8_t level, const uint16_t length, const std::string& title) {
  std::string s;
  put<uint32_t>(s, 1);
  put<uint32_t>(s, 0);
  put<uint8_t>(s, level);
  put<uint16_t>(s, length);
  s += title;
  return s;
}
}  // namespace

TEST(MdHeadingRecordsTest, RoundTripsOffsetsLevelsAndTitles) {
  const std::vector<MdHeading> in = {{0, 1, "One"},
                                     {1234567, 2,
                                      "\xC3\x9C"
                                      "ber"},
                                     {70000, 3, ""}};
  FsFile f = FsFile::forReadWrite();
  MdHeadingRecords::write(f, in);
  f.seek(0);
  std::vector<MdHeading> out = {{9, 1, "stale"}};
  ASSERT_TRUE(MdHeadingRecords::read(f, out));
  EXPECT_EQ(out, in);
}

TEST(MdHeadingRecordsTest, AnEmptyListRoundTrips) {
  FsFile f = FsFile::forReadWrite();
  MdHeadingRecords::write(f, {});
  f.seek(0);
  std::vector<MdHeading> out = {{9, 1, "stale"}};
  ASSERT_TRUE(MdHeadingRecords::read(f, out));
  EXPECT_TRUE(out.empty());
}

TEST(MdHeadingRecordsTest, RejectsATruncatedRecord) {
  std::string bytes = bytesOf({{0, 1, "One"}, {40, 2, "Two"}});
  bytes.pop_back();
  FsFile f = FsFile::fromString(bytes);
  std::vector<MdHeading> out;
  EXPECT_FALSE(MdHeadingRecords::read(f, out));
}

TEST(MdHeadingRecordsTest, RejectsAnOverlongTitle) {
  const size_t length = MdHeadingScan::MAX_SCANNED_LINE + 1;
  FsFile f = FsFile::fromString(oneRecord(1, static_cast<uint16_t>(length), std::string(length, 'a')));
  std::vector<MdHeading> out;
  EXPECT_FALSE(MdHeadingRecords::read(f, out));
}

TEST(MdHeadingRecordsTest, AcceptsATitleOfTheLongestScannedLine) {
  const size_t length = MdHeadingScan::MAX_SCANNED_LINE;
  FsFile f = FsFile::fromString(oneRecord(1, static_cast<uint16_t>(length), std::string(length, 'a')));
  std::vector<MdHeading> out;
  EXPECT_TRUE(MdHeadingRecords::read(f, out));
}

TEST(MdHeadingRecordsTest, RejectsALevelOutsideOneToThree) {
  std::vector<MdHeading> out;
  FsFile zero = FsFile::fromString(oneRecord(0, 1, "a"));
  EXPECT_FALSE(MdHeadingRecords::read(zero, out));
  FsFile four = FsFile::fromString(oneRecord(4, 1, "a"));
  EXPECT_FALSE(MdHeadingRecords::read(four, out));
}

TEST(MdHeadingRecordsTest, RejectsMoreHeadingsThanTheCap) {
  std::string s;
  put<uint32_t>(s, MdHeadingRecords::MAX_HEADINGS + 1);
  FsFile f = FsFile::fromString(s);
  std::vector<MdHeading> out;
  EXPECT_FALSE(MdHeadingRecords::read(f, out));
}

// A count the rest of the file cannot hold (each record is at least 7 bytes) is refused before anything is
// reserved or read: on the device a reserve of that many headings that fails aborts and reboots.
TEST(MdHeadingRecordsTest, RejectsACountTheRemainingBytesCannotHold) {
  std::string s;
  put<uint32_t>(s, 60000);
  s += oneRecord(1, 1, "a").substr(4);  // one valid record after the count
  FsFile f = FsFile::fromString(s);
  std::vector<MdHeading> out = {{9, 1, "stale"}};
  EXPECT_FALSE(MdHeadingRecords::read(f, out));
  EXPECT_TRUE(out.empty());
  EXPECT_EQ(f.position(), sizeof(uint32_t));
}

TEST(MdHeadingRecordsTest, AcceptsACountThatExactlyFillsTheFile) {
  const std::vector<MdHeading> in = {{0, 1, ""}, {7, 3, ""}};
  FsFile f = FsFile::fromString(bytesOf(in));
  std::vector<MdHeading> out;
  ASSERT_TRUE(MdHeadingRecords::read(f, out));
  EXPECT_EQ(out, in);
}
