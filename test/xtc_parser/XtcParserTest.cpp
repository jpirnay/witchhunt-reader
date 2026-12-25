// XtcParser takes the bit depth from the pages, not from the container header: xtctool writes a
// 1-bit "XTC" header around 2-bit "XTH" pages, and a parser that trusted the header rejected every
// page of such a book ("Page load error").

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "XtcParser.h"
#include "XtcTestBook.h"

namespace {

using xtc::XtcError;
using xtc::XtcParser;

using xtc_test::bitmapByte;
using xtc_test::bitmapBytes;
using xtc_test::kPages;
using xtc_test::writeBook;

struct Case {
  const char* name;
  uint32_t containerMagic;
  uint32_t pageMagic;
  uint8_t expectedDepth;
};

void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

class XtcBitDepthTest : public ::testing::TestWithParam<Case> {};

TEST_P(XtcBitDepthTest, DepthFollowsThePagesAndEveryPageLoads) {
  const Case& c = GetParam();
  const std::string path = writeBook(std::string("xtc_bit_depth_") + c.name + ".xtc", c.containerMagic, c.pageMagic);

  XtcParser parser;
  ASSERT_EQ(parser.open(path.c_str()), XtcError::OK);
  EXPECT_EQ(parser.getBitDepth(), c.expectedDepth);

  std::vector<uint8_t> buffer(bitmapBytes(c.pageMagic));
  for (uint32_t p = 0; p < kPages; ++p) {
    EXPECT_EQ(parser.loadPage(p, buffer.data(), buffer.size()), buffer.size()) << "page " << p;
    EXPECT_EQ(parser.getLastError(), XtcError::OK) << "page " << p;
    EXPECT_EQ(buffer[1], bitmapByte(p, 1)) << "page " << p;

    uint8_t range[4] = {};
    EXPECT_EQ(parser.loadPageRange(p, 1, range, sizeof(range)), sizeof(range)) << "page " << p;
    EXPECT_EQ(range[0], bitmapByte(p, 1)) << "page " << p;
    parser.endPageRange();
  }
  parser.close();
  std::filesystem::remove(path);
}

INSTANTIATE_TEST_SUITE_P(Containers, XtcBitDepthTest,
                         ::testing::Values(Case{"xtc_xtg", xtc::XTC_MAGIC, xtc::XTG_MAGIC, 1},
                                           Case{"xtch_xth", xtc::XTCH_MAGIC, xtc::XTH_MAGIC, 2},
                                           // xtctool: 1-bit container magic around 2-bit pages.
                                           Case{"xtc_xth", xtc::XTC_MAGIC, xtc::XTH_MAGIC, 2},
                                           Case{"xtch_xtg", xtc::XTCH_MAGIC, xtc::XTG_MAGIC, 1}),
                         [](const ::testing::TestParamInfo<Case>& info) { return std::string(info.param.name); });

// A first page whose magic is neither XTG nor XTH leaves the container's depth in place.
TEST(XtcBitDepth, UnknownPageMagicKeepsTheContainerDepth) {
  const std::string path = writeBook("xtc_bit_depth_unknown.xtc", xtc::XTCH_MAGIC, 0x00585858);
  XtcParser parser;
  ASSERT_EQ(parser.open(path.c_str()), XtcError::OK);
  EXPECT_EQ(parser.getBitDepth(), 2);
  parser.close();
  std::filesystem::remove(path);
}

}  // namespace
