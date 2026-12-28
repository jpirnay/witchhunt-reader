// The name a downloaded file is saved under (attachmentHeader), which the web server sends for /download.
#include <gtest/gtest.h>

#include <string>

#include "AttachmentHeader.h"

namespace {

std::string headerFor(const std::string& path) { return attachmentHeader(path.c_str()).c_str(); }

std::string named(const std::string& name) { return "attachment; filename=\"" + name + "\""; }

}  // namespace

TEST(AttachmentHeader, AFileIsSavedUnderItsOwnName) {
  EXPECT_EQ(named("Emma.epub"), headerFor("/Emma.epub"));
  EXPECT_EQ(named("Emma (1).epub"), headerFor("/Books/Jane Austen/Emma (1).epub"));
}

TEST(AttachmentHeader, ALongNameArrivesWholeWithItsExtension) {
  // The longest name FAT allows: 255 characters, three bytes each in Chinese. It arrived as "download" from 128 bytes
  // on.
  std::string name;
  for (int i = 0; i < 250; ++i) name += "\xE4\xB9\xA6";
  name += ".epub";
  EXPECT_EQ(named(name), headerFor("/Books/" + name));
}

TEST(AttachmentHeader, NothingInANameEndsTheNameOrTheHeader) {
  EXPECT_EQ(named("a_b_c__Set-Cookie: x_.txt"), headerFor("/a\"b\\c\r\nSet-Cookie: x\x7F.txt"));
}
