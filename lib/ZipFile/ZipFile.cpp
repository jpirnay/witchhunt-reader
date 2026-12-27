#include "ZipFile.h"

#include <BssMutex.h>
#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <HalStorage.h>
#include <InflateReader.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <mutex>

#include "../Epub/Epub/HashUtils.h"

namespace {
constexpr uint16_t ZIP_METHOD_STORED = 0;
constexpr uint16_t ZIP_METHOD_DEFLATED = 8;
constexpr size_t CIPHER_BLOCK = 16;
// The low byte of an encrypted stat whose data cannot be read: not stored in the archive, or not
// an IV and whole cipher blocks.
constexpr uint16_t ENCRYPTED_UNREADABLE = 0xFF;
// An estimated plaintext size is never below this (ZipFile::METHOD_SIZE_ESTIMATED).
constexpr uint32_t FULL_INFLATE_WINDOW = 32768;

uint16_t plainMethod(const ZipFile::FileStatSlim& stat) {
  return ZipFile::isEncrypted(stat) ? static_cast<uint16_t>(stat.method & 0xFF) : stat.method;
}

// ---- Protected archives ----
// The archives registered with ZipFile::protect(), oldest first, empty slots last. Every call into
// a Protection happens under g_protectionLock, so replacing one never pulls it from under a caller.
struct ProtectedArchive {
  std::string path;
  std::unique_ptr<ZipFile::Protection> protection;
};
BssMutex g_protectionLock;
ProtectedArchive g_protectedArchives[ZipFile::PROTECTED_ARCHIVES];
// How many are registered: while none is, a plain book's lookups and reads never take the lock.
std::atomic<uint8_t> g_protectedCount{0};

// The caller holds g_protectionLock.
ZipFile::Protection* protectionFor(const std::string& path) {
  for (auto& archive : g_protectedArchives) {
    if (archive.protection && archive.path == path) return archive.protection.get();
  }
  return nullptr;
}

void wipe(void* data, const size_t len) {
  volatile auto* p = static_cast<volatile uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) p[i] = 0;
}

// One encrypted entry's decryption: the key schedule and the CBC chain, on the heap (a few hundred
// bytes that no caller's arena budget counts), set up from the archive's protection when the read
// opens and needing nothing of it afterwards.
class EntryCipher {
 public:
  EntryCipher() = default;
  ~EntryCipher() { reset(); }
  EntryCipher(const EntryCipher&) = delete;
  EntryCipher& operator=(const EntryCipher&) = delete;

  // Reads the entry's IV from `file`, positioned at the entry's data, and starts the chain with the
  // content key of the archive at `archivePath`. False, logged, when no protection is registered
  // for that archive or the state cannot be allocated.
  bool begin(const std::string& archivePath, FsFile& file) {
    reset();
    uint8_t key[32];
    size_t keyLen = 0;
    const ZipFile::CipherOps* ops = nullptr;
    {
      std::lock_guard<BssMutex> hold(g_protectionLock);
      if (const ZipFile::Protection* protection = protectionFor(archivePath)) {
        keyLen = protection->key(key);
        ops = &protection->cipher();
      }
    }
    bool ok = false;
    if (ops == nullptr) {
      LOG_ERR("ZIP", "Encrypted entry, but no key for %s", archivePath.c_str());
    } else if (keyLen != 16 && keyLen != 32) {
      LOG_ERR("ZIP", "Content key of %zu bytes for %s", keyLen, archivePath.c_str());
    } else {
      ok = startChain(*ops, key, keyLen, file);
    }
    wipe(key, sizeof(key));
    return ok;
  }

  bool decrypt(uint8_t* data, const size_t len) { return ops_->decrypt(state_.get(), data, len); }

  // The plaintext length of the entry's last chunk, its padding taken off: PKCS#7 for a 16-byte key,
  // left on when it does not check out; for a 32-byte key xmlenc's, whose fill bytes are random and
  // only the count is meaningful (Readium LCP). The rules of Free-Ink's ProtectedBook.
  size_t unpad(const uint8_t* data, const size_t len) const {
    if (len == 0) return 0;
    const uint8_t pad = data[len - 1];
    if (pad < 1 || pad > CIPHER_BLOCK || pad > len) return len;
    if (!xmlencPadding_) {
      for (size_t i = len - pad; i < len; ++i) {
        if (data[i] != pad) return len;
      }
    }
    return len - pad;
  }

  void reset() {
    if (ops_ != nullptr && state_) ops_->end(state_.get());
    state_.reset();
    ops_ = nullptr;
  }

 private:
  bool startChain(const ZipFile::CipherOps& ops, const uint8_t* key, const size_t keyLen, FsFile& file) {
    uint8_t iv[CIPHER_BLOCK];
    if (file.read(iv, sizeof(iv)) != static_cast<int>(sizeof(iv))) {
      LOG_ERR("ZIP", "Failed to read an encrypted entry's IV");
      return false;
    }
    const size_t words = (ops.stateBytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
    state_ = makeUniqueNoThrow<std::max_align_t[]>(words > 0 ? words : 1);
    if (!state_) {
      LOG_ERR("ZIP", "Out of memory for an entry's cipher state (%zu bytes)", ops.stateBytes);
      return false;
    }
    if (!ops.begin(state_.get(), key, keyLen, iv)) {
      LOG_ERR("ZIP", "Cipher setup failed");
      state_.reset();
      return false;
    }
    ops_ = &ops;
    xmlencPadding_ = keyLen == 32;
    return true;
  }

  const ZipFile::CipherOps* ops_ = nullptr;
  std::unique_ptr<std::max_align_t[]> state_;
  bool xmlencPadding_ = false;
};

// The next piece of an entry's data, into `buf`: up to `cap` bytes straight from the file, or for
// an encrypted entry (`cipher`) whole blocks, decrypted, the padding taken off the last. Returns the
// piece's length, 0 at the end of the data (also when the last block was all padding), or -1 on a
// read or decrypt error, logged.
int readEntryChunk(FsFile& file, size_t& remaining, uint8_t* buf, const size_t cap, EntryCipher* cipher) {
  if (remaining == 0) return 0;
  size_t toRead = std::min(remaining, cap);
  if (cipher != nullptr) toRead -= toRead % CIPHER_BLOCK;
  if (toRead == 0) {
    LOG_ERR("ZIP", "Read buffer of %zu bytes holds no cipher block", cap);
    return -1;
  }
  // HalFile::read() reports errors as a negative int. Assigned straight to a size_t, that
  // underflowed the remaining count and made a huge read length: uzlib's source_limit went far
  // past the end of the buffer and it inflated out of bounds (ported from crosspoint-reader PR
  // #3244, Foulad / @sfoulad), and a STORED stream handed its sink a 4 GB write out of the buffer
  // (PR #3979, phucisstupid).
  const int result = file.read(buf, toRead);
  if (result < 0) {
    LOG_ERR("ZIP", "Failed to read compressed data: %d", result);
    return -1;
  }
  size_t got = static_cast<size_t>(result);
  if (got == 0 || (cipher != nullptr && got != toRead)) {
    LOG_ERR("ZIP", "Entry data ends early: %zu of %zu bytes", got, toRead);
    return -1;
  }
  remaining -= got;
  if (cipher != nullptr) {
    if (!cipher->decrypt(buf, got)) {
      LOG_ERR("ZIP", "Decryption failed");
      return -1;
    }
    if (remaining == 0) got = cipher->unpad(buf, got);
  }
  return static_cast<int>(got);
}

// Up to `want` bytes of an encrypted STORED entry's plaintext into `out`: whole blocks decrypted
// where they land, a last partial one through a block on the stack. Returns the count.
size_t readDecryptedPrefix(FsFile& file, size_t& remaining, EntryCipher& cipher, uint8_t* out, const size_t want) {
  size_t got = 0;
  while (got < want) {
    const size_t room = want - got;
    if (room >= CIPHER_BLOCK) {
      const int n = readEntryChunk(file, remaining, out + got, room, &cipher);
      if (n <= 0) break;
      got += static_cast<size_t>(n);
      continue;
    }
    uint8_t block[CIPHER_BLOCK];
    const int n = readEntryChunk(file, remaining, block, sizeof(block), &cipher);
    if (n > 0) {
      const size_t take = std::min(room, static_cast<size_t>(n));
      memcpy(out + got, block, take);
      got += take;
    }
    break;
  }
  return got;
}

// Logs and refuses an encrypted entry whose data is not an IV and whole cipher blocks stored in the
// archive.
bool encryptedLayoutReadable(const ZipFile::FileStatSlim& stat) {
  if (!ZipFile::isEncrypted(stat) || plainMethod(stat) != ENCRYPTED_UNREADABLE) return true;
  LOG_ERR("ZIP", "Encrypted entry at %lu is not stored as IV and cipher blocks",
          static_cast<unsigned long>(stat.localHeaderOffset));
  return false;
}

// A Print into a caller's buffer that refuses more than the buffer holds; with no buffer, it counts.
class MemoryPrint final : public Print {
 public:
  MemoryPrint(uint8_t* data, const size_t capacity) : data_(data), capacity_(capacity) {}
  size_t write(const uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* buf, const size_t n) override {
    if (data_ != nullptr) {
      if (n > capacity_ - written_) return 0;
      memcpy(data_ + written_, buf, n);
    }
    written_ += n;
    return n;
  }
  size_t written() const { return written_; }

