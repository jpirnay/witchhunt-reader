#include "FoundRows.h"

#include <HeapFit.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr char kTag[] = "FBR";
// A path shorter than this is read without asking the heap first.
constexpr size_t kSmallText = 512;

bool openForWrite(const char* path, HalFile& file) {
  const std::string folder(path, std::string_view(path).rfind('/'));
  return Storage.ensureDirectoryExists(folder.c_str()) && Storage.openFileForWrite(kTag, path, file);
}

}  // namespace

// ---- FoundRows ---------------------------------------------------------------------------------

void FoundRows::clear() {
  if (onCard_) {
    file_.close();
    Storage.remove(path_);
  }
  onCard_ = cut_ = false;
  count_ = 0;
  dropPiece();
}

bool FoundRows::openFile() {
  onCard_ = openForWrite(path_, file_);
  return onCard_;
}

bool FoundRows::transfer(const size_t row, const size_t rows, const bool write) {
  const size_t bytes = rows * sizeof(piece_[0]);
  if (!file_.seekSet(row * sizeof(piece_[0]))) return false;
  return write ? file_.write(reinterpret_cast<const uint8_t*>(piece_), bytes) == bytes
               : file_.read(piece_, bytes) == static_cast<int>(bytes);
}

bool FoundRows::writePiece() {
  if ((onCard_ || openFile()) && transfer(pieceAt_, pieceRows_, true)) return true;
  LOG_ERR(kTag, "The card did not take the rows after %u", static_cast<unsigned>(pieceAt_));
  cut_ = true;
  if (pieceAt_ > 0) {
    count_ = pieceAt_;
    dropPiece();
  } else if (onCard_) {  // nothing is on the card, so the piece on hand is the whole list
    file_.close();
    Storage.remove(path_);
    onCard_ = false;
  }
  return false;
}

void FoundRows::add(const uint32_t value) {
  if (cut_) return;
  if (pieceRows_ == kHeld) {
    if (!writePiece()) return;
    pieceAt_ += pieceRows_;
    pieceRows_ = 0;
  }
  piece_[pieceRows_++] = value;
  ++count_;
}

void FoundRows::finish() {
  if (onCard_ && !cut_ && writePiece()) file_.flush();
}

uint32_t FoundRows::at(const size_t row) {
  if (row >= count_) return kNone;
  if (row < pieceAt_ || row >= pieceAt_ + pieceRows_) {
    const size_t start = row / kHeld * kHeld;
    const size_t rows = std::min(kHeld, count_ - start);
    dropPiece();
    if (!onCard_ || !transfer(start, rows, false)) {
      LOG_ERR(kTag, "Row %u could not be read", static_cast<unsigned>(row));
      return kNone;
    }
    pieceAt_ = start;
    pieceRows_ = rows;
  }
  return piece_[row - pieceAt_];
}

void FoundRows::set(const size_t row, const uint32_t value) {
  if (at(row) == kNone) return;  // reads its piece
  piece_[row - pieceAt_] = value;
  if (onCard_ && !transfer(pieceAt_, pieceRows_, true)) {
    LOG_ERR(kTag, "Row %u could not be written", static_cast<unsigned>(row));
    dropPiece();
  }
}

void FoundRows::erase(const size_t row) {
  if (row >= count_) return;
  if (!onCard_) {
    std::copy(piece_ + row + 1, piece_ + count_, piece_ + row);
    --pieceRows_;
    --count_;
    return;
  }
  // The rows behind it move up by one, a piece at a time.
  dropPiece();
  for (size_t to = row; to + 1 < count_;) {
    const size_t rows = std::min(kHeld, count_ - 1 - to);
    if (!transfer(to + 1, rows, false) || !transfer(to, rows, true)) {
      LOG_ERR(kTag, "Row %u could not be taken out", static_cast<unsigned>(row));
      return;  // one row is listed twice
    }
    to += rows;
  }
  --count_;
}

void FoundRows::cutTo(const size_t count) {
  cut_ = true;
  if (count >= count_) return;
  count_ = count;
  if (onCard_) {
    dropPiece();
  } else {
    pieceRows_ = count;
  }
}

// ---- FoundPaths --------------------------------------------------------------------------------
//
// A row is its Lengths, its path's bytes and its note's.

void FoundPaths::clear() {
  starts_.clear();
  block_.reset();
  if (open_) {
    file_.close();
    Storage.remove(path_);
  }
  open_ = failed_ = false;
  blockBytes_ = 0;
  onCard_ = 0;
}

bool FoundPaths::flushBlock() {
  if (blockBytes_ == 0) return true;
  if (file_.write(block_.get(), blockBytes_) != blockBytes_) return false;
  onCard_ += blockBytes_;
  blockBytes_ = 0;
  return true;
}

