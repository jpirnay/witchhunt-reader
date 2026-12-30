#include "FontCatalogFile.h"

#include <Logging.h>
#include <Memory.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr char TAG[] = "FCAT";
constexpr size_t NO_ROW = SIZE_MAX;

static_assert(sizeof(FontCatalogFile::Row) == 136, "the record docs/file-formats.md describes");

// `text` into `out`, cut between characters where it is too long.
template <size_t N>
void copyText(char (&out)[N], const char* text) {
  const size_t len = strlen(text);
  const size_t kept = len < N ? len : static_cast<size_t>(utf8SafeTruncateBuffer(text, static_cast<int>(N - 1)));
  memcpy(out, text, kept);
  out[kept] = '\0';
}

uint8_t stateOf(const FontCatalog& one) {
  using Row = FontCatalogFile::Row;
  return static_cast<uint8_t>((one.installed(0) ? Row::kInstalled : 0) | (one.hasUpdate(0) ? Row::kHasUpdate : 0) |
                              (one.hasResumableDownload(0) ? Row::kResumable : 0));
}

bool readRow(HalFile& file, FontCatalogFile::Row& row) {
  if (file.read(&row, sizeof(row)) != static_cast<int>(sizeof(row))) return false;
  row.name[sizeof(row.name) - 1] = '\0';
  row.description[sizeof(row.description) - 1] = '\0';
  return true;
}

}  // namespace

void FontCatalogFile::begin(const size_t largestBlock) {
  remove();
  // A multiple of 4, as the block's records are.
  stride_ = (sizeof(Row) + largestBlock + 3) & ~size_t{3};
  written_ = 0;
  failed_ = !Storage.openFileForWrite(TAG, path_, out_);
}

void FontCatalogFile::add(const FontCatalog& one) {
  if (failed_) return;
  const size_t blockBytes = one.blockBytes();
  const size_t used = sizeof(Row) + blockBytes;
  if (one.count() != 1 || used > stride_ || blockBytes > UINT16_MAX) {
    LOG_ERR(TAG, "%s does not fit a record of %u bytes", one.name(0), static_cast<unsigned>(stride_));
    failed_ = true;
    return;
  }
  Row row;
  row.totalSize = static_cast<uint32_t>(one.totalSize(0));
  row.blockBytes = static_cast<uint16_t>(blockBytes);
  row.state = stateOf(one);
  copyText(row.name, one.name(0));
  copyText(row.description, one.description(0));
  bool ok = out_.write(reinterpret_cast<const uint8_t*>(&row), sizeof(row)) == sizeof(row) && one.writeTo(out_);
  // Up to the next record's place: a file cannot be written past its end.
  static constexpr uint8_t kZeros[64] = {};
  for (size_t left = stride_ - used; ok && left > 0;) {
    const size_t piece = std::min(left, sizeof(kZeros));
    ok = out_.write(kZeros, piece) == piece;
    left -= piece;
  }
  if (!ok) {
    LOG_ERR(TAG, "Failed to write %s", path_);
    failed_ = true;
    return;
  }
  ++written_;
}

bool FontCatalogFile::finish() {
  const bool closed = out_ && out_.close();
  if (failed_ || !closed) {
    LOG_ERR(TAG, "The font list was not written to %s", path_);
    remove();
    return false;
  }
  count_ = written_;
  if (count_ == 0) remove();
  LOG_DBG(TAG, "%u families of %u bytes in %s", static_cast<unsigned>(written_), static_cast<unsigned>(stride_), path_);
  return true;
}

void FontCatalogFile::remove() {
  // Only a file this instance made: another one's is not its to remove.
  const bool made = stride_ != 0;
  if (out_) out_.close();
  stride_ = written_ = count_ = 0;
  failed_ = false;
  if (made) Storage.remove(path_);
}

bool FontCatalogFile::open(HalFile& file) const { return count_ != 0 && Storage.openFileForRead(TAG, path_, file); }