 private:
  uint8_t* data_;
  size_t capacity_;
  size_t written_ = 0;
};
}  // namespace

struct ZipInflateCtx {
  InflateReader reader;  // Must be first — callback casts uzlib_uncomp* to ZipInflateCtx*
  FsFile* file = nullptr;
  size_t fileRemaining = 0;
  uint8_t* readBuf = nullptr;
  size_t readBufSize = 0;
  EntryCipher* cipher = nullptr;  // an encrypted entry's; null for a plain one
};

namespace {
// A uzlib READ callback: it returns the next byte, so 0 is data and -1 is the only way to say "no
// more" (crosspoint-reader's fill callback returns a byte count, where `return 0` says the same).
int zipReadCallback(uzlib_uncomp* uncomp) {
  auto* ctx = reinterpret_cast<ZipInflateCtx*>(uncomp);
  const int got = readEntryChunk(*ctx->file, ctx->fileRemaining, ctx->readBuf, ctx->readBufSize, ctx->cipher);
  if (got <= 0) return -1;
  uncomp->source = ctx->readBuf + 1;
  uncomp->source_limit = ctx->readBuf + got;
  return ctx->readBuf[0];
}
}  // namespace

ZipFile::FileStatSlim ZipFile::encryptedStat(const FileStatSlim& raw, const EncryptedEntry& entry) {
  FileStatSlim stat = raw;
  if (raw.method != ZIP_METHOD_STORED || raw.compressedSize < 2 * CIPHER_BLOCK ||
      raw.compressedSize % CIPHER_BLOCK != 0) {
    stat.method = METHOD_ENCRYPTED | ENCRYPTED_UNREADABLE;
    return stat;
  }
  stat.method = METHOD_ENCRYPTED | (entry.deflated ? ZIP_METHOD_DEFLATED : ZIP_METHOD_STORED);
  if (entry.sizeKnown) {
    stat.uncompressedSize = entry.plainSize;
  } else {
    stat.method |= METHOD_SIZE_ESTIMATED;
    stat.uncompressedSize = std::max<uint32_t>(raw.compressedSize - CIPHER_BLOCK, FULL_INFLATE_WINDOW);
  }
  return stat;
}

bool ZipFile::protect(const std::string& path, std::unique_ptr<Protection> protection) {
  if (!protection) return false;
  std::unique_ptr<Protection> dropped;  // destroyed once the lock is released
  {
    std::lock_guard<BssMutex> hold(g_protectionLock);
    ProtectedArchive* slot = nullptr;
    for (auto& archive : g_protectedArchives) {
      if (archive.protection && archive.path == path) slot = &archive;
    }
    if (slot == nullptr) {
      for (auto& archive : g_protectedArchives) {
        if (!archive.protection) {
          slot = &archive;
          break;
        }
      }
    }
    if (slot == nullptr) {
      LOG_INF("ZIP", "Dropping the protection of %s", g_protectedArchives[0].path.c_str());
      dropped = std::move(g_protectedArchives[0].protection);
      for (size_t i = 1; i < PROTECTED_ARCHIVES; ++i) {
        g_protectedArchives[i - 1] = std::move(g_protectedArchives[i]);
      }
      slot = &g_protectedArchives[PROTECTED_ARCHIVES - 1];
    } else {
      dropped = std::move(slot->protection);
    }
    slot->path = path;
    slot->protection = std::move(protection);
    uint8_t count = 0;
    for (const auto& archive : g_protectedArchives) count += archive.protection ? 1 : 0;
    g_protectedCount.store(count, std::memory_order_release);
  }
  return true;
}

void ZipFile::unprotect(const std::string& path) {
  std::unique_ptr<Protection> dropped;
  std::lock_guard<BssMutex> hold(g_protectionLock);
  size_t kept = 0;
  for (auto& archive : g_protectedArchives) {
    if (archive.protection && archive.path == path) {
      dropped = std::move(archive.protection);
      archive.path.clear();
      continue;
    }
    if (archive.protection && &g_protectedArchives[kept] != &archive) {
      g_protectedArchives[kept] = std::move(archive);
    }
    if (g_protectedArchives[kept].protection) ++kept;
  }
  g_protectedCount.store(static_cast<uint8_t>(kept), std::memory_order_release);
}

bool ZipFile::isProtected(const std::string& path) {
  if (g_protectedCount.load(std::memory_order_acquire) == 0) return false;
  std::lock_guard<BssMutex> hold(g_protectionLock);
  return protectionFor(path) != nullptr;
}

void ZipFile::applyProtection(FileStatSlim* stat) const {
  if (g_protectedCount.load(std::memory_order_acquire) == 0 || isEncrypted(*stat)) return;
  EncryptedEntry entry;
  {
    std::lock_guard<BssMutex> hold(g_protectionLock);
    Protection* const protection = protectionFor(filePath);
    if (protection == nullptr || !protection->find(stat->localHeaderOffset, &entry)) return;
  }
  *stat = encryptedStat(*stat, entry);
}

static std::string normalizeZipPath(const char* filename) {
  std::string normalized;
  normalized.reserve(strlen(filename));
  for (const char* p = filename; *p; ++p) {
    if (*p == '\\') {
      normalized.push_back('/');
    } else {
      normalized.push_back(*p);
    }
  }
  while (!normalized.empty() && normalized.front() == '/') {
    normalized.erase(normalized.begin());
  }
  return normalized;
}

namespace {
constexpr uint32_t CENTRAL_DIR_SIGNATURE = 0x02014b50;
// A central-directory record's fixed fields after its signature, up to the name.
constexpr size_t CENTRAL_DIR_FIXED_BYTES = 42;
// The batch walks' read window: SD reads come in sectors, and a record is ~46 bytes plus its name.
constexpr size_t CENTRAL_DIR_WINDOW_BYTES = 4096;
// A lookup by name reads through a window too: from the lookup region when the ZipFile has one,
// else a small one from the heap, which section builds call it on.
constexpr size_t LOOKUP_REGION_WINDOW_BYTES = 4096;
constexpr size_t LOOKUP_HEAP_WINDOW_BYTES = 1024;

// One central-directory record as the walker hands it over.
struct CentralDirRecord {
  const char* name;  // not NUL-terminated
  uint16_t nameLen;
  ZipFile::FileStatSlim stat;
  uint32_t offset;  // of the record
  uint32_t next;    // of the record after it
};

// Walks the central directory from the reader's position, calling onEntry(record) for each entry
// whose name fits 255 bytes, until it returns false, the directory ends, or a record starts at or
// past `stopAt`. Each record is three reads of the window (fixed fields, name, the skip past extra
// field and comment) where a walk through the file itself was about a dozen card calls per entry.
// False when the card cut it short: there may be more entries.
template <typename OnEntry>
bool walkCentralDirectory(serialization::BufferedFileReader& in, OnEntry&& onEntry,
                          const uint32_t stopAt = UINT32_MAX) {
  char name[256];
  uint8_t fixed[CENTRAL_DIR_FIXED_BYTES];
  uint32_t sig = 0;
  for (uint32_t offset = in.position(); offset < stopAt; offset = in.position()) {
    if (!in.readPod(sig) || sig != CENTRAL_DIR_SIGNATURE || !in.read(fixed, sizeof(fixed))) break;
    ZIP_SCAN_STAT_ENTRY();
    CentralDirRecord r;
    uint16_t extraLen, commentLen;
    memcpy(&r.stat.method, fixed + 6, sizeof(r.stat.method));
    memcpy(&r.stat.compressedSize, fixed + 16, sizeof(r.stat.compressedSize));
    memcpy(&r.stat.uncompressedSize, fixed + 20, sizeof(r.stat.uncompressedSize));
    memcpy(&r.nameLen, fixed + 24, sizeof(r.nameLen));
    memcpy(&extraLen, fixed + 26, sizeof(extraLen));
    memcpy(&commentLen, fixed + 28, sizeof(commentLen));
    memcpy(&r.stat.localHeaderOffset, fixed + 38, sizeof(r.stat.localHeaderOffset));
    r.name = name;
    r.offset = offset;
    r.next = offset + sizeof(sig) + CENTRAL_DIR_FIXED_BYTES + r.nameLen + extraLen + commentLen;
    if (r.nameLen < sizeof(name)) {
      if (!in.read(name, r.nameLen)) break;
      if (!onEntry(r)) return true;
    }
    in.seek(r.next);
  }
  return !in.cardFailed();
}

// The read window of one lookup by name: a block of `region` when it has room, released when the
// lookup ends (LIFO-safe: nothing reserves after it meanwhile), else LOOKUP_HEAP_WINDOW_BYTES of
// heap, else none (the walk then reads straight from the file).
class LookupWindow {
 public:
  explicit LookupWindow(BuildArena* region) {
    if (region != nullptr && region->valid() &&
        region->capacity() - region->used() >= LOOKUP_REGION_WINDOW_BYTES + alignof(std::max_align_t)) {
      block_ = region->reserveBlock();
      data_ = static_cast<uint8_t*>(region->alloc(LOOKUP_REGION_WINDOW_BYTES));
      if (data_ != nullptr) {
        region_ = region;
        size_ = LOOKUP_REGION_WINDOW_BYTES;
        return;
      }
      region->release(block_);
    }
    heap_ = makeUniqueNoThrow<uint8_t[]>(LOOKUP_HEAP_WINDOW_BYTES);
    data_ = heap_.get();
    size_ = data_ != nullptr ? LOOKUP_HEAP_WINDOW_BYTES : 0;
  }
  ~LookupWindow() {
    if (region_ != nullptr && block_.valid()) region_->release(block_);
  }
  LookupWindow(const LookupWindow&) = delete;
  LookupWindow& operator=(const LookupWindow&) = delete;
  uint8_t* data() const { return data_; }
  size_t size() const { return size_; }

