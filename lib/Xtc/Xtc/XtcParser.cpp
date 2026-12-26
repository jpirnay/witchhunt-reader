/**
 * XtcParser.cpp
 *
 * XTC file parsing implementation
 * XTC ebook support for CrossPoint Reader
 */

#include "XtcParser.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>

#include <cstddef>
#include <cstring>

namespace xtc {

XtcParser::XtcParser()
    : m_isOpen(false),
      m_defaultWidth(DISPLAY_WIDTH),
      m_defaultHeight(DISPLAY_HEIGHT),
      m_bitDepth(1),
      m_lastError(XtcError::OK) {
  memset(&m_header, 0, sizeof(m_header));
}

XtcParser::~XtcParser() { close(); }

XtcError XtcParser::open(const char* filepath) {
  // Close if already open
  if (m_isOpen) {
    close();
  }

  m_filepath = filepath;

  // Open file
  if (!Storage.openFileForRead("XTC", filepath, m_file)) {
    m_lastError = XtcError::FILE_NOT_FOUND;
    return m_lastError;
  }

  // Read header
  m_lastError = readHeader();
  if (m_lastError != XtcError::OK) {
    LOG_DBG("XTC", "Failed to read header: %s", errorToString(m_lastError));
    // Explicit close() required: member variable persists beyond function scope
    m_file.close();
    return m_lastError;
  }

  // Read title & author if available
  if (m_header.hasMetadata) {
    m_lastError = readTitle();
    if (m_lastError != XtcError::OK) {
      LOG_DBG("XTC", "Failed to read title: %s", errorToString(m_lastError));
      // Explicit close() required: member variable persists beyond function scope
      m_file.close();
      return m_lastError;
    }
    m_lastError = readAuthor();
    if (m_lastError != XtcError::OK) {
      LOG_DBG("XTC", "Failed to read author: %s", errorToString(m_lastError));
      // Explicit close() required: member variable persists beyond function scope
      m_file.close();
      return m_lastError;
    }
    // Trim excess capacity from metadata strings
    if (heapHasBlockFor(m_title.size() + 1)) std::string(m_title).swap(m_title);
    if (heapHasBlockFor(m_author.size() + 1)) std::string(m_author).swap(m_author);
  }

  // Read first page info for default dimensions (no bulk page table allocation)
  m_lastError = readFirstPageInfo();
  if (m_lastError != XtcError::OK) {
    LOG_DBG("XTC", "Failed to read first page info: %s", errorToString(m_lastError));
    // Explicit close() required: member variable persists beyond function scope
    m_file.close();
    return m_lastError;
  }

  // Close the source file to free its internal SdFat buffers.
  // It will be reopened on-demand for page table lookups and bitmap reads.
  m_file.close();

  m_isOpen = true;
  LOG_DBG("XTC", "Opened file: %s (%u pages, %dx%d)", filepath, m_header.pageCount, m_defaultWidth, m_defaultHeight);
  return XtcError::OK;
}

void XtcParser::close() {
  closeFile();
  m_isOpen = false;
  m_chapterCount.reset();
  m_chaptersInOrder = false;
  m_title.clear();
  m_author.clear();
  memset(&m_header, 0, sizeof(m_header));
}

bool XtcParser::ensureFileOpen() {
  if (m_file.isOpen()) {
    return true;
  }
  return Storage.openFileForRead("XTC", m_filepath.c_str(), m_file);
}

void XtcParser::closeFile() {
  if (m_file.isOpen()) {
    m_file.close();
  }
}

XtcError XtcParser::readHeader() {
  // Read first 56 bytes of header
  size_t bytesRead = m_file.read(reinterpret_cast<uint8_t*>(&m_header), sizeof(XtcHeader));
  if (bytesRead != sizeof(XtcHeader)) {
    return XtcError::READ_ERROR;
  }

  // Verify magic number (accept both XTC and XTCH)
  if (m_header.magic != XTC_MAGIC && m_header.magic != XTCH_MAGIC) {
    LOG_DBG("XTC", "Invalid magic: 0x%08X (expected 0x%08X or 0x%08X)", m_header.magic, XTC_MAGIC, XTCH_MAGIC);
    return XtcError::INVALID_MAGIC;
  }

  // Determine bit depth from file magic
  m_bitDepth = (m_header.magic == XTCH_MAGIC) ? 2 : 1;

  // Check version
  // Currently, version 1.0 is the only valid version, however some generators are swapping the bytes around, so we
  // accept both 1.0 and 0.1 for compatibility
  const bool validVersion = m_header.versionMajor == 1 && m_header.versionMinor == 0 ||
                            m_header.versionMajor == 0 && m_header.versionMinor == 1;
  if (!validVersion) {
    LOG_DBG("XTC", "Unsupported version: %u.%u", m_header.versionMajor, m_header.versionMinor);
    return XtcError::INVALID_VERSION;
  }

  // Basic validation
  if (m_header.pageCount == 0) {
    return XtcError::CORRUPTED_HEADER;
  }

  LOG_DBG("XTC", "Header: magic=0x%08X (%s), ver=%u.%u, pages=%u, bitDepth=%u", m_header.magic,
          (m_header.magic == XTCH_MAGIC) ? "XTCH" : "XTC", m_header.versionMajor, m_header.versionMinor,
          m_header.pageCount, m_bitDepth);

  return XtcError::OK;
}

XtcError XtcParser::readTitle() {
  constexpr auto titleOffset = 0x38;
  if (!m_file.seek64(titleOffset)) {
    return XtcError::READ_ERROR;
  }

  char titleBuf[128] = {0};
  m_file.read(titleBuf, sizeof(titleBuf) - 1);
  m_title = titleBuf;

  LOG_DBG("XTC", "Title: %s", m_title.c_str());
  return XtcError::OK;
}

XtcError XtcParser::readAuthor() {
  // Read author as null-terminated UTF-8 string with max length 64, directly following title
  constexpr auto authorOffset = 0xB8;
  if (!m_file.seek64(authorOffset)) {
    return XtcError::READ_ERROR;
  }

  char authorBuf[64] = {0};
  m_file.read(authorBuf, sizeof(authorBuf) - 1);
  m_author = authorBuf;

  LOG_DBG("XTC", "Author: %s", m_author.c_str());
  return XtcError::OK;
}

XtcError XtcParser::readFirstPageInfo() {
  if (m_header.pageTableOffset == 0) {
    LOG_DBG("XTC", "Page table offset is 0, cannot read");
    return XtcError::CORRUPTED_HEADER;
  }

  // Verify the file is large enough to contain the full page table.
  // Some encoders (e.g. xtcjs.app) place the page table at offset 0x30, overlapping
  // the chapterOffset/padding tail of the documented 56-byte header. Accept any
  // offset at or beyond the chapterOffset field (0x30) so long as it doesn't
  // overlap fields we actually parse.
  constexpr uint64_t kMinPageTableOffset = offsetof(XtcHeader, chapterOffset);
  const uint64_t fileSize = m_file.size64();
  const uint64_t pageTableSize = static_cast<uint64_t>(m_header.pageCount) * sizeof(PageTableEntry);
  if (m_header.pageTableOffset < kMinPageTableOffset || m_header.pageTableOffset > fileSize ||
      pageTableSize > fileSize - m_header.pageTableOffset) {
    LOG_DBG("XTC", "Page table exceeds file bounds");
    return XtcError::CORRUPTED_HEADER;
  }

  // Read only the first entry to get default page dimensions
  // All other entries are read on-demand via readPageTableEntry()
  // This avoids allocating pageCount * 16 bytes (e.g. 65KB for 4000+ pages)
  PageTableEntry entry;
  if (!m_file.seek64(m_header.pageTableOffset)) {
    LOG_DBG("XTC", "Failed to seek to page table at %llu", m_header.pageTableOffset);
    return XtcError::READ_ERROR;
  }
  size_t bytesRead = m_file.read(reinterpret_cast<uint8_t*>(&entry), sizeof(PageTableEntry));
  if (bytesRead != sizeof(PageTableEntry)) {
    LOG_DBG("XTC", "Failed to read first page table entry");
    return XtcError::READ_ERROR;
  }

  m_defaultWidth = entry.width;
  m_defaultHeight = entry.height;

  LOG_DBG("XTC", "Page table validated: %u pages, default %dx%d", m_header.pageCount, m_defaultWidth, m_defaultHeight);

  // The pages decide the bit depth, not the container: xtctool writes a 1-bit "XTC" header around
  // 2-bit "XTH" pages, and every page load then failed its magic check ("Page load error").
  // Ported from crosspoint-reader PR #3806 (Daniil Pankov, @T-Damer).
  uint32_t pageMagic = 0;
  if (entry.dataOffset <= fileSize && sizeof(pageMagic) <= fileSize - entry.dataOffset &&
      m_file.seek64(entry.dataOffset) &&
      m_file.read(reinterpret_cast<uint8_t*>(&pageMagic), sizeof(pageMagic)) == sizeof(pageMagic)) {
    const uint8_t pageDepth = pageMagic == XTH_MAGIC ? 2 : pageMagic == XTG_MAGIC ? 1 : 0;
    if (pageDepth != 0 && pageDepth != m_bitDepth) {
      LOG_INF("XTC", "Container says %u-bit, pages are %u-bit: following the pages", m_bitDepth, pageDepth);
      m_bitDepth = pageDepth;
    }
  }
  return XtcError::OK;
}

bool XtcParser::readPageTableEntry(uint32_t pageIndex, PageInfo& info) {
  if (pageIndex >= m_header.pageCount) {
    return false;
  }

  if (!ensureFileOpen()) {
    LOG_DBG("XTC", "Failed to reopen file for page table read");
    return false;
  }

  // Seek to the specific page table entry on the SD card
  const uint64_t entryOffset = m_header.pageTableOffset + static_cast<uint64_t>(pageIndex) * sizeof(PageTableEntry);
  if (!m_file.seek64(entryOffset)) {
    LOG_DBG("XTC", "Failed to seek to page table entry %lu at %llu", pageIndex, entryOffset);
    return false;
  }

  PageTableEntry entry;
  size_t bytesRead = m_file.read(reinterpret_cast<uint8_t*>(&entry), sizeof(PageTableEntry));
  if (bytesRead != sizeof(PageTableEntry)) {
    LOG_DBG("XTC", "Failed to read page table entry %lu", pageIndex);
    return false;
  }

  info.offset = entry.dataOffset;
  info.size = entry.dataSize;
  info.width = entry.width;
  info.height = entry.height;
  info.bitDepth = m_bitDepth;
  return true;
}

void XtcParser::chapterTable(uint64_t& offset, uint64_t& end) {
  offset = end = 0;
  // Past all known metadata (title@0x38+128, author@0xB8+64 = 0xF8 = 248).
  constexpr uint64_t kMinChapterOffset = 0xF8;
  const uint64_t fileSize = m_file.size64();
  if (m_header.hasChapters != 1 || m_header.chapterOffset < kMinChapterOffset || m_header.chapterOffset >= fileSize) {
    return;
  }
  offset = m_header.chapterOffset;
  // Up to what follows it. Within the file, whatever the header says.
  if (m_header.pageTableOffset > offset && m_header.pageTableOffset <= fileSize) {
    end = m_header.pageTableOffset;
  } else if (m_header.dataOffset > offset && m_header.dataOffset <= fileSize) {
    end = m_header.dataOffset;
  } else {
    end = fileSize;
  }
}

bool XtcParser::visitChapters(const size_t first, const ChapterVisitor& visit) {
  bool gaps = false;
  return scanChapters(first, visit, gaps);
}

bool XtcParser::scanChapters(const size_t first, const ChapterVisitor& visit, bool& gaps) {
  constexpr size_t kEntrySize = 96;
  // A table without its end mark runs into whatever follows it. So many entries in a row that name no page of the book
  // are not a table any more.
  constexpr int kMaxBrokenInARow = 32;
  if (!m_isOpen || m_header.hasChapters != 1) return true;
  if (!ensureFileOpen()) return false;

  uint64_t at = 0;
  uint64_t end = 0;
  chapterTable(at, end);
  size_t index = 0;
  if (m_chaptersInOrder) {
    index = first;
    at += static_cast<uint64_t>(first) * kEntrySize;
  }
  bool readable = at + kEntrySize > end || m_file.seek64(at);  // a seek past the file's end fails
  for (int broken = 0; readable && broken < kMaxBrokenInARow && at + kEntrySize <= end; at += kEntrySize) {
    uint8_t entry[kEntrySize];
    if (m_file.read(entry, kEntrySize) != static_cast<int>(kEntrySize)) {
      readable = false;
      break;
    }
    ChapterInfo chapter;
    memcpy(chapter.name, entry, sizeof(chapter.name) - 1);
    chapter.name[sizeof(chapter.name) - 1] = '\0';
    memcpy(&chapter.startPage, entry + 0x50, sizeof(chapter.startPage));
    memcpy(&chapter.endPage, entry + 0x52, sizeof(chapter.endPage));
    if (chapter.name[0] == '\0' && chapter.startPage == 0 && chapter.endPage == 0) break;  // the end mark

    // 1-based in the file.
    if (chapter.startPage > 0) chapter.startPage--;
    if (chapter.endPage > 0) chapter.endPage--;
    if (chapter.endPage >= m_header.pageCount) chapter.endPage = m_header.pageCount - 1;
    if (chapter.startPage > chapter.endPage) {  // also one that starts past the book's end
      broken++;
      continue;
    }
    if (broken > 0) gaps = true;
    broken = 0;
    if (index >= first && !visit(index, chapter)) break;
    index++;
  }
  closeFile();  // its buffers are the rendering's
  if (!readable) {
    LOG_ERR("XTC", "Failed to read the chapters");
  }
  return readable;
}

size_t XtcParser::chapterCount() {
  if (m_chapterCount) return *m_chapterCount;
  size_t count = 0;
  bool gaps = false;
  const auto countOne = [&count](size_t, const ChapterInfo&) {
    count++;
    return true;
  };
  if (!scanChapters(0, countOne, gaps)) return 0;
  m_chapterCount = count;
  m_chaptersInOrder = !gaps;
  LOG_DBG("XTC", "Chapters: %u", static_cast<unsigned>(count));
  return count;
}

std::optional<uint16_t> XtcParser::chapterStartAfter(const uint32_t page) {
  std::optional<uint16_t> start;
  visitChapters(0, [&](size_t, const ChapterInfo& chapter) {
    if (chapter.startPage > page) start = chapter.startPage;
    return !start;
  });
  return start;
}

std::optional<uint16_t> XtcParser::chapterStartBefore(const uint32_t page) {
  std::optional<uint16_t> start;
  const bool toItsEnd = visitChapters(0, [&](size_t, const ChapterInfo& chapter) {
    if (chapter.startPage < page) start = chapter.startPage;
    return true;
  });
  // The last one read before an error may lie far before the one asked for.
  return toItsEnd ? start : std::nullopt;
}

bool XtcParser::getPageInfo(uint32_t pageIndex, PageInfo& info) { return readPageTableEntry(pageIndex, info); }

size_t XtcParser::loadPage(uint32_t pageIndex, uint8_t* buffer, size_t bufferSize) {
  if (!m_isOpen) {
    m_lastError = XtcError::FILE_NOT_FOUND;
    return 0;
  }

  if (pageIndex >= m_header.pageCount) {
    m_lastError = XtcError::PAGE_OUT_OF_RANGE;
    return 0;
  }

  PageInfo page;
  if (!readPageTableEntry(pageIndex, page)) {
    m_lastError = XtcError::READ_ERROR;
    closeFile();
    return 0;
  }

  if (!ensureFileOpen()) {
    m_lastError = XtcError::FILE_NOT_FOUND;
    closeFile();
    return 0;
  }

  // Seek to page data
  if (!m_file.seek64(page.offset)) {
    LOG_DBG("XTC", "Failed to seek to page %u at offset %lu", pageIndex, page.offset);
    m_lastError = XtcError::READ_ERROR;
    closeFile();
    return 0;
  }

  // Read page header (XTG for 1-bit, XTH for 2-bit - same structure)
  XtgPageHeader pageHeader;
  size_t headerRead = m_file.read(reinterpret_cast<uint8_t*>(&pageHeader), sizeof(XtgPageHeader));
  if (headerRead != sizeof(XtgPageHeader)) {
    LOG_DBG("XTC", "Failed to read page header for page %u", pageIndex);
    m_lastError = XtcError::READ_ERROR;
    closeFile();
    return 0;
  }

  // Verify page magic (XTG for 1-bit, XTH for 2-bit)
  const uint32_t expectedMagic = (m_bitDepth == 2) ? XTH_MAGIC : XTG_MAGIC;
  if (pageHeader.magic != expectedMagic) {
    LOG_DBG("XTC", "Invalid page magic for page %u: 0x%08X (expected 0x%08X)", pageIndex, pageHeader.magic,
            expectedMagic);
    m_lastError = XtcError::INVALID_MAGIC;
    closeFile();
    return 0;
  }

  // Calculate bitmap size based on bit depth
  // XTG (1-bit): Row-major, ((width+7)/8) * height bytes
  // XTH (2-bit): Two bit planes, column-major, ((width * height + 7) / 8) * 2 bytes
  size_t bitmapSize;
  if (m_bitDepth == 2) {
    // XTH: two bit planes, each containing (width * height) bits rounded up to bytes
    bitmapSize = ((static_cast<size_t>(pageHeader.width) * pageHeader.height + 7) / 8) * 2;
  } else {
    bitmapSize = ((pageHeader.width + 7) / 8) * pageHeader.height;
  }

  // Check buffer size
  if (bufferSize < bitmapSize) {
    LOG_DBG("XTC", "Buffer too small: need %u, have %u", bitmapSize, bufferSize);
    m_lastError = XtcError::MEMORY_ERROR;
    closeFile();
    return 0;
  }

  // Read bitmap data
  size_t bytesRead = m_file.read(buffer, bitmapSize);
  if (bytesRead != bitmapSize) {
    LOG_DBG("XTC", "Page read error: expected %u, got %u", bitmapSize, bytesRead);
    m_lastError = XtcError::READ_ERROR;
    closeFile();
    return 0;
  }

  m_lastError = XtcError::OK;
  m_file.close();
  return bytesRead;
}

size_t XtcParser::loadPageRange(uint32_t pageIndex, size_t byteOffset, uint8_t* buffer, size_t length) {
  if (!m_isOpen) {
    m_lastError = XtcError::FILE_NOT_FOUND;
    return 0;
  }
  if (pageIndex >= m_header.pageCount) {
    m_lastError = XtcError::PAGE_OUT_OF_RANGE;
    return 0;
  }

  // Resolve and cache the page's bitmap base offset on first access. The page
  // header is read once per session, not once per range read.
  if (m_rangePage != static_cast<int32_t>(pageIndex)) {
    PageInfo page;
    if (!readPageTableEntry(pageIndex, page)) {
      m_lastError = XtcError::READ_ERROR;
      return 0;
    }
    if (!ensureFileOpen()) {
      m_lastError = XtcError::FILE_NOT_FOUND;
      return 0;
    }
    if (!m_file.seek64(page.offset)) {
      m_lastError = XtcError::READ_ERROR;
      return 0;
    }
    XtgPageHeader pageHeader;
    if (m_file.read(reinterpret_cast<uint8_t*>(&pageHeader), sizeof(XtgPageHeader)) != sizeof(XtgPageHeader)) {
      m_lastError = XtcError::READ_ERROR;
      return 0;
    }
    const uint32_t expectedMagic = (m_bitDepth == 2) ? XTH_MAGIC : XTG_MAGIC;
    if (pageHeader.magic != expectedMagic) {
      m_lastError = XtcError::INVALID_MAGIC;
      return 0;
    }
    m_rangeBitmapOffset = page.offset + sizeof(XtgPageHeader);
    m_rangePage = static_cast<int32_t>(pageIndex);
  }

  if (!ensureFileOpen()) {
    m_lastError = XtcError::FILE_NOT_FOUND;
    return 0;
  }
  if (!m_file.seek64(m_rangeBitmapOffset + byteOffset)) {
    m_lastError = XtcError::READ_ERROR;
    return 0;
  }
  const int bytesRead = m_file.read(buffer, length);
  if (bytesRead < 0 || static_cast<size_t>(bytesRead) != length) {
    m_lastError = XtcError::READ_ERROR;
    return 0;
  }
  m_lastError = XtcError::OK;
  return static_cast<size_t>(bytesRead);
}

void XtcParser::endPageRange() {
  m_rangePage = -1;
  m_rangeBitmapOffset = 0;
  closeFile();
}

XtcError XtcParser::loadPageStreaming(uint32_t pageIndex,
                                      std::function<void(const uint8_t* data, size_t size, size_t offset)> callback,
                                      size_t chunkSize) {
  if (!m_isOpen) {
    return XtcError::FILE_NOT_FOUND;
  }

  if (pageIndex >= m_header.pageCount) {
    return XtcError::PAGE_OUT_OF_RANGE;
  }

  PageInfo page;
  if (!readPageTableEntry(pageIndex, page)) {
    closeFile();
    return XtcError::READ_ERROR;
  }

  if (!ensureFileOpen()) {
    closeFile();
    return XtcError::FILE_NOT_FOUND;
  }

  // Seek to page data
  if (!m_file.seek64(page.offset)) {
    closeFile();
    return XtcError::READ_ERROR;
  }

  // Read and skip page header (XTG for 1-bit, XTH for 2-bit)
  XtgPageHeader pageHeader;
  size_t headerRead = m_file.read(reinterpret_cast<uint8_t*>(&pageHeader), sizeof(XtgPageHeader));
  const uint32_t expectedMagic = (m_bitDepth == 2) ? XTH_MAGIC : XTG_MAGIC;
  if (headerRead != sizeof(XtgPageHeader) || pageHeader.magic != expectedMagic) {
    closeFile();
    return XtcError::READ_ERROR;
  }

  // Calculate bitmap size based on bit depth
  // XTG (1-bit): Row-major, ((width+7)/8) * height bytes
  // XTH (2-bit): Two bit planes, ((width * height + 7) / 8) * 2 bytes
  size_t bitmapSize;
  if (m_bitDepth == 2) {
    bitmapSize = ((static_cast<size_t>(pageHeader.width) * pageHeader.height + 7) / 8) * 2;
  } else {
    bitmapSize = ((pageHeader.width + 7) / 8) * pageHeader.height;
  }

  // Read in chunks
  std::vector<uint8_t> chunk(chunkSize);
  size_t totalRead = 0;

  while (totalRead < bitmapSize) {
    size_t toRead = std::min(chunkSize, bitmapSize - totalRead);
    // read() returns -1 on error; checked before it becomes a length, or the callback would be
    // handed SIZE_MAX bytes of a chunkSize buffer.
    const int bytesRead = m_file.read(chunk.data(), toRead);

    if (bytesRead <= 0) {
      closeFile();
      return XtcError::READ_ERROR;
    }

    callback(chunk.data(), static_cast<size_t>(bytesRead), totalRead);
    totalRead += static_cast<size_t>(bytesRead);
  }

  closeFile();
  return XtcError::OK;
}

bool XtcParser::isValidXtcFile(const char* filepath) {
  FsFile file;
  if (!Storage.openFileForRead("XTC", filepath, file)) {
    return false;
  }

  uint32_t magic = 0;
  size_t bytesRead = file.read(reinterpret_cast<uint8_t*>(&magic), sizeof(magic));
  file.close();

  if (bytesRead != sizeof(magic)) {
    return false;
  }

  return (magic == XTC_MAGIC || magic == XTCH_MAGIC);
}

}  // namespace xtc