FontCatalogFile::ReadStatus FontCatalogFile::readAt(HalFile& file, const size_t index, FontCatalog& one) const {
  Row row;
  if (!file.seekSet(index * stride_) || !readRow(file, row) || sizeof(Row) + row.blockBytes > stride_) {
    one.clear();
    return ReadStatus::CardError;
  }
  const ReadStatus status = one.readFrom(file, row.blockBytes);
  if (status != ReadStatus::Ok) return status;
  one.setInstalled(0, row.installed());
  one.setHasUpdate(0, row.hasUpdate());
  one.setHasResumableDownload(0, row.hasResumableDownload());
  return ReadStatus::Ok;
}

FontCatalogFile::ReadStatus FontCatalogFile::read(size_t index, FontCatalog& one) const {
  one.clear();
  if (index >= count_) return ReadStatus::CardError;
  return find(index, one, nullptr, nullptr);
}

FontCatalogFile::ReadStatus FontCatalogFile::find(size_t& index, FontCatalog& one, const Match match,
                                                  const void* ctx) const {
  one.clear();
  if (index >= count_) {
    index = count_;
    return ReadStatus::Ok;
  }
  HalFile file;
  if (!open(file)) return ReadStatus::CardError;
  for (; index < count_; ++index) {
    const ReadStatus status = readAt(file, index, one);
    if (status != ReadStatus::Ok) {
      LOG_ERR(TAG, "Family %u of %s: %s", static_cast<unsigned>(index), path_,
              status == ReadStatus::LowMemory ? "out of memory" : "not readable");
      return status;
    }
    if (match == nullptr || match(ctx, one)) return ReadStatus::Ok;
  }
  one.clear();
  return ReadStatus::Ok;
}

bool FontCatalogFile::setState(const size_t index, const FontCatalog& one) {
  if (index >= count_ || one.count() != 1) return false;
  HalFile file;
  const uint8_t state = stateOf(one);
  const bool ok = Storage.openFileForUpdate(TAG, path_, file) && file.seekSet(index * stride_ + offsetof(Row, state)) &&
                  file.write(&state, 1) == 1 && file.close();
  if (!ok) LOG_ERR(TAG, "Failed to note %s in %s", one.name(0), path_);
  return ok;
}

size_t FontCatalogFile::readRows(const size_t first, Row* const out, const size_t rows) const {
  HalFile file;
  if (first >= count_ || !open(file)) return 0;
  size_t got = 0;
  while (got < rows && first + got < count_ && file.seekSet((first + got) * stride_) && readRow(file, out[got])) ++got;
  return got;
}

const FontCatalogFile::Row* FontCatalogRows::at(const FontCatalogFile& file, const size_t index) {
  if (index >= file.count()) return nullptr;
  if (!slots_) {
    // 2.2 KB for as long as the list is on screen: too much for the render task's stack, and not worth holding through
    // a download.
    slots_ = makeUniqueNoThrow<Slots>();
    if (!slots_) {
      LOG_ERR(TAG, "OOM: list rows (%u bytes)", static_cast<unsigned>(sizeof(Slots)));
      return nullptr;
    }
    forget();
  }
  const size_t slot = index % kHeld;
  if (slots_->index[slot] != index) {
    // Those after it too, as far as the next one held or the last slot: one opening of the file for a page of rows.
    size_t wanted = 1;
    while (wanted < kAhead && slot + wanted < kHeld && slots_->index[slot + wanted] != index + wanted) ++wanted;
    for (size_t i = 0; i < wanted; ++i) slots_->index[slot + i] = NO_ROW;
    const size_t got = file.readRows(index, &slots_->rows[slot], wanted);
    for (size_t i = 0; i < got; ++i) slots_->index[slot + i] = index + i;
    if (got == 0) return nullptr;
  }
  return &slots_->rows[slot];
}

void FontCatalogRows::forget() {
  if (!slots_) return;
  for (size_t& index : slots_->index) index = NO_ROW;
}