 private:
  BuildArena* region_ = nullptr;
  BuildArena::Block block_;
  std::unique_ptr<uint8_t[]> heap_;
  uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

// The byte that the escape at `p` stands for ("%20": a space); -1 when none starts there.
int escapedByte(const char* const p, const char* const end) {
  const auto digit = [](const char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
  };
  if (end - p < 3 || *p != '%') return -1;
  const int high = digit(p[1]);
  const int low = digit(p[2]);
  return high < 0 || low < 0 ? -1 : high << 4 | low;
}

// The bytes of a name as names are compared, for the lookup and for NameKey: none of the slashes at its start, '/' for
// a backslash, and what an escape stands for, in an entry's name from `escapesFrom` on.
class NameBytes {
 public:
  static constexpr size_t NO_ESCAPES = std::string_view::npos;
  NameBytes(const std::string_view name, const size_t escapesFrom)
      : p_(name.data()),
        end_(name.data() + name.size()),
        escapes_(escapesFrom < name.size() ? name.data() + escapesFrom : end_) {
    while (p_ != end_ && (*p_ == '/' || *p_ == '\\')) ++p_;
  }
  // -1 at the end.
  int next() {
    if (p_ == end_) return -1;
    int byte = p_ >= escapes_ ? escapedByte(p_, end_) : -1;
    p_ += byte >= 0 ? 3 : 1;
    if (byte < 0) byte = static_cast<unsigned char>(p_[-1]);
    return byte == '\\' ? '/' : byte;
  }