bool FoundPaths::put(const void* bytes, size_t length) {
  const auto* from = static_cast<const uint8_t*>(bytes);
  if (!block_) {
    if (file_.write(from, length) != length) return false;
    onCard_ += length;
    return true;
  }
  while (length > 0) {
    const size_t part = std::min(length, kBlock - blockBytes_);
    memcpy(block_.get() + blockBytes_, from, part);
    blockBytes_ += part;
    from += part;
    length -= part;
    if (blockBytes_ == kBlock && !flushBlock()) return false;
  }
  return true;
}

bool FoundPaths::putRow(const std::string_view path, const std::string_view note) {
  const Lengths lengths{static_cast<uint16_t>(path.size()), static_cast<uint16_t>(note.size())};
  return put(&lengths, sizeof(lengths)) && put(path.data(), path.size()) && put(note.data(), note.size());
}

void FoundPaths::add(const std::string_view path, const std::string_view note) {
  if (failed_ || starts_.cut() || path.size() > UINT16_MAX || note.size() > UINT16_MAX) return;
  if (!open_) {
    open_ = openForWrite(path_, file_);
    block_ = makeUniqueNoThrow<uint8_t[]>(kBlock);  // without it, a path at a time
  }
  const uint32_t start = onCard_ + blockBytes_;
  if (!open_ || !putRow(path, note)) {
    failed_ = true;
    return;
  }
  starts_.add(start);
}

void FoundPaths::finish() {
  if (open_ && !failed_ && !flushBlock()) failed_ = true;
  block_.reset();
  blockBytes_ = 0;
  if (open_) file_.flush();
  starts_.finish();
  if (!failed_) return;
  LOG_ERR(kTag, "The card did not take all paths found");
  // The last rows may name paths that were still on their way: those of one block at most. A row whose path should be
  // there and cannot be read says that the card gives nothing any more, and the ones before it need not be tried.
  size_t whole = starts_.size();
  while (whole > 0) {
    const uint32_t start = starts_.at(whole - 1);
    Lengths lengths{};
    if (start == FoundRows::kNone || start + sizeof(lengths) <= onCard_) {
      if (!openRow(whole - 1, lengths)) {
        whole = 0;
        break;
      }
      if (start + sizeof(lengths) + lengths.path + lengths.note <= onCard_) break;
    }
    --whole;
  }
  starts_.cutTo(whole);
}

bool FoundPaths::openRow(const size_t row, Lengths& lengths) {
  const uint32_t start = starts_.at(row);
  return start != FoundRows::kNone && file_.seekSet(start) &&
         file_.read(&lengths, sizeof(lengths)) == static_cast<int>(sizeof(lengths));
}

std::string FoundPaths::readText(const uint16_t length) {
  if (length >= kSmallText && !heapHasBlockFor(length + 1u)) {
    LOG_ERR(kTag, "No room for a path of %u bytes", static_cast<unsigned>(length));
    return "";
  }
  std::string text(length, '\0');
  return file_.read(text.data(), length) == static_cast<int>(length) ? text : "";
}

std::string FoundPaths::at(const size_t row) {
  Lengths lengths{};
  return openRow(row, lengths) ? readText(lengths.path) : "";
}

std::string FoundPaths::noteAt(const size_t row) {
  Lengths lengths{};
  if (!openRow(row, lengths) || lengths.note == 0 || !file_.seekCur(lengths.path)) return "";
  return readText(lengths.note);
}

bool FoundPaths::are(std::string_view path) {
  char part[64];
  while (!path.empty()) {
    const size_t bytes = std::min(path.size(), sizeof(part));
    if (file_.read(part, bytes) != static_cast<int>(bytes) || memcmp(part, path.data(), bytes) != 0) return false;
    path.remove_prefix(bytes);
  }
  return true;
}

size_t FoundPaths::find(const std::string_view path) {
  for (size_t row = 0; row < size(); ++row) {
    Lengths lengths{};
    if (!openRow(row, lengths)) break;  // the card gives nothing: not asked for each row
    if (lengths.path == path.size() && are(path)) return row;
  }
  return size();
}

// The new path goes behind the others; the old one's bytes stay unused.
void FoundPaths::replace(const size_t row, const std::string_view path) {
  if (row >= size() || path.size() > UINT16_MAX) return;
  const std::string note = noteAt(row);
  const uint32_t start = onCard_;
  if (!file_.seekSet(start) || !putRow(path, note)) {
    LOG_ERR(kTag, "Row %u could not be written", static_cast<unsigned>(row));
    return;
  }
  file_.flush();
  starts_.set(row, start);
}
