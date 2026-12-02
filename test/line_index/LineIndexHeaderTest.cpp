#include <HalStorage.h>
#include <gtest/gtest.h>

#include "LineIndexHeader.h"

namespace {
LineIndexHeader::Fields sampleFields() {
  LineIndexHeader::Fields fields;
  fields.fileSize = 168000;
  fields.viewportWidth = 456;
  fields.linesPerPage = 18;
  fields.fontId = -1234567;
  fields.sideMargin = 20;
  fields.alignment = 3;
  fields.pageCount = 272;
  return fields;
}
}  // namespace

TEST(LineIndexHeaderTest, PageCountReadsBackWhereTheWriterPutsIt) {
  FsFile f = FsFile::forReadWrite();
  LineIndexHeader::write(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, sampleFields());
  EXPECT_EQ(f.size(), LineIndexHeader::PAGE_COUNT_OFFSET + 4);
  f.seek(0);
  uint32_t count = 0;
  ASSERT_TRUE(LineIndexHeader::readPageCount(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, count));
  EXPECT_EQ(count, 272u);
}

TEST(LineIndexHeaderTest, RejectsAnotherMagicOrVersion) {
  uint32_t count = 0;
  {
    FsFile f = FsFile::forReadWrite();
    LineIndexHeader::write(f, 0x4D4B4449, LineIndexHeader::TXT_VERSION, sampleFields());  // "MKDI"
    f.seek(0);
    EXPECT_FALSE(LineIndexHeader::readPageCount(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, count));
  }
  {
    FsFile f = FsFile::forReadWrite();
    LineIndexHeader::write(f, LineIndexHeader::TXT_MAGIC, 1, sampleFields());
    f.seek(0);
    EXPECT_FALSE(LineIndexHeader::readPageCount(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, count));
  }
}