 private:
  const char* p_;
  const char* end_;
  const char* escapes_;
};

// How the bytes of an entry's name compare with those of the path asked for. No allocation: the old lookup built two
// strings per entry it passed, thousands per lookup.
ZipFile::NameMatch compareNames(NameBytes entry, NameBytes path) {
  bool exact = true;
  while (true) {
    const int e = entry.next();
    const int p = path.next();
    if (e != p) {
      if (e < 0 || p < 0 || std::tolower(e) != std::tolower(p)) return ZipFile::NameMatch::None;
      exact = false;
    } else if (e < 0) {
      return exact ? ZipFile::NameMatch::Exact : ZipFile::NameMatch::IgnoringCase;
    }
  }
}

// How an entry's name, as it stands, compares with `target` (already normalised: forward slashes, no leading slash).
ZipFile::NameMatch matchEntryName(std::string_view name, const std::string& target) {
  while (!name.empty() && (name.front() == '/' || name.front() == '\\')) name.remove_prefix(1);
  if (name.size() != target.size()) return ZipFile::NameMatch::None;  // nearly every entry passed on the way
  return compareNames(NameBytes(name, NameBytes::NO_ESCAPES), NameBytes(target, NameBytes::NO_ESCAPES));
}

// Whether a name can have escapes at all: it holds more than the characters no address escapes. That is RFC 3986, 2.3
// without '~', which older encoders do escape.
bool canBeEscaped(const std::string& target) {
  return std::any_of(target.begin(), target.end(), [](const char c) {
    return !std::isalnum(static_cast<unsigned char>(c)) && strchr("/-._", c) == nullptr;
  });
}

// A table-full of spine items a walk: the stat a chapter is opened with, and nothing besides.
static_assert(sizeof(ZipFile::StatTarget) == 24, "StatTarget grew");

// Hands every target of that name to `fill`, the targets sorted by StatTarget::before. Returns how
// many it handed over.
template <typename Fill>
int forEachTargetNamed(ZipFile::StatTarget* const begin, ZipFile::StatTarget* const end, const ZipFile::StatTarget& key,
                       Fill&& fill) {
  int n = 0;
  for (auto* it = std::lower_bound(begin, end, key, ZipFile::StatTarget::before);
       it != end && it->hash == key.hash && it->len == key.len; ++it, ++n) {
    fill(*it);
  }
  return n;
}
}  // namespace

ZipFile::StatTarget ZipFile::StatTarget::named(const std::string_view path) {
  StatTarget t;
  t.hash = HashUtils::fnvHash64(path.data(), path.size());
  t.len = static_cast<uint16_t>(path.size());
  return t;
}

std::optional<ZipFile::StatTarget> ZipFile::StatTarget::unescaped(const std::string_view entry) {
  if (entry.find('%') == std::string_view::npos) return std::nullopt;  // nearly every name
  StatTarget t = named({});
  bool any = false;
  const char* const end = entry.data() + entry.size();
  for (const char* p = entry.data(); p != end; ++t.len) {
    const int byte = escapedByte(p, end);
    const char c = byte >= 0 ? static_cast<char>(byte) : *p;
    t.hash = HashUtils::fnvHash64(&c, 1, t.hash);
    p += byte >= 0 ? 3 : 1;
    any |= byte >= 0;
  }
  return any ? std::optional(t) : std::nullopt;
}

bool ZipFile::KnownEntries::add(const std::string_view name, const FileStatSlim& stat) {
  if (count_ == CAPACITY || name.size() > NAME_BYTES - used_) {
    overflowed_ = true;
    return false;
  }
  memcpy(names_ + used_, name.data(), name.size());
  entries_[count_++] = {static_cast<uint16_t>(used_), static_cast<uint16_t>(name.size()), stat};
  used_ += name.size();
  return true;
}

const ZipFile::FileStatSlim* ZipFile::KnownEntries::find(const std::string_view name) const {
  for (size_t i = 0; i < count_; i++) {
    if (this->name(i) == name) return &entries_[i].stat;
  }
  return nullptr;
}

const ZipFile::StatTarget* ZipFile::StatTarget::find(const StatTarget* const begin, const StatTarget* const end,
                                                     const std::string_view path) {
  if (begin == nullptr || begin == end) return nullptr;
  const StatTarget key = named(path);
  const StatTarget* const it = std::lower_bound(begin, end, key, before);
  return it != end && it->hash == key.hash && it->len == key.len ? it : nullptr;
}

bool ZipFile::isEscapedName(const std::string_view entry, const std::string_view path) {
  // From the start on, or behind a folder: that of the package document may be asked for as the archive has it, where
  // the names in it are decoded.
  for (size_t from = 0; entry.find('%', from) != std::string_view::npos;) {
    if (compareNames(NameBytes(entry, from), NameBytes(path, NameBytes::NO_ESCAPES)) != NameMatch::None) return true;
    const size_t slash = entry.find_first_of("/\\", from);
    if (slash == std::string_view::npos) break;
    from = slash + 1;
  }
  return false;
}

ZipFile::NameKey ZipFile::NameKey::of(const std::string_view name, const bool unescape) {
  NameBytes bytes(name, unescape ? 0 : NameBytes::NO_ESCAPES);
  NameKey key{HashUtils::fnvHash64("", 0), 0};
  uint64_t exact = key.folded;
  for (int byte = bytes.next(); byte >= 0; byte = bytes.next()) {
    const char c = static_cast<char>(byte);
    const char folded = static_cast<char>(std::tolower(byte));
    exact = HashUtils::fnvHash64(&c, 1, exact);
    key.folded = HashUtils::fnvHash64(&folded, 1, key.folded);
  }
  key.exact = static_cast<uint16_t>(exact ^ exact >> 16 ^ exact >> 32 ^ exact >> 48);
  return key;
}

ZipFile::Lookup ZipFile::lookUp(const char* filename, FileStatSlim* fileStat) {
  // A card fails a read now and then, and the callers lay out, compile and record by the answer.
  const Lookup first = lookUpOnce(filename, fileStat);
  return first == Lookup::Unreadable ? lookUpOnce(filename, fileStat) : first;
}

ZipFile::Lookup ZipFile::lookUpOnce(const char* filename, FileStatSlim* fileStat) {
  const std::string target = normalizeZipPath(filename);
  if (knownEntries_ != nullptr) {
    if (const FileStatSlim* known = knownEntries_->find(target)) {
      *fileStat = *known;
      applyProtection(fileStat);
      return Lookup::Found;
    }
  }

  const ScopedOpenClose zip{*this};
  if (!zip) {
    LOG_ERR("ZIP", "lookUp: failed to open zip for %s", filename);
    return Lookup::Unreadable;
  }

  if (const Lookup directory = findDirectory(); directory != Lookup::Found) {
    LOG_ERR("ZIP", "lookUp: no central directory for %s", filename);
    return directory;
  }

  // From the cursor (just past the previous match) to the end, then from the start up to the
  // cursor: the entry wanted next is often the one after the last. The first entry that matches
  // exactly or ignoring case wins. Only when none does in the whole directory, and the name can have
  // escapes, a second walk looks for one that has them in the archive (isEscapedName): a book whose
  // names are right never pays for it.
  const uint32_t startPos = lastCentralDirPosValid ? lastCentralDirPos : zipDetails.centralDirOffset;
  const LookupWindow window(lookupScratch_);
  serialization::BufferedFileReader in(file, window.data(), window.size());
  bool whole = true;  // the card gave all of the directory
  bool found = false;
  bool wrapped = false;
  bool escaped = false;
#ifdef BENCH_EXTRACT_PROFILE
  uint32_t scanned = 0;
#endif
  const auto match = [&](const CentralDirRecord& r) {
#ifdef BENCH_EXTRACT_PROFILE
    ++scanned;
#endif
    const std::string_view name(r.name, r.nameLen);
    const NameMatch m =
        escaped ? (isEscapedName(name, target) ? NameMatch::Escaped : NameMatch::None) : matchEntryName(name, target);
    if (m == NameMatch::None) return true;
    if (m != NameMatch::Exact) {
      LOG_DBG("ZIP", "lookUp: %s match for %s => %.*s", escaped ? "escaped" : "case-insensitive", filename,
              static_cast<int>(r.nameLen), r.name);
    }
    *fileStat = r.stat;
    lastCentralDirPos = r.next;
    lastCentralDirPosValid = true;
    found = true;
    return false;
  };
  const auto walk = [&] {
    ZIP_SCAN_STAT_WALK();
    in.seek(startPos);
    whole = walkCentralDirectory(in, match);
    wrapped = !found && startPos != zipDetails.centralDirOffset;
    if (wrapped) {
      in.seek(zipDetails.centralDirOffset);
      whole = walkCentralDirectory(in, match, startPos) && whole;
    }
  };
  walk();
  if (!found && whole && canBeEscaped(target)) {
    escaped = true;
    walk();
  }

  if (found) {
    applyProtection(fileStat);
  } else if (whole) {
    LOG_DBG("ZIP", "lookUp: entry not found after scan: %s (normalized=%s)", filename, target.c_str());
  } else {
    LOG_ERR("ZIP", "lookUp: the card did not give the whole directory for %s", filename);
  }
#ifdef BENCH_EXTRACT_PROFILE
  LOG_INF("ZIP", "STATSCAN entries=%lu wrapped=%d found=%d", static_cast<unsigned long>(scanned), wrapped ? 1 : 0,
          found ? 1 : 0);
#endif

  if (found) return Lookup::Found;
  return whole ? Lookup::NotThere : Lookup::Unreadable;
}

bool ZipFile::getStoredEntryRange(const char* filename, uint32_t* offset, uint32_t* size) {
  if (!offset || !size) return false;
  const ScopedOpenClose zip{*this};
  if (!zip) return false;

  FileStatSlim fileStat = {};
  if (!loadFileStatSlim(filename, &fileStat)) return false;
  // An encrypted entry's method is never plain STORED: its ciphertext is never handed out.
  if (fileStat.method != ZIP_METHOD_STORED) return false;

  const long dataOffset = getDataOffset(fileStat);
  if (dataOffset < 0) return false;

  *offset = static_cast<uint32_t>(dataOffset);
  *size = fileStat.uncompressedSize;  // identical to compressedSize for a stored entry
  return true;
}

long ZipFile::getDataOffset(const FileStatSlim& fileStat) {
  const ScopedOpenClose zip{*this};
  if (!zip) return -1;

  constexpr auto localHeaderSize = 30;

  uint8_t pLocalHeader[localHeaderSize];
  const uint64_t fileOffset = fileStat.localHeaderOffset;

  file.seek(fileOffset);
  const size_t read = file.read(pLocalHeader, localHeaderSize);

  if (read != localHeaderSize) {
    LOG_ERR("ZIP", "Something went wrong reading the local header");
    return -1;
  }

  if (pLocalHeader[0] + (pLocalHeader[1] << 8) + (pLocalHeader[2] << 16) + (pLocalHeader[3] << 24) !=
      0x04034b50 /* ZIP local file header signature */) {
    LOG_ERR("ZIP", "Not a valid zip file header");
    return -1;
  }

  const uint16_t filenameLength = pLocalHeader[26] + (pLocalHeader[27] << 8);
  const uint16_t extraOffset = pLocalHeader[28] + (pLocalHeader[29] << 8);
  return fileOffset + localHeaderSize + filenameLength + extraOffset;
}

ZipFile::Lookup ZipFile::findDirectory() {
  if (zipDetails.isSet) {
    return Lookup::Found;
  }

  const ScopedOpenClose zip{*this};
  if (!zip) return Lookup::Unreadable;

  const size_t fileSize = file.size();
  if (fileSize < 22) {
    LOG_ERR("ZIP", "File too small to be a valid zip");
    return Lookup::NotThere;  // Minimum EOCD size is 22 bytes
  }

  // Scan backwards from end-of-file for the EOCD signature (0x06054b50).
  // ZIP spec allows up to 65535+22 bytes of comment after EOCD, so the
  // signature can be up to 65557 bytes from the end.  To avoid a large
  // heap allocation on the memory-constrained ESP32-C3, we use a fixed
  // 4KB window that starts at end-of-file and steps backwards only when
  // no signature is found, checking the window nearest EOF first.  This
  // guarantees we resolve to the EOCD nearest EOF (the correct one per
  // spec) instead of a false PK\x05\x06 sequence earlier in the file,
  // and it keeps the common case (no archive comment) to a single 4KB
  // read instead of scanning the full 65557-byte region.  Each step
  // overlaps the previous window by 21 bytes so an EOCD record spanning
  // a window boundary is never missed (EOCD minimum size is 22 bytes).
  constexpr size_t BUF_SIZE = 4096;
  constexpr size_t MAX_SCAN = 65557;
  constexpr size_t OVERLAP = 21;  // EOCD min size - 1

  auto buffer = makeUniqueNoThrow<uint8_t[]>(BUF_SIZE);
  if (!buffer) {
    LOG_ERR("ZIP", "Failed to allocate EOCD scan buffer (%zu bytes)", BUF_SIZE);
    return Lookup::Unreadable;
  }

  const size_t totalScannable = fileSize < MAX_SCAN ? fileSize : MAX_SCAN;
  const size_t scanFloor = fileSize - totalScannable;

  size_t windowEnd = fileSize;
  while (true) {
    const size_t windowStart = windowEnd > scanFloor + BUF_SIZE ? windowEnd - BUF_SIZE : scanFloor;
    const size_t windowLen = windowEnd - windowStart;
    if (windowLen < 22) break;  // Not enough bytes left to hold an EOCD record

    if (!file.seek(windowStart)) {
      LOG_ERR("ZIP", "EOCD scan: seek to %zu failed", windowStart);
      return Lookup::Unreadable;
    }

    size_t filled = 0;
    while (filled < windowLen) {
      const int n = file.read(buffer.get() + filled, windowLen - filled);
      if (n <= 0) {
        LOG_ERR("ZIP", "EOCD scan: read failed in window [%zu, %zu), got %zu/%zu bytes", windowStart, windowEnd, filled,
                windowLen);
        return Lookup::Unreadable;
      }
      filled += static_cast<size_t>(n);
    }

    // Search this window from the end towards the start so the match
    // nearest EOF wins within the window (only one EOCD exists per valid
    // ZIP, but this keeps behaviour well-defined if a comment happens to
    // contain the signature bytes).
    for (int i = static_cast<int>(windowLen) - 22; i >= 0; i--) {
      uint32_t candidate;
      memcpy(&candidate, &buffer[i], sizeof(candidate));
      if (candidate == 0x06054b50) {
        memcpy(&zipDetails.totalEntries, &buffer[i + 10], sizeof(zipDetails.totalEntries));
        memcpy(&zipDetails.centralDirSize, &buffer[i + 12], sizeof(zipDetails.centralDirSize));
        memcpy(&zipDetails.centralDirOffset, &buffer[i + 16], sizeof(zipDetails.centralDirOffset));
        zipDetails.fileSize = static_cast<uint32_t>(fileSize);
        uint16_t date = 0;
        uint16_t time = 0;
        zipDetails.modified = file.getModifyDateTime(&date, &time) ? (uint32_t{date} << 16) | time : 0;
        zipDetails.isSet = true;
        LOG_DBG("ZIP", "EOCD found at offset %zu in file", windowStart + static_cast<size_t>(i));
        return Lookup::Found;
      }
    }

    if (windowStart <= scanFloor) break;
    windowEnd = windowStart + OVERLAP;
  }

  LOG_ERR("ZIP", "EOCD signature not found in zip file (scanned last %zu bytes)", totalScannable);
  return Lookup::NotThere;
}

bool ZipFile::contentFingerprint(uint64_t* out,
                                 void (*const visit)(void* ctx, std::string_view name, const FileStatSlim& stat),
                                 void* const ctx) {
  if (!out) return false;
  if (!loadZipDetails()) return false;
  const ScopedOpenClose zip{*this};
  if (!zip) return false;

  // Incremental FNV-1a 64 mixing helpers (same constants as HashUtils).
  uint64_t hash = 14695981039346656037ull;
  const auto mixBytes = [&hash](const void* data, const size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) {
      hash ^= p[i];
      hash *= 1099511628211ull;
    }
  };
  const auto mixPod = [&mixBytes](const auto v) { mixBytes(&v, sizeof(v)); };

