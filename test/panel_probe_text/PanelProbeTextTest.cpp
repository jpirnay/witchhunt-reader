// The panel-probe row of Boot Diagnostics and of GET /api/diagnostics/boot (util/PanelProbeText.h).
// The probe reads seven VER bytes; on a UC8179c the seventh is CHIP_REV 0x0C (UC8179c p. 32), the
// byte that tells an original X3's chip apart. Both readers print what the probe read, no more.

#include <gtest/gtest.h>

#include <cstring>

#include "util/PanelProbeText.h"

TEST(PanelProbeText, SevenVerBytesShowChipRevision) {
  const uint8_t ver[7] = {0x00, 0x00, 0x01, 0xFF, 0xFF, 0xFF, 0x0C};
  char out[48];
  const size_t n = formatPanelProbe(out, sizeof(out), ver, 7, 0x13, 2, true);
  EXPECT_STREQ(out, "ver 00 00 01 FF FF FF 0C flg 13 v2 mtp");
  EXPECT_EQ(n, strlen(out));
}

TEST(PanelProbeText, ThreeVerBytesPrintThree) {
  const uint8_t ver[7] = {0x66, 0x00, 0x00, 0xAA, 0xAA, 0xAA, 0xAA};
  char out[48];
  const size_t n = formatPanelProbe(out, sizeof(out), ver, 3, 0x00, 1, false);
  EXPECT_STREQ(out, "ver 66 00 00 flg 00 v1");
  EXPECT_EQ(n, strlen(out));
}

TEST(PanelProbeText, ClampsTheByteCountToSeven) {
  const uint8_t ver[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  char out[48];
  formatPanelProbe(out, sizeof(out), ver, 8, 0x00, 0, false);
  EXPECT_STREQ(out, "ver 01 02 03 04 05 06 07 flg 00 v0");
}

TEST(PanelProbeText, TruncatesWithinTheBuffer) {
  const uint8_t ver[7] = {0x00, 0x00, 0x01, 0xFF, 0xFF, 0xFF, 0x0C};
  char out[16];
  memset(out, 'x', sizeof(out));
  const size_t n = formatPanelProbe(out, 10, ver, 7, 0x13, 2, true);
  EXPECT_EQ(strlen(out), 9u);
  EXPECT_STREQ(out, "ver 00 00");
  EXPECT_EQ(n, 9u);
  EXPECT_EQ(out[10], 'x');  // nothing past outSize
}

TEST(PanelProbeText, ZeroSizedBufferWritesNothing) {
  const uint8_t ver[7] = {0};
  char out[4] = {'x', 'x', 'x', 'x'};
  EXPECT_EQ(formatPanelProbe(out, 0, ver, 7, 0, 0, false), 0u);
  EXPECT_EQ(out[0], 'x');
}

// The longest row the probe can produce fits the web handler's 48-byte buffer.
TEST(PanelProbeText, LongestRowFitsFortyEightBytes) {
  const uint8_t ver[7] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  char out[48];
  const size_t n = formatPanelProbe(out, sizeof(out), ver, 7, 0xFF, 255, true);
  EXPECT_STREQ(out, "ver FF FF FF FF FF FF FF flg FF v255 mtp");
  EXPECT_LT(n, sizeof(out));
}