  // Buffered walk: the per-entry field reads below would otherwise be ~12
  // separate FsFile calls per entry (~1.5 ms each on device — seconds for a
  // 1000+-entry book). Through the 4 KB window they collapse into a few
  // sequential SD reads; the per-entry skips stay inside the window for free.
  ZIP_SCAN_STAT_WALK();
  serialization::BufferedFileReader reader(file);
  reader.seek(zipDetails.centralDirOffset);
  char nameBuf[256];
  uint32_t entries = 0;
  uint32_t sig;
  while (reader.readPod(sig) && sig == 0x02014b50) {
    ZIP_SCAN_STAT_ENTRY();
    reader.seek(reader.position() + 6);  // versionMadeBy, versionNeeded, flags
    uint16_t method, nameLen, extraLen, commentLen;
    uint32_t crc32, compSz, uncompSz, localOff;
    if (!reader.readPod(method)) return false;
    // DOS mod time + date: excluded so a content-identical re-zip matches
    reader.seek(reader.position() + 4);
    if (!reader.readPod(crc32) || !reader.readPod(compSz) || !reader.readPod(uncompSz) || !reader.readPod(nameLen) ||
        !reader.readPod(extraLen) || !reader.readPod(commentLen)) {
      return false;
    }
    reader.seek(reader.position() + 8);  // disk#, internal attrs, external attrs
    if (!reader.readPod(localOff)) return false;

    // Name in bounded chunks: entry names may exceed the stack buffer.
    size_t nameRemaining = nameLen;
    while (nameRemaining > 0) {
      const size_t take = nameRemaining < sizeof(nameBuf) ? nameRemaining : sizeof(nameBuf);
      if (!reader.read(nameBuf, take)) return false;
      mixBytes(nameBuf, take);
      nameRemaining -= take;
    }
    mixPod(crc32);
    mixPod(uncompSz);
    mixPod(method);
    mixPod(localOff);
    entries++;
    // A name that fits the buffer is all in it now, as walkCentralDirectory would show it.
    if (visit != nullptr && nameLen < sizeof(nameBuf)) {
      visit(ctx, std::string_view(nameBuf, nameLen), FileStatSlim{method, compSz, uncompSz, localOff});
    }

    reader.seek(reader.position() + extraLen + commentLen);
  }
  if (reader.cardFailed()) {
    LOG_ERR("ZIP", "The card did not give the whole directory: no fingerprint");
    return false;
  }
  mixPod(entries);
  *out = hash;
  return entries > 0;
}

bool ZipFile::open() {
  if (!Storage.openFileForRead("ZIP", filePath, file)) {
    return false;
  }
  return true;
}

bool ZipFile::close() {
  if (file) {
    file.close();
  }
  // The lookup cursor is an offset into the archive, not into the handle: it stays good across a
  // close and a reopen, and a caller can hand it to the next ZipFile over the same book.
  return true;
}

bool ZipFile::getInflatedFileSize(const char* filename, size_t* size) {
  FileStatSlim fileStat = {};
  if (!loadFileStatSlim(filename, &fileStat)) {
    return false;
  }

  *size = static_cast<size_t>(fileStat.uncompressedSize);
  return true;
}

int ZipFile::fillFileStats(StatTarget* const targets, const size_t count, uint8_t* const window,
                           const size_t windowBytes) {
  if (targets == nullptr || count == 0) return 0;
  const ScopedOpenClose zip{*this};
  if (!zip || !loadZipDetails()) return 0;

  serialization::BufferedFileReader in(file, window, windowBytes);
  in.seek(zipDetails.centralDirOffset);
  ZIP_SCAN_STAT_WALK();
  int matched = 0;    // by their very names
  int unescaped = 0;  // by what an entry's escapes stand for, where none of the very name was seen
  const bool whole = walkCentralDirectory(in, [&](const CentralDirRecord& r) {
    const auto fill = [&](StatTarget& t) {
      t.method = r.stat.method;
      t.compressedSize = r.stat.compressedSize;
      t.uncompressedSize = r.stat.uncompressedSize;
      t.localHeaderOffset = r.stat.localHeaderOffset;
    };
    const std::string_view name(r.name, r.nameLen);
    const int named = forEachTargetNamed(targets, targets + count, StatTarget::named(name), fill);
    matched += named;
    if (named == 0) {
      if (const auto key = StatTarget::unescaped(name)) {
        unescaped += forEachTargetNamed(targets, targets + count, *key, [&](StatTarget& t) {
          if (!t.found()) fill(t);
        });
      }
    }
    return matched < static_cast<int>(count);
  });
  if (unescaped > 0) {
    // The part the card did not give may hold the entries of those very names: each is looked up on its own then.
    if (!whole) {
      for (StatTarget* t = targets; t != targets + count; ++t) t->localHeaderOffset = 0;
    }
    matched = static_cast<int>(std::count_if(targets, targets + count, [](const StatTarget& t) { return t.found(); }));
  }
  if (matched > 0 && g_protectedCount.load(std::memory_order_acquire) != 0) {
    for (StatTarget* t = targets; t != targets + count; ++t) {
      if (!t->found()) continue;
      FileStatSlim stat = t->stat();
      applyProtection(&stat);
      t->method = stat.method;
      t->compressedSize = stat.compressedSize;
      t->uncompressedSize = stat.uncompressedSize;
    }
  }
  return matched;
}

bool ZipFile::streamCentralDirectoryNames(void (*const visit)(void* ctx, std::string_view name), void* const ctx) {
  if (!loadZipDetails()) return false;
  const ScopedOpenClose zip{*this};
  if (!zip) return false;
  // First-open indexing walks every name once for the stylesheets the OPF does not list: King's
  // Avatar's 3300 entries took ~47000 card calls read field by field, about 0.8 s on the X3.
  serialization::BufferedFileReader in(file, CENTRAL_DIR_WINDOW_BYTES);
  in.seek(zipDetails.centralDirOffset);
  ZIP_SCAN_STAT_WALK();
  return walkCentralDirectory(in, [&](const CentralDirRecord& r) {
    visit(ctx, std::string_view{r.name, r.nameLen});
    return true;
  });
}

uint8_t* ZipFile::readFileToMemory(const char* filename, size_t* size, const bool trailingNullByte) {
  const ScopedOpenClose zip{*this};
  if (!zip) return nullptr;

  FileStatSlim fileStat = {};
  if (!loadFileStatSlim(filename, &fileStat)) return nullptr;
  if (isEncrypted(fileStat)) return readEncryptedToMemory(fileStat, size, trailingNullByte);

  const long fileOffset = getDataOffset(fileStat);
  if (fileOffset < 0) return nullptr;

  file.seek(fileOffset);

  const auto deflatedDataSize = fileStat.compressedSize;
  const auto inflatedDataSize = fileStat.uncompressedSize;
  // A corrupt entry (or a ZIP64 one, whose 32-bit size field holds the 0xFFFFFFFF marker) claims
  // 4 GB. With the trailing NUL that size wraps to a 0-byte allocation, which the read below would
  // then fill with the entry: a heap overflow from a crafted EPUB.
  if (trailingNullByte && inflatedDataSize == UINT32_MAX) {
    LOG_ERR("ZIP", "Entry claims %u bytes, refusing %s", static_cast<unsigned>(inflatedDataSize), filename);
    return nullptr;
  }
  const size_t dataSize = trailingNullByte ? size_t{inflatedDataSize} + 1 : inflatedDataSize;
  const auto data = static_cast<uint8_t*>(malloc(dataSize));
  if (data == nullptr) {
    LOG_ERR("ZIP", "Failed to allocate memory for output buffer (%zu bytes)", dataSize);
    return nullptr;
  }

  if (fileStat.method == ZIP_METHOD_STORED) {
    // no deflation, just read content
    const size_t dataRead = file.read(data, inflatedDataSize);

    if (dataRead != inflatedDataSize) {
      LOG_ERR("ZIP", "Failed to read data");
      free(data);
      return nullptr;
    }

    // Continue out of block with data set
  } else if (fileStat.method == ZIP_METHOD_DEFLATED) {
    // Read out deflated content from file
    const auto deflatedData = static_cast<uint8_t*>(malloc(deflatedDataSize));
    if (deflatedData == nullptr) {
      LOG_ERR("ZIP", "Failed to allocate memory for decompression buffer");
      free(data);
      return nullptr;
    }

    const size_t dataRead = file.read(deflatedData, deflatedDataSize);

    if (dataRead != deflatedDataSize) {
      LOG_ERR("ZIP", "Failed to read data, expected %d got %d", deflatedDataSize, dataRead);
      free(deflatedData);
      free(data);
      return nullptr;
    }

    bool success = false;
    {
      InflateReader r;
      r.init(false);
      r.setSource(deflatedData, deflatedDataSize);
      success = r.read(data, inflatedDataSize);
    }
    free(deflatedData);

    if (!success) {
      LOG_ERR("ZIP", "Failed to inflate file");
      free(data);
      return nullptr;
    }

    // Continue out of block with data set
  } else {
    LOG_ERR("ZIP", "Unsupported compression method");
    free(data);
    return nullptr;
  }

  if (trailingNullByte) data[inflatedDataSize] = '\0';
  if (size) *size = inflatedDataSize;
  return data;
}

uint8_t* ZipFile::readEncryptedToMemory(const FileStatSlim& fileStat, size_t* size, const bool trailingNullByte) {
  // The plaintext's size: the protection's, or when it does not know it, a first pass that counts.
  size_t plainSize = fileStat.uncompressedSize;
  if (!hasExactSize(fileStat)) {
    MemoryPrint counter(nullptr, 0);
    if (!streamEntry(fileStat, counter, 1024, nullptr)) return nullptr;
    plainSize = counter.written();
  }
  const size_t dataSize = plainSize + (trailingNullByte ? 1 : 0);
  if (dataSize < plainSize) return nullptr;
  auto* const data = static_cast<uint8_t*>(malloc(dataSize > 0 ? dataSize : 1));
  if (data == nullptr) {
    LOG_ERR("ZIP", "Failed to allocate memory for output buffer (%zu bytes)", dataSize);
    return nullptr;
  }
  MemoryPrint sink(data, plainSize);
  if (!streamEntry(fileStat, sink, 1024, nullptr) || sink.written() != plainSize) {
    LOG_ERR("ZIP", "Encrypted entry read %zu of %zu bytes", sink.written(), plainSize);
    free(data);
    return nullptr;
  }
  if (trailingNullByte) data[plainSize] = '\0';
  if (size) *size = plainSize;
  return data;
}

bool ZipFile::readFileToStream(const char* filename, Print& out, const size_t chunkSize, const bool* stop) {
  const ScopedOpenClose zip{*this};
  if (!zip) return false;

  FileStatSlim fileStat = {};
  if (!loadFileStatSlim(filename, &fileStat)) return false;
  return streamEntry(fileStat, out, chunkSize, stop);
}

bool ZipFile::streamEntry(const FileStatSlim& fileStat, Print& out, const size_t chunkSize, const bool* stop) {
  const ScopedOpenClose zip{*this};
  if (!zip || !encryptedLayoutReadable(fileStat)) return false;

  const long fileOffset = getDataOffset(fileStat);
  if (fileOffset < 0) return false;

  file.seek(fileOffset);
  const bool encrypted = isEncrypted(fileStat);
  EntryCipher cipher;
  if (encrypted && !cipher.begin(filePath, file)) return false;
  EntryCipher* const decrypt = encrypted ? &cipher : nullptr;
  // An encrypted entry's data past its IV, which begin() read: whole cipher blocks.
  const size_t dataSize = encrypted ? fileStat.compressedSize - CIPHER_BLOCK : fileStat.compressedSize;
  const auto inflatedDataSize = fileStat.uncompressedSize;
  // An estimated size only bounds the ring; the stream's own end is the entry's.
  const bool exactSize = hasExactSize(fileStat);
  const uint16_t method = plainMethod(fileStat);

  if (method == ZIP_METHOD_STORED) {
    // no deflation, just read content
    const auto buffer = static_cast<uint8_t*>(malloc(chunkSize));
    if (!buffer) {
      LOG_ERR("ZIP", "Failed to allocate memory for buffer");
      return false;
    }

    size_t remaining = encrypted ? dataSize : inflatedDataSize;
    size_t produced = 0;
    bool stopped = false;
    for (;;) {
      const int got = readEntryChunk(file, remaining, buffer, chunkSize, decrypt);
      if (got < 0) {
        LOG_ERR("ZIP", "Could not read more bytes");
        free(buffer);
        return false;
      }
      if (got == 0) break;

      const auto dataRead = static_cast<size_t>(got);
      if (out.write(buffer, dataRead) != dataRead) {
        LOG_ERR("ZIP", "Failed to write all output bytes to stream");
        free(buffer);
        return false;
      }
      produced += dataRead;
      if (stop && *stop) {
        stopped = true;
        break;
      }
    }

    free(buffer);
    if (encrypted && exactSize && !stopped && produced != static_cast<size_t>(inflatedDataSize)) {
      LOG_ERR("ZIP", "Decrypted size mismatch (expected %zu, got %zu)", static_cast<size_t>(inflatedDataSize),
              produced);
      return false;
    }
    return true;
  }

  if (method == ZIP_METHOD_DEFLATED) {
    auto* fileReadBuffer = static_cast<uint8_t*>(malloc(chunkSize));
    if (!fileReadBuffer) {
      LOG_ERR("ZIP", "Failed to allocate memory for zip file read buffer");
      return false;
    }

    auto* outputBuffer = static_cast<uint8_t*>(malloc(chunkSize));
    if (!outputBuffer) {
      LOG_ERR("ZIP", "Failed to allocate memory for output buffer");
      free(fileReadBuffer);
      return false;
    }

    ZipInflateCtx ctx;
    ctx.file = &file;
    ctx.fileRemaining = dataSize;
    ctx.readBuf = fileReadBuffer;
    ctx.readBufSize = chunkSize;
    ctx.cipher = decrypt;

    // Ring sized to the entry (≤32 KB) — frees up to ~29 KB during small-entry streams.
    if (!ctx.reader.init(true, static_cast<size_t>(inflatedDataSize))) {
      LOG_ERR("ZIP", "Failed to init inflate reader");
      free(outputBuffer);
      free(fileReadBuffer);
      return false;
    }
    ctx.reader.setReadCallback(zipReadCallback);

    bool success = false;
    size_t totalProduced = 0;

    while (true) {
      size_t produced;
      const InflateStatus status = ctx.reader.readAtMost(outputBuffer, chunkSize, &produced);

      totalProduced += produced;
      if (exactSize && totalProduced > static_cast<size_t>(inflatedDataSize)) {
        LOG_ERR("ZIP", "Decompressed size exceeds expected (%zu > %zu)", totalProduced,
                static_cast<size_t>(inflatedDataSize));
        break;
      }

      if (produced > 0) {
        if (out.write(outputBuffer, produced) != produced) {
          LOG_ERR("ZIP", "Failed to write all output bytes to stream");
          break;
        }
        if (stop && *stop) {
          success = true;
          break;
        }
      }

      if (status == InflateStatus::Done) {
        if (exactSize && totalProduced != static_cast<size_t>(inflatedDataSize)) {
          LOG_ERR("ZIP", "Decompressed size mismatch (expected %zu, got %zu)", static_cast<size_t>(inflatedDataSize),
                  totalProduced);
          break;
        }
        LOG_DBG("ZIP", "Decompressed %zu bytes into %zu bytes", dataSize, totalProduced);
        success = true;
        break;
      }

      if (status == InflateStatus::Error) {
        LOG_ERR("ZIP", "Decompression failed");
        break;
      }
      // InflateStatus::Ok: output buffer full, continue
    }

    free(outputBuffer);
    free(fileReadBuffer);
    return success;  // ctx.reader destructor frees the ring buffer
  }

  LOG_ERR("ZIP", "Unsupported compression method");
  return false;
}

size_t ZipFile::readBytesFromEntry(const char* filename, uint8_t* outBuf, const size_t maxBytes) {
  if (!outBuf || maxBytes == 0) return 0;

  const ScopedOpenClose zip{*this};
  if (!zip) return 0;

  FileStatSlim fileStat = {};
  if (!loadFileStatSlim(filename, &fileStat)) return 0;

  return readBytesFromStat(fileStat, outBuf, maxBytes);
}

size_t ZipFile::readBytesFromStat(const FileStatSlim& fileStat, uint8_t* outBuf, const size_t maxBytes,
                                  BuildArena* scratch) {
  if (!outBuf || maxBytes == 0) return 0;

  const ScopedOpenClose zip{*this};
  if (!zip || !encryptedLayoutReadable(fileStat)) return 0;

  const long fileOffset = getDataOffset(fileStat);
  if (fileOffset < 0) return 0;

  file.seek(fileOffset);
  const bool encrypted = isEncrypted(fileStat);
  EntryCipher cipher;
  if (encrypted && !cipher.begin(filePath, file)) return 0;
  EntryCipher* const decrypt = encrypted ? &cipher : nullptr;
  // An encrypted entry's data past its IV, which begin() read: whole cipher blocks.
  size_t dataRemaining = encrypted ? fileStat.compressedSize - CIPHER_BLOCK : fileStat.compressedSize;
  const size_t wantBytes = std::min(maxBytes, static_cast<size_t>(fileStat.uncompressedSize));
  const uint16_t method = plainMethod(fileStat);

  if (method == ZIP_METHOD_STORED) {
    if (encrypted) return readDecryptedPrefix(file, dataRemaining, cipher, outBuf, wantBytes);
    const int n = file.read(outBuf, wantBytes);
    return n > 0 ? static_cast<size_t>(n) : 0;
  }

  if (method == ZIP_METHOD_DEFLATED) {
    // Streaming inflate (32KB ring buffer) is the preferred path.  It can fail
    // if a 32KB ring buffer can't be allocated while another inflate is live
    // (e.g. reading image headers mid-XHTML stream).  In that case fall back to
    // one-shot inflate: read a bounded compressed chunk and decompress it all at
    // once without a ring buffer.
    constexpr size_t READ_BUF = 512;
    // The ring and read buffer from the caller's arena when it has room (the section build's lent
    // region: memory audit 2026-09, build inventory -- this probe and its caller's header buffer
    // were the build's heap peak, 8.7 KB inside one SAX chunk). A block of its own, released below
    // on every path, so the arena is left exactly as found.
    const size_t ringSize = InflateReader::ringSizeFor(wantBytes);
    BuildArena::Block scratchBlock;
    uint8_t* readBuf = nullptr;
    uint8_t* arenaRing = nullptr;
    if (scratch != nullptr && scratch->valid()) {
      scratchBlock = scratch->reserveBlock();
      readBuf = static_cast<uint8_t*>(scratch->alloc(READ_BUF));
      arenaRing = readBuf ? static_cast<uint8_t*>(scratch->alloc(ringSize)) : nullptr;
      if (arenaRing == nullptr) {
        scratch->release(scratchBlock);
        readBuf = nullptr;
      }
    }
    const bool inArena = arenaRing != nullptr;
    if (!inArena) readBuf = static_cast<uint8_t*>(malloc(READ_BUF));
    if (!readBuf) return 0;
    const auto releaseScratch = [&] {
      if (inArena) {
        scratch->release(scratchBlock);
      } else {
        free(readBuf);
      }
    };

    ZipInflateCtx ctx;
    ctx.file = &file;
    ctx.fileRemaining = dataRemaining;
    ctx.readBuf = readBuf;
    ctx.readBufSize = READ_BUF;
    ctx.cipher = decrypt;

    // Size the ring to what the caller actually wants, not to the 32 KB default.
    //
    // init(true) with no size means ringSizeFor(0) -> INFLATE_DICT_SIZE, a full 32 KB ring for
    // a call that typically reads a 4 KB image header. ringSizeFor's contract is "total output
    // <= ring size guarantees no back-reference can outrun the ring", and wantBytes IS the
    // total output here — the loop below stops at wantBytes — so a ring of that size is exactly
    // as correct and up to 8x smaller.
    //
    // Measured cost of the old behaviour (X4 spine 1, per-page heap trace): free 51088 -> 6996
    // and contig 42996 -> 4084 between two page emissions, recovering pages later. That is this
    // ring, taken and released per image resolve, mid-parse — the single worst contiguous dip
    // in a section build, and it lands exactly where a PNG decode would want its own 32 KB.
    if (inArena ? ctx.reader.initWithExternalRing(arenaRing, ringSize) : ctx.reader.init(true, wantBytes)) {
      ctx.reader.setReadCallback(zipReadCallback);

      size_t totalOut = 0;
      while (totalOut < wantBytes) {
        size_t produced;
        const size_t remaining = wantBytes - totalOut;
        const InflateStatus status = ctx.reader.readAtMost(outBuf + totalOut, remaining, &produced);
        totalOut += produced;
        if (status == InflateStatus::Done || status == InflateStatus::Error) break;
      }

      ctx.reader.deinit();  // drops the ring pointer before its arena block goes back
      releaseScratch();
      return totalOut;
    }

    // Streaming ring buffer unavailable — fall back to one-shot inflate.
    // Read a bounded compressed chunk (4× the desired output as a rough overhead
    // estimate, capped at the actual compressed size) and decompress in one shot.
    ctx.reader.deinit();
    releaseScratch();
    // Nothing was read above, so the data is all still to come. At least a cipher block, which is
    // the least an encrypted entry can be read in.
    const size_t compChunkSize = std::min(dataRemaining, std::max(wantBytes * 4, CIPHER_BLOCK));
    auto* compBuf = static_cast<uint8_t*>(malloc(compChunkSize));
    if (!compBuf) return 0;

    const int compRead = readEntryChunk(file, dataRemaining, compBuf, compChunkSize, decrypt);
    if (compRead <= 0) {
      free(compBuf);
      return 0;
    }

    InflateReader oneShot;
    oneShot.init(false);
    oneShot.setSource(compBuf, static_cast<size_t>(compRead));

    // One-shot read: decompress up to wantBytes; partial output is still useful
    // (e.g. a JPEG SOF marker within the first kHeaderBufSize bytes).
    size_t produced = 0;
    const InflateStatus status = oneShot.readAtMost(outBuf, wantBytes, &produced);
    free(compBuf);
    if (status == InflateStatus::Error && produced == 0) return 0;
    return produced;
  }

  return 0;
}

// ---------------------------------------------------------------------------
// ZipFile::EntryReader — resumable per-entry inflate
// ---------------------------------------------------------------------------

struct ZipFile::EntryReader::Impl {
  ZipFile& zf;
  size_t chunkSize;
  // Optional arena backing (see EntryReader ctor doc): readBuf + inflate ring
  // are carved from one block reserved at open(), released in reset().
  BuildArena* arena = nullptr;
  BuildArena::Block arenaBlock;

  uint16_t method = 0;  // ZIP_METHOD_STORED or ZIP_METHOD_DEFLATED: an encrypted entry's plaintext's
  bool encrypted = false;
  FsFile file;
  size_t inflatedSize_ = 0;
  size_t bytesProduced_ = 0;
  size_t outputCap_ = 0;  // 0 = the whole entry
  bool error_ = false;
  bool done_ = false;

  // Stored-entry tracking: the entry's bytes still in the archive (an encrypted one's cipher blocks).
  size_t storedRemaining = 0;
  // An encrypted STORED entry's decrypted bytes in readBuf not yet handed out: [plainAt, plainEnd).
  size_t plainAt = 0;
  size_t plainEnd = 0;

  // Deflated-entry state. ZipInflateCtx.reader must remain first (callback cast).
  ZipInflateCtx ctx = {};
  uint8_t* readBuf = nullptr;
  // Declared after ctx, which points at it: destroyed before it.
  EntryCipher cipher;

  explicit Impl(ZipFile& zf_, size_t chunkSize_, BuildArena* arena_) : zf(zf_), chunkSize(chunkSize_), arena(arena_) {}
  ~Impl() { reset(); }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void reset() {
    if (readBuf) {
      ctx.reader.deinit();  // external ring: deinit only clears state, no free
      if (!arena) free(readBuf);
      readBuf = nullptr;
    }
    if (arena && arenaBlock.valid()) {
      arena->release(arenaBlock);
    }
    ctx.file = nullptr;
    ctx.fileRemaining = 0;
    ctx.readBuf = nullptr;
    ctx.readBufSize = 0;
    ctx.cipher = nullptr;
    cipher.reset();
    if (file) file.close();
    inflatedSize_ = 0;
    bytesProduced_ = 0;
    outputCap_ = 0;
    storedRemaining = 0;
    plainAt = 0;
    plainEnd = 0;
    method = 0;
    encrypted = false;
    error_ = false;
    done_ = false;
  }

  // The read buffer: from the arena (its block reserved here, released in reset()) or the heap.
  bool allocReadBuf() {
    if (arena) arenaBlock = arena->reserveBlock();
    readBuf = arena ? static_cast<uint8_t*>(arena->alloc(chunkSize)) : static_cast<uint8_t*>(malloc(chunkSize));
    if (readBuf) return true;
    LOG_ERR("ZIP", "EntryReader::open: OOM allocating read buffer");
    if (arena && arenaBlock.valid()) arena->release(arenaBlock);
    return false;
  }
};

// Nothrow: Impl carries the inflater's decode trees (~1.3 KB), and callers construct the reader
// with new (std::nothrow) / makeUniqueNoThrow precisely so a low heap fails the read rather than
// aborting the device -- a throwing allocation in here would undo that. Without it every call
// below fails like a missing entry.
ZipFile::EntryReader::EntryReader(ZipFile& zf, const size_t chunkSize, BuildArena* arena)
    : impl_(makeUniqueNoThrow<Impl>(zf, chunkSize, arena)) {
  if (!impl_) {
    LOG_ERR("ZIP", "EntryReader: out of memory for the reader state");
  }
}

ZipFile::EntryReader::~EntryReader() = default;
ZipFile::EntryReader::EntryReader(EntryReader&&) noexcept = default;
ZipFile::EntryReader& ZipFile::EntryReader::operator=(EntryReader&&) noexcept = default;

bool ZipFile::EntryReader::open(const char* filename) {
  if (!impl_) return false;
  FileStatSlim fileStat = {};
  if (!impl_->zf.loadFileStatSlim(filename, &fileStat)) {
    LOG_ERR("ZIP", "EntryReader::open: entry not found: %s", filename);
    return false;
  }
  return open(fileStat);
}

bool ZipFile::EntryReader::open(const FileStatSlim& fileStat) { return open(fileStat, 0); }

bool ZipFile::EntryReader::open(const FileStatSlim& fileStat, const size_t outputCap) {
  if (!impl_) return false;
  impl_->reset();
  if (!encryptedLayoutReadable(fileStat)) return false;
  impl_->outputCap_ = outputCap;
  // What the ring must cover: the whole entry, or only the prefix the caller will read.
  const size_t expectedOutput =
      outputCap == 0 ? fileStat.uncompressedSize : std::min<size_t>(fileStat.uncompressedSize, outputCap);

  const long dataOffset = impl_->zf.getDataOffset(fileStat);
  if (dataOffset < 0) {
    LOG_ERR("ZIP", "EntryReader::open: bad data offset (localHeaderOffset=%lu)",
            static_cast<unsigned long>(fileStat.localHeaderOffset));
    return false;
  }

  impl_->inflatedSize_ = fileStat.uncompressedSize;
  impl_->method = plainMethod(fileStat);
  impl_->encrypted = isEncrypted(fileStat);

  if (!Storage.openFileForRead("ZIP", impl_->zf.filePath, impl_->file)) {
    LOG_ERR("ZIP", "EntryReader::open: failed to open zip file");
    return false;
  }
  impl_->file.seek(static_cast<size_t>(dataOffset));
  // An encrypted entry's data past its IV, which begin() reads: whole cipher blocks.
  size_t dataSize = fileStat.compressedSize;
  if (impl_->encrypted) {
    if (!impl_->cipher.begin(impl_->zf.filePath, impl_->file)) {
      impl_->reset();
      return false;
    }
    dataSize -= CIPHER_BLOCK;
  }

  if (impl_->method == ZIP_METHOD_STORED) {
    if (!impl_->encrypted) {
      impl_->storedRemaining = fileStat.uncompressedSize;
      return true;
    }
    // Decrypted a buffer at a time, which step() hands out in pieces of any size.
    impl_->storedRemaining = dataSize;
    if (!impl_->allocReadBuf()) {
      impl_->reset();
      return false;
    }
    return true;
  }

  if (impl_->method == ZIP_METHOD_DEFLATED) {
    if (!impl_->allocReadBuf()) {
      impl_->reset();
      return false;
    }
    impl_->ctx.file = &impl_->file;
    impl_->ctx.fileRemaining = dataSize;
    impl_->ctx.readBuf = impl_->readBuf;
    impl_->ctx.readBufSize = impl_->chunkSize;
    impl_->ctx.cipher = impl_->encrypted ? &impl_->cipher : nullptr;
    // Ring sized to the entry (≤32 KB): small chapters cost a small ring, which is what
    // makes holding the reader across background-build slices affordable.
    bool ringOk;
    if (impl_->arena) {
      const size_t ringSize = InflateReader::ringSizeFor(expectedOutput);
      auto* ring = static_cast<uint8_t*>(impl_->arena->alloc(ringSize));
      ringOk = ring && impl_->ctx.reader.initWithExternalRing(ring, ringSize);
    } else {
      ringOk = impl_->ctx.reader.init(true, expectedOutput);
    }
    if (!ringOk) {
      LOG_ERR("ZIP", "EntryReader::open: OOM initialising inflate ring buffer");
      impl_->reset();
      return false;
    }
    impl_->ctx.reader.setReadCallback(zipReadCallback);
    return true;
  }

  LOG_ERR("ZIP", "EntryReader::open: unsupported compression method %u", fileStat.method);
  impl_->reset();
  return false;
}

bool ZipFile::EntryReader::step(uint8_t* out, size_t cap, size_t* produced, bool* done) {
  *produced = 0;
  *done = false;

  if (!impl_) return false;
  if (impl_->done_) {
    *done = true;
    return true;
  }
  if (impl_->error_) return false;

  // Past the cap the ring no longer guarantees correct output, so the entry ends here.
  if (impl_->outputCap_ != 0) {
    const size_t remaining = impl_->outputCap_ - std::min(impl_->outputCap_, impl_->bytesProduced_);
    if (remaining == 0) {
      impl_->done_ = true;
      *done = true;
      return true;
    }
    if (cap > remaining) cap = remaining;
  }

  if (impl_->method == ZIP_METHOD_STORED && impl_->encrypted) {
    if (impl_->plainAt == impl_->plainEnd) {
      const int got =
          readEntryChunk(impl_->file, impl_->storedRemaining, impl_->readBuf, impl_->chunkSize, &impl_->cipher);
      if (got < 0) {
        LOG_ERR("ZIP", "EntryReader::step: encrypted read error");
        impl_->error_ = true;
        return false;
      }
      impl_->plainAt = 0;
      impl_->plainEnd = static_cast<size_t>(got);
    }
    const size_t n = std::min(cap, impl_->plainEnd - impl_->plainAt);
    memcpy(out, impl_->readBuf + impl_->plainAt, n);
    impl_->plainAt += n;
    impl_->bytesProduced_ += n;
    *produced = n;
    if ((impl_->storedRemaining == 0 && impl_->plainAt == impl_->plainEnd) ||
        (impl_->outputCap_ != 0 && impl_->bytesProduced_ >= impl_->outputCap_)) {
      impl_->done_ = true;
      *done = true;
    }
    return true;
  }

  if (impl_->method == ZIP_METHOD_STORED) {
    if (impl_->storedRemaining == 0) {
      impl_->done_ = true;
      *done = true;
      return true;
    }
    const size_t toRead = cap < impl_->storedRemaining ? cap : impl_->storedRemaining;
    const int n = impl_->file.read(out, toRead);
    if (n <= 0) {
      LOG_ERR("ZIP", "EntryReader::step: stored read error");
      impl_->error_ = true;
      return false;
    }
    impl_->storedRemaining -= static_cast<size_t>(n);
    impl_->bytesProduced_ += static_cast<size_t>(n);
    *produced = static_cast<size_t>(n);
    if (impl_->storedRemaining == 0 || (impl_->outputCap_ != 0 && impl_->bytesProduced_ >= impl_->outputCap_)) {
      impl_->done_ = true;
      *done = true;
    }
    return true;
  }

  if (impl_->method == ZIP_METHOD_DEFLATED) {
    size_t p = 0;
    const InflateStatus status = impl_->ctx.reader.readAtMost(out, cap, &p);
    impl_->bytesProduced_ += p;
    *produced = p;
    if (status == InflateStatus::Done || (impl_->outputCap_ != 0 && impl_->bytesProduced_ >= impl_->outputCap_)) {
      impl_->done_ = true;
      *done = true;
      return true;
    }
    if (status == InflateStatus::Error) {
      LOG_ERR("ZIP", "EntryReader::step: inflate error");
      impl_->error_ = true;
      return false;
    }
    return true;
  }

  impl_->error_ = true;
  return false;
}

void ZipFile::EntryReader::close() {
  if (impl_) impl_->reset();
}
bool ZipFile::EntryReader::isOpen() const { return impl_ && static_cast<bool>(impl_->file); }
size_t ZipFile::EntryReader::inflatedSize() const { return impl_ ? impl_->inflatedSize_ : 0; }
size_t ZipFile::EntryReader::bytesProduced() const { return impl_ ? impl_->bytesProduced_ : 0; }
