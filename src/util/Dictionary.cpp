#include "Dictionary.h"

#include <Arduino.h>
#include <Logging.h>
#include <Memory.h>
#include <Utf8.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>

#include "DictZip.h"
#include "DictionaryPunctuation.h"
#include "DictionaryRegistry.h"
#include "StringUtils.h"

namespace {

// Slack required above a definition buffer before we commit to reading it, so a
// request that would only just fit is refused rather than left to abort mid-read.
constexpr uint32_t DEFINITION_HEAP_HEADROOM_BYTES = 8 * 1024;

// Sampled-offset sidecar header, shared by the .qidx (over .idx) and .sidx
// (over .syn) sidecars: magic, version, sample interval, sample count, the
// source file size the sidecar was built from (staleness check), and the total
// entry count (bounds-checks the ordinal lookups a .syn hit resolves through).
constexpr uint32_t QIDX_MAGIC = 0x58444951;  // "QIDX" little-endian
constexpr uint32_t SIDX_MAGIC = 0x58444953;  // "SIDX" little-endian
constexpr uint32_t SIDECAR_VERSION = 2;      // bumped from 1: added entryCount
constexpr size_t SIDECAR_HEADER_BYTES = 6 * sizeof(uint32_t);

struct SidecarHeader {
  uint32_t sampleCount = 0;
  uint32_t sourceFileSize = 0;
  uint32_t entryCount = 0;
  bool valid = false;
};

SidecarHeader readSidecarHeader(HalFile& file, uint32_t magic, uint32_t sampleInterval) {
  SidecarHeader header;
  uint32_t raw[6];
  if (!file.seekSet(0) || file.read(raw, sizeof(raw)) != static_cast<int>(sizeof(raw))) return header;
  if (raw[0] != magic || raw[1] != SIDECAR_VERSION || raw[2] != sampleInterval) return header;
  header.sampleCount = raw[3];
  header.sourceFileSize = raw[4];
  header.entryCount = raw[5];
  header.valid = true;
  return header;
}

bool readSampleOffset(HalFile& file, uint32_t sampleIndex, uint32_t* out) {
  if (!file.seekSet(SIDECAR_HEADER_BYTES + static_cast<size_t>(sampleIndex) * sizeof(uint32_t))) return false;
  return file.read(out, sizeof(*out)) == static_cast<int>(sizeof(*out));
}

uint32_t readBe32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

// The .dict location an .idx entry's suffix (BE32 offset, BE32 size) names.
DictLocation idxEntryLocation(const uint8_t* suffix) {
  DictLocation location;
  location.offset = readBe32(suffix);
  location.size = readBe32(suffix + 4);
  location.found = true;
  return location;
}

// Word characters for cleaning: ASCII alphanumerics plus any UTF-8
// continuation/lead byte, so accented words keep their edges.
bool isWordByte(unsigned char c) { return c >= 0x80 || std::isalnum(c) != 0; }

// Byte length of the strippable non-ASCII codepoint that starts at b[i] and
// ends at or before b[end], or 0 when there is none there. b is NUL-terminated.
size_t edgePunctuationLen(const unsigned char* b, size_t i, size_t end) {
  if (b[i] < 0x80) return 0;
  const unsigned char* p = b + i;
  const uint32_t cp = utf8NextCodepoint(&p);
  const auto len = static_cast<size_t>(p - (b + i));
  if (i + len > end) return 0;
  return isDictionaryEdgePunctuation(cp) ? len : 0;
}

// Headwords equal under asciiCaseCmp sit in one contiguous run, ordered among
// themselves by StarDict's strcmp tiebreak -- which puts "Husk" (a surname)
// ahead of "husk", since uppercase sorts first in ASCII. Taking the first of
// the run answered a lookup of "husk" with the proper noun. So the scan keeps
// the first entry of the run as a fallback (a query for "paris" against a
// dictionary holding only "Paris") but moves on to the entry spelled exactly
// like the target when the run has one. True when `word` becomes the pick;
// `exact` tells the caller the run needs no further scanning. Shared by the
// .idx and .syn scans, which have the same runs.
//
// Ported from crosspoint-reader PR #3480 (Lennon Anderson, @YurBoiRene); the
// same fix is PR #3436 (@PrashikshitSaini). Upstream fixed the .idx scan only.
bool takesRunEntry(const char* word, const char* target, bool havePick, bool& exact) {
  exact = strcmp(word, target) == 0;
  return exact || !havePick;
}

// Facts read from the .ifo at open time.
struct IfoFacts {
  bool offsets64 = false;        // idxoffsetbits=64 (unsupported)
  bool htmlDefinitions = false;  // sametypesequence=h (definitions are HTML)
  bool fixedTypes = false;       // sametypesequence has a value
  bool inlineTypes = false;      // a readable .ifo without it: entries name their own types
};

// One line of the .ifo, `length` bytes with room for a NUL after them: a key only when it opens the
// line, so a description that names one does not set it.
void readIfoLine(IfoFacts& facts, char* const line, size_t length) {
  while (length > 0 && (line[length - 1] == '\r' || line[length - 1] == ' ')) length--;
  line[length] = '\0';
  char* const eq = strchr(line, '=');
  if (!eq) return;
  char* keyEnd = eq;
  while (keyEnd > line && keyEnd[-1] == ' ') keyEnd--;
  *keyEnd = '\0';
  const char* value = eq + 1;
  while (*value == ' ') value++;
  if (strcmp(line, "idxoffsetbits") == 0) {
    facts.offsets64 = strtol(value, nullptr, 10) == 64;
  } else if (strcmp(line, "sametypesequence") == 0) {
    // Only the single-field sequence "h" is treated as HTML; multi-type
    // entries keep the plain-text viewing path.
    facts.htmlDefinitions = strcmp(value, "h") == 0;
    facts.fixedTypes = *value != '\0';
  }
}

// All of it, a line at a time: a key may follow a description of any length. The keys wanted are
// short, so the rest of a long line is dropped.
IfoFacts readIfoFacts(const std::string& ifoPath) {
  IfoFacts facts;
  HalFile ifo;
  if (!Storage.openFileForRead("DICT", ifoPath, ifo)) return facts;
  char chunk[128];
  char line[65];
  size_t length = 0;
  bool anyBytes = false;
  for (;;) {
    const int n = ifo.read(chunk, sizeof(chunk));
    if (n < 0) return IfoFacts{};
    if (n == 0) break;
    anyBytes = true;
    for (int i = 0; i < n; i++) {
      if (chunk[i] == '\n') {
        readIfoLine(facts, line, length);
        length = 0;
      } else if (length < sizeof(line) - 1) {
        line[length++] = chunk[i];
      }
    }
  }
  readIfoLine(facts, line, length);  // a last line with no line end
  facts.inlineTypes = anyBytes && !facts.fixedTypes;
  return facts;
}

// Walks the fields of an entry that names its own types, as StarDict's format has them: a type
// letter, then for a lowercase one text up to a NUL, for an uppercase one a BE32 size and that much
// binary data. onText(type, offset, length) is called for each text. `cut` says the entry was cut
// at the definition cap, so its last field may have no end. False when it is not such an entry.
template <typename OnText>
bool walkInlineFields(const char* const entry, const uint32_t size, const bool cut, OnText onText) {
  uint32_t at = 0;
  while (at < size) {
    const char type = entry[at++];
    if (type >= 'A' && type <= 'Z') {
      if (size - at < sizeof(uint32_t)) return cut;
      const uint32_t bytes = readBe32(reinterpret_cast<const uint8_t*>(entry + at));
      at += sizeof(uint32_t);
      if (bytes > size - at) return cut;
      at += bytes;
    } else if (type >= 'a' && type <= 'z') {
      const auto* const end = static_cast<const char*>(memchr(entry + at, '\0', size - at));
      if (!end && !cut) return false;
      const uint32_t length = end ? static_cast<uint32_t>(end - (entry + at)) : size - at;
      onText(type, at, length);
      at += length + (end ? 1 : 0);
    } else {
      return false;
    }
  }
  return true;
}

// Takes an entry's fields down to their text, in place: every text field on a line of its own,
// binary data left out. A field gives up its type byte and its NUL and gets at most one line end
// back, so the text only ever moves down and no second buffer is needed. Returns the bytes left, 0
// when the entry holds no text. An entry that does not parse all the way is left as it is, because
// a converter that drops the key from a dictionary of bare text would otherwise cost every
// definition its first letter. `html` is true when the text is all of type h: as for a fixed
// sequence, several types take the plain path.
//
// Ported from crosspoint-reader PR #4270 (Uri Tauber). Theirs refuses an entry that does not parse,
// and turns text fields into escaped HTML in a second buffer as large as the definition.
uint32_t decodeInlineEntry(char* const entry, const uint32_t size, const bool cut, bool& html) {
  bool anyText = false;
  bool allHtml = true;
  const bool parsed = walkInlineFields(entry, size, cut, [&](const char type, uint32_t, const uint32_t length) {
    if (length == 0) return;
    anyText = true;
    allHtml = allHtml && type == 'h';
  });
  html = parsed && anyText && allHtml;
  if (!parsed) return size;
  if (!anyText) return 0;

  uint32_t written = 0;
  walkInlineFields(entry, size, cut, [&](char, const uint32_t at, const uint32_t length) {
    if (length == 0) return;
    if (written > 0) entry[written++] = '\n';
    memmove(entry + written, entry + at, length);
    written += length;
  });
  return written;
}

// The vowel marks a lookup may do without: Hebrew points and cantillation (niqqud, te'amim, the Judeo-Spanish varika)
// and the Arabic short vowels (fathatan to kasra, sukun, the superscript alef). Not shaddah (U+0651), maddah (U+0653)
// or hamza (U+0654, U+0655): those change the word. From crosspoint-reader PR #4396 by Uri Tauber, and CrossInk
// cd40105b by Julia Nguyen, whose set this is.
bool isLookupVowelMark(const uint32_t cp) {
  const bool hebrew = (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF || (cp >= 0x05C1 && cp <= 0x05C2) ||
                      (cp >= 0x05C4 && cp <= 0x05C5) || (cp >= 0x05C7 && cp <= 0x05C9) || cp == 0xFB1E;
  return hebrew || (cp >= 0x064B && cp <= 0x0650) || cp == 0x0652 || cp == 0x0670;
}

// `word` without its vowel marks, or "" when it has none: a word without them costs no allocation.
std::string withoutVowelMarks(const std::string& word) {
  const auto* const begin = reinterpret_cast<const unsigned char*>(word.c_str());
  const auto* cursor = begin;
  std::string stripped;
  bool changed = false;
  while (*cursor) {
    const auto* const start = cursor;
    const uint32_t cp = utf8NextCodepoint(&cursor);
    if (isLookupVowelMark(cp)) {
      if (!changed) {
        stripped.reserve(word.size());
        stripped.assign(word.data(), static_cast<size_t>(start - begin));
        changed = true;
      }
    } else if (changed) {
      stripped.append(reinterpret_cast<const char*>(start), static_cast<size_t>(cursor - start));
    }
  }
  return stripped;
}

}  // namespace

// --- ScanReader -------------------------------------------------------------

void Dictionary::ScanReader::attach(HalFile* f, uint8_t* b, uint32_t size) {
  file = f;
  buf = b;
  fileSize = size;
  chunkStart = 0;
  filled = 0;
  cursor = 0;
  posDirty = true;
  refills = 0;
}

void Dictionary::ScanReader::forget() {
  chunkStart += static_cast<uint32_t>(cursor);
  filled = 0;
  cursor = 0;
  posDirty = true;
}

bool Dictionary::ScanReader::seekSet(uint32_t offset) {
  if (!file || offset > fileSize) return false;
  // Stay inside the buffer when the target is already resident — the bisect's
  // final bound reads and locate()'s seek to the window start often land here.
  if (filled > 0 && offset >= chunkStart && offset < chunkStart + static_cast<uint32_t>(filled)) {
    cursor = static_cast<int>(offset - chunkStart);
    return true;
  }
  chunkStart = offset;
  filled = 0;
  cursor = 0;
  posDirty = true;
  return true;
}

bool Dictionary::ScanReader::refill() {
  if (!file || !buf) return false;
  const uint32_t nextOff = chunkStart + static_cast<uint32_t>(filled);
  if (nextOff >= fileSize) return false;
  // The handle is ours alone, so after a read its position is already nextOff;
  // only an explicit seekSet() makes a seek necessary.
  if (posDirty && !file->seekSet(nextOff)) return false;
  refills++;
  const int n = file->read(buf, SCAN_BUF_BYTES);
  if (n <= 0) {
    posDirty = true;
    return false;
  }
  chunkStart = nextOff;
  filled = n;
  cursor = 0;
  posDirty = false;
  return true;
}

int Dictionary::ScanReader::readWord(char* out, size_t outSize) {
  if (!out || outSize == 0) return -1;
  size_t written = 0;
  for (;;) {
    if (cursor >= filled && !refill()) {
      // EOF or IO error, and a word left unterminated by the end of the file is
      // a truncated index -- reported the same way, because the caller's only
      // sensible response to either is to stop scanning.
      return -1;
    }
    const uint8_t* start = buf + cursor;
    const size_t avail = static_cast<size_t>(filled - cursor);
    const auto* nul = static_cast<const uint8_t*>(memchr(start, 0, avail));
    const size_t take = nul ? static_cast<size_t>(nul - start) : avail;
    if (written < outSize - 1) {
      const size_t copy = std::min(take, outSize - 1 - written);
      memcpy(out + written, start, copy);
      written += copy;
    }
    cursor += static_cast<int>(take);
    if (nul) {
      cursor++;  // step over the NUL so the stream stays in sync
      out[written] = '\0';
      return static_cast<int>(written);
    }
  }
}

bool Dictionary::ScanReader::readBytes(void* dst, size_t n) {
  auto* p = static_cast<uint8_t*>(dst);
  while (n > 0) {
    if (cursor >= filled && !refill()) return false;
    const size_t take = std::min(n, static_cast<size_t>(filled - cursor));
    memcpy(p, buf + cursor, take);
    p += take;
    cursor += static_cast<int>(take);
    n -= take;
  }
  return true;
}

// --- Dictionary -------------------------------------------------------------

bool Dictionary::open(const char* folderName) {
  basePath.clear();
  hasSyn = false;
  htmlDefinitions = false;
  inlineTypes = false;
  std::string resolved;
  if (!DictionaryRegistry::resolveBasePath(folderName, resolved)) {
    LOG_ERR("DICT", "No dictionary found in folder '%s'", folderName ? folderName : "");
    return false;
  }

  if (!Storage.exists((resolved + ".idx").c_str())) {
    LOG_ERR("DICT", "%s.idx missing (compressed .idx.gz is not supported)", resolved.c_str());
    return false;
  }
  hasPlainDict = Storage.exists((resolved + ".dict").c_str());
  if (!hasPlainDict && !Storage.exists((resolved + ".dict.dz").c_str())) {
    LOG_ERR("DICT", "%s has no .dict or .dict.dz", resolved.c_str());
    return false;
  }
  const IfoFacts ifo = readIfoFacts(resolved + ".ifo");
  if (ifo.offsets64) {
    LOG_ERR("DICT", "%s uses 64-bit index offsets (unsupported)", resolved.c_str());
    return false;
  }
  hasSyn = Storage.exists((resolved + ".syn").c_str());
  htmlDefinitions = ifo.htmlDefinitions;
  inlineTypes = ifo.inlineTypes;

  // A previously open dictionary's cached chunk table describes a different
  // file; the buffers themselves are content-free and stay.
  dzScratch.release();

  basePath = std::move(resolved);
  pathScratch.reserve(basePath.size() + LONGEST_SUFFIX_LEN);
  return true;
}

void Dictionary::releaseCaches() {
  scanBuf.reset();
  dzScratch.release();
}

bool Dictionary::useInflateArena(BuildArena* const arena) {
  dzScratch.release();
  inflateArena = nullptr;
  if (!arena || !isCompressed()) return false;
  // Bound now rather than at the first hit, so that an arena too small says so before the lookup starts.
  if (!dzScratch.ensure(*arena, buildPath(".dict.dz"))) return false;
  inflateArena = arena;
  return true;
}

bool Dictionary::ensureInflateScratch() {
  return inflateArena ? dzScratch.ensure(*inflateArena, buildPath(".dict.dz")) : dzScratch.ensure();
}

bool Dictionary::ensureScanBuffers() {
  if (scanBuf) return true;
  scanBuf = makeUniqueNoThrow<ScanBuffers>();
  if (!scanBuf) {
    LOG_ERR("DICT", "OOM: %u byte scan buffers", static_cast<unsigned>(sizeof(ScanBuffers)));
    return false;
  }
  return true;
}

const char* Dictionary::buildPath(const char* suffix) {
  pathScratch.assign(basePath).append(suffix);
  return pathScratch.c_str();
}

// A sidecar is stale when it is missing, unreadable, the wrong version, or built
// from a different source size. Missing source returns false (not stale): the
// dictionary is unusable without its .idx, and a vanished .syn degrades to no
// synonyms — neither is fixable by re-indexing here. This is the same rule
// openSession() applies to .qidx (a successful build always writes at least
// entry 0, so sampleCount == 0 means absent, stale or corrupt), expressed over a
// path so it can cover the .syn/.sidx pair too.
bool Dictionary::sidecarIsStale(const std::string& sourcePath, const std::string& sidecarPath, uint32_t magic) {
  HalFile src;
  if (!Storage.openFileForRead("DICT", sourcePath, src)) return false;
  const uint32_t srcSize = static_cast<uint32_t>(src.fileSize());

  HalFile sidecar;
  if (!Storage.openFileForRead("DICT", sidecarPath, sidecar)) return true;
  const SidecarHeader header = readSidecarHeader(sidecar, magic, SAMPLE_INTERVAL);
  return !header.valid || header.sourceFileSize != srcSize;
}

bool Dictionary::needsIndex() {
  if (!isOpen()) return false;
  if (sidecarIsStale(basePath + ".idx", basePath + ".qidx", QIDX_MAGIC)) return true;
  return hasSyn && sidecarIsStale(basePath + ".syn", basePath + ".sidx", SIDX_MAGIC);
}

bool Dictionary::buildIndex(void (*yieldFn)(void*), void* ctx, IndexResult* outResult) {
  const auto fail = [outResult](IndexResult r) {
    if (outResult) *outResult = r;
    return false;
  };
  if (outResult) *outResult = IndexResult::Ok;
  if (!isOpen()) return fail(IndexResult::ReadError);

  // The .idx sidecar is mandatory — lookups binary-search it. Rebuild only when
  // stale so a .syn-only change doesn't force a needless rescan of the (much
  // larger) .idx, and vice versa.
  if (sidecarIsStale(basePath + ".idx", basePath + ".qidx", QIDX_MAGIC) &&
      !buildSidecar(basePath + ".idx", basePath + ".qidx", QIDX_MAGIC, 8, yieldFn, ctx, outResult)) {
    return false;
  }

  // The synonym sidecar is best-effort: a failure here (e.g. transient OOM)
  // leaves synonym lookups disabled but the dictionary otherwise usable, so it
  // does not fail the build or overwrite *outResult. hasSyn is left alone — it
  // means "a .syn file exists", so needsIndex() keeps reporting the sidecar
  // stale and a later build retries. openSynonyms() is what declines the
  // synonym path while the sidecar is unusable.
  if (hasSyn && sidecarIsStale(basePath + ".syn", basePath + ".sidx", SIDX_MAGIC) &&
      !buildSidecar(basePath + ".syn", basePath + ".sidx", SIDX_MAGIC, 4, yieldFn, ctx, nullptr)) {
    LOG_ERR("DICT", "Synonym index build failed; synonyms disabled for %s", basePath.c_str());
  }
  return true;
}

bool Dictionary::buildSidecar(const std::string& sourcePath, const std::string& sidecarPath, uint32_t magic,
                              uint32_t suffixBytes, void (*yieldFn)(void*), void* ctx, IndexResult* outResult) {
  const auto fail = [outResult](IndexResult r) {
    if (outResult) *outResult = r;
    return false;
  };

  HalFile src;
  if (!Storage.openFileForRead("DICT", sourcePath, src)) return fail(IndexResult::ReadError);
  const uint32_t srcSize = static_cast<uint32_t>(src.fileSize());

  constexpr size_t CHUNK_BYTES = 4096;
  auto buf = makeUniqueNoThrow<uint8_t[]>(CHUNK_BYTES);
  if (!buf) {
    LOG_ERR("DICT", "OOM: %u byte index scan buffer", static_cast<unsigned>(CHUNK_BYTES));
    return fail(IndexResult::LowMemory);
  }

  // Stream each sample offset straight to the sidecar instead of accumulating
  // them in RAM: a large source would otherwise cost tens of KB of vector heap,
  // and vector growth aborts on OOM under -fno-exceptions. The header slot is
  // zero-filled until the scan succeeds, so an interrupted build leaves a file
  // readSidecarHeader rejects (magic mismatch) and needsIndex() triggers a rebuild.
  HalFile out;
  if (!Storage.openFileForWrite("DICT", sidecarPath, out)) return fail(IndexResult::ReadError);
  const auto writeU32 = [&out](uint32_t v) { return out.write(&v, sizeof(v)) == sizeof(v); };
  const uint32_t placeholder[6] = {};
  bool ok = out.write(placeholder, sizeof(placeholder)) == sizeof(placeholder);
  uint32_t sampleCount = 0;
  if (ok) {
    ok = writeU32(0);  // entry 0 always starts at byte 0
    sampleCount = 1;
  }

  [[maybe_unused]] const unsigned long startMs = millis();  // only read by the LOG_INF below
  uint32_t entryCount = 0;
  uint32_t pos = 0;
  uint32_t suffixLeft = 0;  // 0 while scanning a word, else suffix bytes remaining
  uint32_t sinceYield = 0;
  while (ok && pos < srcSize) {
    const int n = src.read(buf.get(), CHUNK_BYTES);
    if (n <= 0) {
      LOG_ERR("DICT", "Index scan read failed at %lu", static_cast<unsigned long>(pos));
      ok = false;
      break;
    }
    for (int i = 0; ok && i < n; i++) {
      if (suffixLeft == 0) {
        if (buf[i] == 0) suffixLeft = suffixBytes;
      } else if (--suffixLeft == 0) {
        entryCount++;
        const uint32_t nextEntryStart = pos + i + 1;
        if (entryCount % SAMPLE_INTERVAL == 0 && nextEntryStart < srcSize) {
          ok = writeU32(nextEntryStart);
          sampleCount++;
        }
      }
    }
    pos += n;
    sinceYield += n;
    if (yieldFn && sinceYield >= 64 * 1024) {
      sinceYield = 0;
      yieldFn(ctx);
    }
  }

  if (ok) {
    // Backpatch the now-valid header over the placeholder.
    const uint32_t header[6] = {magic, SIDECAR_VERSION, SAMPLE_INTERVAL, sampleCount, srcSize, entryCount};
    ok = out.seekSet(0) && out.write(header, sizeof(header)) == sizeof(header);
  }
  if (!ok) {
    LOG_ERR("DICT", "Index build failed, removing %s", sidecarPath.c_str());
    out.close();  // close before remove of the same path
    Storage.remove(sidecarPath.c_str());
    return fail(IndexResult::ReadError);
  }

  LOG_INF("DICT", "Indexed %lu entries (%lu samples) from %s in %lu ms", static_cast<unsigned long>(entryCount),
          static_cast<unsigned long>(sampleCount), sourcePath.c_str(), millis() - startMs);
  return true;
}

bool Dictionary::openSession(LookupSession& session) {
  if (!isOpen() || !ensureScanBuffers()) return false;

  if (!Storage.openFileForRead("DICT", buildPath(".idx"), session.idx)) return false;
  session.idxSize = static_cast<uint32_t>(session.idx.fileSize());
  session.idxScan.attach(&session.idx, scanBuf->idx, session.idxSize);

  // The sidecar is optional and its header only has to be validated once per
  // lookup; without a usable one locate() scans from byte 0.
  if (Storage.openFileForRead("DICT", buildPath(".qidx"), session.qidx)) {
    const SidecarHeader header = readSidecarHeader(session.qidx, QIDX_MAGIC, SAMPLE_INTERVAL);
    if (header.valid && header.sourceFileSize == session.idxSize) {
      session.sampleCount = header.sampleCount;
      session.entryCount = header.entryCount;
    }
  }
  return true;
}

bool Dictionary::openSynonyms(LookupSession& session) {
  if (session.synOpened) return session.synSize > 0;
  session.synOpened = true;
  if (!hasSyn) return false;

  if (!Storage.openFileForRead("DICT", buildPath(".syn"), session.syn)) {
    // A .syn exists but won't open: the synonym probe never reached a verdict, so
    // flag it the way openSession() flags an unopenable .idx rather than let
    // lookup() report a genuine miss for a word the .syn does carry.
    session.synFailed = true;
    return false;
  }
  session.synSize = static_cast<uint32_t>(session.syn.fileSize());
  session.synScan.attach(&session.syn, scanBuf->syn, session.synSize);

  if (Storage.openFileForRead("DICT", buildPath(".sidx"), session.sidx)) {
    const SidecarHeader header = readSidecarHeader(session.sidx, SIDX_MAGIC, SAMPLE_INTERVAL);
    if (header.valid && header.sourceFileSize == session.synSize) session.synSampleCount = header.sampleCount;
  }

  // Unlike .qidx, whose absence only costs locate() a bounded-cost scan of an
  // already-open file, an unusable .sidx would make every miss read the whole
  // .syn under the storage mutex. Decline the synonym path instead and release
  // both handles; needsIndex() still reports .sidx stale, so the next index pass
  // rebuilds it.
  if (session.synSampleCount == 0) {
    LOG_ERR("DICT", "Synonym index unusable for %s; synonyms skipped", basePath.c_str());
    session.synFailed = true;
    session.synSize = 0;
    session.sidx.close();
    session.syn.close();
    return false;
  }
  return true;
}

// Shared by locate() (.qidx over .idx) and locateSynonym() (.sidx over .syn):
// both sidecars have the same layout and both sources are sorted word-first, so
// the descent is identical and only the file pair differs.
uint32_t Dictionary::bisectSamples(HalFile& sidecar, ScanReader& source, uint32_t sampleCount, const char* target,
                                   SampleWindow* window, const bool strictlyBelow, uint32_t* sampleOut) {
  uint32_t startByte = 0;
  if (sampleOut) *sampleOut = 0;
  if (sampleCount == 0) return startByte;  // no usable sidecar: scan from the start
  if (strictlyBelow) window = nullptr;

  // The window a previous descent resolved still answers this target when the
  // target sorts inside it — which is the common case for the stem variants that
  // follow the exact-match probe.
  if (window && window->valid && StringUtils::asciiCaseCmp(window->low.c_str(), target) <= 0 &&
      (!window->hasHigh || StringUtils::asciiCaseCmp(window->high.c_str(), target) > 0)) {
    return window->startByte;
  }
  if (window) window->valid = false;

  uint32_t lo = 0;
  uint32_t hi = sampleCount - 1;
  bool descentOk = true;
  while (lo < hi) {
    const uint32_t mid = (lo + hi + 1) / 2;
    uint32_t offset = 0;
    if (!readSample(sidecar, mid, &offset) || !source.seekSet(offset) ||
        source.readWord(wordBuf, sizeof(wordBuf)) < 0) {
      lo = 0;  // unreadable sample: abandon the descent and scan from the start
      descentOk = false;
      break;
    }
    const int cmp = StringUtils::asciiCaseCmp(wordBuf, target);
    if (strictlyBelow ? cmp < 0 : cmp <= 0) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  if (!readSample(sidecar, lo, &startByte)) return 0;
  if (sampleOut) *sampleOut = lo;

  // Record the window so the next probe of this lookup can skip the descent.
  // Its bounds are the headword at the window start and the headword at the next
  // sample — exactly the interval the descent just proved target falls in.
  if (window && descentOk) {
    if (!source.seekSet(startByte) || source.readWord(wordBuf, sizeof(wordBuf)) < 0) return startByte;
    window->low = wordBuf;
    window->hasHigh = false;
    uint32_t nextOffset = 0;
    if (lo + 1 < sampleCount && readSample(sidecar, lo + 1, &nextOffset) && source.seekSet(nextOffset) &&
        source.readWord(wordBuf, sizeof(wordBuf)) >= 0) {
      window->high = wordBuf;
      window->hasHigh = true;
    }
    window->startByte = startByte;
    window->valid = true;
  }
  return startByte;
}

uint32_t Dictionary::gallopSamples(HalFile& sidecar, ScanReader& source, const uint32_t sampleCount,
                                   const uint32_t below, const char* target, uint32_t& sampleOut) {
  // The headword at sample `index` sorts at or below target; false when it cannot be read.
  bool readable = true;
  const auto atOrBelow = [&](const uint32_t index) {
    uint32_t offset = 0;
    if (!readSample(sidecar, index, &offset) || !source.seekSet(offset) ||
        source.readWord(wordBuf, sizeof(wordBuf)) < 0) {
      readable = false;
      return false;
    }
    return StringUtils::asciiCaseCmp(wordBuf, target) <= 0;
  };

  // Back from `below` by 1, 2, 4, ... samples to one at or below target; then bisect the last step.
  uint32_t upper = below;  // its headword sorts above target
  uint32_t lo = 0;
  for (uint32_t step = 1;; step *= 2) {
    const uint32_t at = below > step ? below - step : 0;
    const bool found = atOrBelow(at);
    if (!readable) return bisectSamples(sidecar, source, sampleCount, target, nullptr, false, &sampleOut);
    if (found) {
      lo = at;
      break;
    }
    upper = at;
    if (at == 0) break;  // target sorts before the first headword: the scan starts at byte 0
  }
  uint32_t hi = upper > lo ? upper - 1 : lo;
  while (lo < hi) {
    const uint32_t mid = (lo + hi + 1) / 2;
    const bool found = atOrBelow(mid);
    if (!readable) return bisectSamples(sidecar, source, sampleCount, target, nullptr, false, &sampleOut);
    if (found) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  uint32_t startByte = 0;
  if (!readSample(sidecar, lo, &startByte)) {
    return bisectSamples(sidecar, source, sampleCount, target, nullptr, false, &sampleOut);
  }
  sampleOut = lo;
  return startByte;
}

bool Dictionary::readSample(HalFile& sidecar, const uint32_t sampleIndex, uint32_t* out) {
  if (!sampleBlock) {
    sampleReads++;
    return readSampleOffset(sidecar, sampleIndex, out);
  }
  // Samples are 4-byte aligned after the header, so none straddles two blocks.
  SampleBlock& block = *sampleBlock;
  const uint32_t at = static_cast<uint32_t>(SIDECAR_HEADER_BYTES) + sampleIndex * sizeof(uint32_t);
  if (block.file != &sidecar || at < block.offset || at + sizeof(uint32_t) > block.offset + block.filled) {
    block.file = nullptr;
    block.offset = at - at % SCAN_BUF_BYTES;
    sampleReads++;
    if (!sidecar.seekSet(block.offset)) return false;
    const int n = sidecar.read(block.buf, SCAN_BUF_BYTES);
    if (n < static_cast<int>(at - block.offset + sizeof(uint32_t))) return false;
    block.filled = static_cast<uint32_t>(n);
    block.file = &sidecar;
  }
  memcpy(out, block.buf + (at - block.offset), sizeof(*out));
  return true;
}

// Both files stay open across the stem-variant probes; the buffered readers own
// their handles' positions, so a shared handle carries no stale state.
DictEntries Dictionary::locate(LookupSession& session, const char* target, std::string& headwordOut) {
  DictEntries result;

  // Bisect the sampled offsets to the last sample whose headword <= target.
  const uint32_t startByte =
      bisectSamples(session.qidx, session.idxScan, session.sampleCount, target, &session.idxWindow);

  // Linear scan of at most SAMPLE_INTERVAL entries: headword NUL, BE32 offset,
  // BE32 size. The index is sorted, so stop at the first headword > target.
  // The exact-case entry of a run is always reached: cleanWord lowercases the
  // target's ASCII letters, so it sorts last among its case variants, and even
  // a descent that lands inside the run starts at or before it.
  if (!session.idxScan.seekSet(startByte)) {
    LOG_ERR("DICT", "Index seek to %lu failed", static_cast<unsigned long>(startByte));
    result.location.readError = true;
    return result;
  }
  bool exactPick = false;
  while (session.idxScan.position() < session.idxSize) {
    const uint32_t entryStart = session.idxScan.position();
    // Not flagged as readError: readWord returns -1 for EOF and IO error alike,
    // so a short tail can't be told from a truncated .idx. Treat it as the end
    // of the index rather than risk reporting a read failure for what is really
    // a miss.
    if (session.idxScan.readWord(wordBuf, sizeof(wordBuf)) < 0) break;
    uint8_t suffix[8];
    if (!session.idxScan.readBytes(suffix, 8)) break;

    // Only the pick's byte-equal entries are its run: "polish" is not "Polish". A word with one
    // entry pays for this with the next entry's read, nearly always from the buffer.
    if (result.location.found && strcmp(wordBuf, headwordOut.c_str()) == 0) {
      if (result.entryCount < DictPrefixMatch::MAX_ENTRIES_PER_HIT) result.entryCount++;
      continue;
    }
    if (exactPick) break;

    const int cmp = StringUtils::asciiCaseCmp(wordBuf, target);
    if (cmp > 0) break;
    if (cmp < 0) continue;
    bool exact = false;
    if (takesRunEntry(wordBuf, target, result.location.found, exact)) {
      result.location = idxEntryLocation(suffix);
      result.entryCount = 1;
      result.idxStart = entryStart;
      headwordOut = wordBuf;
      exactPick = exact;
    }
  }
  // A run that opens the window may begin in the one before it. On a read error the run keeps what
  // its window holds.
  if (result.location.found && startByte != 0 && result.idxStart == startByte) {
    locateRun(session, headwordOut.c_str(), result);
  }
  return result;
}

DictEntries Dictionary::locateSynonym(LookupSession& session, const char* target, std::string& headwordOut) {
  DictEntries result;
  if (!openSynonyms(session)) {
    result.location.readError = session.synFailed;  // false when there is simply no .syn
    return result;
  }

  // Bisect the sampled offsets to the last synonym <= target, same descent
  // locate() runs over .qidx/.idx. No window cache here: a lookup consults the
  // .syn once, so there is no second probe to save.
  const uint32_t startByte = bisectSamples(session.sidx, session.synScan, session.synSampleCount, target, nullptr);

  // Linear scan of at most SAMPLE_INTERVAL entries: synonym NUL, BE32 ordinal.
  // Sorted, so stop at the first synonym > target, preferring the exact-case
  // entry of a run as locate() does, and counting the records of the pick. The
  // first is followed only once the scan is done, because following reuses wordBuf.
  if (!session.synScan.seekSet(startByte)) {
    LOG_ERR("DICT", "Synonym seek to %lu failed", static_cast<unsigned long>(startByte));
    result.location.readError = true;
    return result;
  }
  bool exactPick = false;
  uint32_t pickedOrdinal = 0;
  std::string pick;  // at most one assignment per case variant of the word
  while (session.synScan.position() < session.synSize) {
    const uint32_t entryStart = session.synScan.position();
    if (session.synScan.readWord(wordBuf, sizeof(wordBuf)) < 0) break;
    uint8_t ordBytes[4];
    if (!session.synScan.readBytes(ordBytes, 4)) break;

    if (result.synCount > 0 && pick == wordBuf) {
      if (result.synCount < DictPrefixMatch::MAX_ENTRIES_PER_HIT) result.synCount++;
      continue;
    }
    if (exactPick) break;

    const int cmp = StringUtils::asciiCaseCmp(wordBuf, target);
    if (cmp > 0) break;
    if (cmp < 0) continue;
    bool exact = false;
    if (takesRunEntry(wordBuf, target, result.synCount > 0, exact)) {
      pickedOrdinal = readBe32(ordBytes);
      pick = wordBuf;
      result.synStart = entryStart;
      result.synCount = 1;
      exactPick = exact;
    }
  }
  if (result.synCount == 0) return result;
  result.synOpensWindow = startByte != 0 && result.synStart == startByte;
  if (!followSynonym(session, pickedOrdinal, result, headwordOut)) return DictEntries{};
  return result;
}

bool Dictionary::readDefinition(const DictLocation& location, std::string& out, LookupResult* outResult) {
  const auto fail = [outResult](LookupResult r) {
    if (outResult) *outResult = r;
    return false;
  };
  if (!location.found) return fail(LookupResult::NotFound);
  const uint32_t size = std::min(location.size, MAX_DEFINITION_BYTES);
  if (size == 0) {
    LOG_ERR("DICT", "Zero-length definition entry");
    return fail(LookupResult::ReadError);
  }

  // Take the inflate window BEFORE the definition buffer: it is the larger of
  // the two and both come out of the same free run, so asking for it second is
  // what leaves it a few bytes short on a fragmented heap. After the first
  // lookup of a session this is already held and costs nothing, and in a lent
  // arena it takes nothing from the heap.
  if (!hasPlainDict && !ensureInflateScratch()) {
    LOG_ERR("DICT", "Low heap for the dictzip inflate window");
    return fail(LookupResult::LowMemory);
  }

  // Refuse before touching the heap or the SD: std::string growth aborts on OOM
  // (-fno-exceptions), so a definition that would only just fit is refused
  // rather than left to abort mid-assign.
  if (ESP.getMaxAllocHeap() < size + DEFINITION_HEAP_HEADROOM_BYTES) {
    LOG_ERR("DICT", "Low heap for %lu byte definition", static_cast<unsigned long>(size));
    return fail(LookupResult::LowMemory);
  }
  out.assign(size, '\0');

  if (!readEntryInto(location, size, &out[0], outResult)) {
    out.clear();
    return false;
  }
  if (inlineTypes) {
    const uint32_t kept = decodeInlineEntry(&out[0], size, location.size > size, htmlDefinitions);
    if (kept == 0) {
      out.clear();
      return fail(LookupResult::NotFound);
    }
    out.resize(kept);
  }
  return true;
}

bool Dictionary::readEntryInto(const DictLocation& location, uint32_t size, char* dst, LookupResult* outResult) {
  const auto fail = [outResult](LookupResult r) {
    if (outResult) *outResult = r;
    return false;
  };
  const char* const dictPath = buildPath(hasPlainDict ? ".dict" : ".dict.dz");

  if (!hasPlainDict) {
    // Inflate straight into the definition buffer. Upstream staged this through
    // a temp file on the SD and read it back, paying a write, a FAT directory
    // update, a reopen and a reread per lookup for bytes it was going to
    // allocate room for anyway.
    DictZip::ExtractError xerr = DictZip::ExtractError::None;
    if (!DictZip::extractEntry(dictPath, location.offset, size, reinterpret_cast<uint8_t*>(dst), dzScratch, &xerr)) {
      // Map the specific extraction cause to the lookup result: allocation
      // failure (heap fragmentation) vs corrupt/truncated .dz vs an IO error.
      LOG_ERR("DICT", "dictzip extraction failed for %s (error %d)", basePath.c_str(), static_cast<int>(xerr));
      switch (xerr) {
        case DictZip::ExtractError::LowMemory:
          return fail(LookupResult::LowMemory);
        case DictZip::ExtractError::ReadError:
          return fail(LookupResult::ReadError);
        case DictZip::ExtractError::Decompress:
        default:
          return fail(LookupResult::Decompress);
      }
    }
    return true;
  }

  HalFile dict;
  if (!Storage.openFileForRead("DICT", dictPath, dict)) {
    return fail(LookupResult::ReadError);
  }
  const uint32_t dictSize = static_cast<uint32_t>(dict.fileSize());
  if (location.offset > dictSize || size > dictSize - location.offset) {
    LOG_ERR("DICT", "Definition out of bounds (%lu+%lu > %lu)", static_cast<unsigned long>(location.offset),
            static_cast<unsigned long>(size), static_cast<unsigned long>(dictSize));
    return fail(LookupResult::ReadError);
  }
  if (!dict.seekSet(location.offset)) {
    LOG_ERR("DICT", "Seek to %lu failed", static_cast<unsigned long>(location.offset));
    return fail(LookupResult::ReadError);
  }
  // The bounds check above guarantees the bytes exist, so a short read is an IO
  // failure — surface it instead of returning a silently truncated definition.
  if (dict.read(dst, size) != static_cast<int>(size)) {
    return fail(LookupResult::ReadError);
  }
  return true;
}

std::string Dictionary::cleanWord(const char* word) {
  if (!word) return "";
  const auto* b = reinterpret_cast<const unsigned char*>(word);
  size_t start = 0;
  size_t end = strlen(word);
  // Curly quotes, dashes, guillemets and the like are all >= 0x80, so
  // isWordByte keeps them; strip those codepoints from the edges too, or EPUB
  // text like garage.” never matches a headword. See DictionaryPunctuation.h.
  while (start < end) {
    if (!isWordByte(b[start])) {
      start++;
      continue;
    }
    const size_t len = edgePunctuationLen(b, start, end);
    if (len == 0) break;
    start += len;
  }
  while (end > start) {
    if (!isWordByte(b[end - 1])) {
      end--;
      continue;
    }
    // Back up to the lead byte of the last codepoint (at most 3 continuations).
    size_t lead = end - 1;
    while (lead > start && end - lead < 4 && (b[lead] & 0xC0) == 0x80) lead--;
    const size_t len = edgePunctuationLen(b, lead, end);
    if (len == 0 || lead + len != end) break;
    end = lead;
  }
  if (start >= end) return "";

  std::string result(word + start, end - start);
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return c >= 0x80 ? c : static_cast<unsigned char>(std::tolower(c)); });
  return result;
}

// Components of a hyphenated compound, longest first, or empty when the word is
// not hyphenated.
//
// Longest-first rather than left-to-right or right-to-left because the longest
// part is nearly always the one carrying the meaning: "multi-billionaire" ->
// billionaire, "self-esteem" -> esteem, "e-mail" -> mail. It also handles the
// case a head-final rule gets wrong -- "mother-in-law" resolves to "mother"
// rather than "law".
//
// Splits on ASCII hyphen-minus and on U+2010/U+2011, the real hyphens EPUB text
// uses; NOT on en or em dashes, which join clauses rather than build words, and
// which cleanWord has already stripped from the edges.
void Dictionary::hyphenParts(const std::string& word, std::vector<std::string>& out) {
  out.clear();
  const auto* bytes = reinterpret_cast<const unsigned char*>(word.data());
  const size_t n = word.size();

  size_t start = 0;
  for (size_t i = 0; i <= n;) {
    size_t sepLen = 0;
    if (i == n) {
      sepLen = 0;
    } else if (bytes[i] == '-') {
      sepLen = 1;
    } else if (i + 2 < n && bytes[i] == 0xE2 && bytes[i + 1] == 0x80 &&
               (bytes[i + 2] == 0x90 || bytes[i + 2] == 0x91)) {
      sepLen = 3;
    }
    if (sepLen == 0 && i < n) {
      i++;
      continue;
    }
    if (i > start) out.emplace_back(word, start, i - start);
    if (i == n) break;
    i += sepLen;
    start = i;
  }

  // One component means there was no hyphen (or only leading/trailing ones), so
  // there is nothing here the caller has not already tried.
  if (out.size() < 2) {
    out.clear();
    return;
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
}

namespace {

// The apostrophes books set: ' ’ ʼ.
constexpr std::string_view APOSTROPHES[] = {"'", "\xE2\x80\x99", "\xCA\xBC"};

// The two sides of the first apostrophe in `word`; both empty when it has none.
struct ApostropheParts {
  std::string_view before;
  std::string_view after;
};

ApostropheParts splitAtApostrophe(const std::string_view word) {
  size_t at = std::string_view::npos;
  size_t length = 0;
  for (const std::string_view apostrophe : APOSTROPHES) {
    const size_t found = word.find(apostrophe);
    if (found < at) {  // npos is the largest value
      at = found;
      length = apostrophe.size();
    }
  }
  if (at == std::string_view::npos) return {};
  return {word.substr(0, at), word.substr(at + length)};
}

}  // namespace

// The word after an elided article, pronoun, preposition or conjunction, or empty when the word does not start with
// one: French c' d' j' l' m' n' s' t' qu' and its compounds (lorsqu'), Italian dell' all' un' and the like. cleanWord()
// has already lowercased the ASCII prefix, so "L’Histoire" arrives as "l’Histoire".
//
// Adapted from CrossInk (uxjulia/CrossInk) commit 1babd9da (Julia Nguyen), MIT. There the remainder replaces the
// English stem variants; here it gets the full probe, so a French .syn and the plural rule still apply to it. The
// Italian and the longer French ones after crosspoint-reader PR #4529 (Jérémie Gabolde), which splits them off when
// the page is laid out.
std::string Dictionary::elisionRemainder(const std::string& word) {
  static constexpr std::string_view ELISIONS[] = {
      "c",   "d",    "j",    "l",    "m",    "n",    "s",     "t",     "v",     "gl",     "qu",     "un",
      "all", "coll", "dall", "dell", "nell", "sull", "quell", "quest", "jusqu", "lorsqu", "puisqu", "quoiqu"};
  const ApostropheParts parts = splitAtApostrophe(word);
  if (std::find(std::begin(ELISIONS), std::end(ELISIONS), parts.before) == std::end(ELISIONS)) return {};
  return std::string(parts.after);
}

// "they're", "could’ve", "we'll", "I'd" and "I'm": the word before the apostrophe. Not "doesn't", whose first part is
// no word, and 's is stemVariants()' own. The ending is still in capitals after a ’ (cleanWord() lowercases an ASCII
// prefix only).
std::string Dictionary::contractionStem(const std::string& word) {
  static constexpr std::string_view ENDINGS[] = {"re", "ve", "ll", "d", "m"};
  const ApostropheParts parts = splitAtApostrophe(word);
  for (const std::string_view ending : ENDINGS) {
    if (parts.after.size() == ending.size() &&
        std::equal(ending.begin(), ending.end(), parts.after.begin(),
                   [](const char a, const char b) { return a == b || a == b + ('a' - 'A'); })) {
      return std::string(parts.before);
    }
  }
  return {};
}

void Dictionary::stemVariants(const std::string& word, std::vector<std::string>& out) {
  out.clear();
  out.reserve(6);
  const size_t n = word.size();
  const auto add = [&out](std::string v) {
    if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(std::move(v));
  };
  // endsWith requires a non-empty remainder so variants never come out empty.
  const auto endsWith = [&word, n](const char* suffix) {
    const size_t len = strlen(suffix);
    return n > len && word.compare(n - len, len, suffix) == 0;
  };

  if (endsWith("'s")) add(word.substr(0, n - 2));
  if (endsWith("\xE2\x80\x99s")) add(word.substr(0, n - 4));  // U+2019 apostrophe
  if (endsWith("ies")) add(word.substr(0, n - 3) + "y");      // stories -> story
  // The lookup takes the first form the dictionary has, and a form cut too short is often a word of its own ("hated"
  // found hat, "notes" found not). So the form the ending points to goes first.
  // -es adds its e after ss, x, zz, ch and sh; elsewhere the e is mostly the word's own (notes, uses, toes).
  const bool esAdded =
      endsWith("sses") || endsWith("xes") || endsWith("zzes") || endsWith("ches") || endsWith("shes") || word == "does";
  if (endsWith("es") && esAdded) add(word.substr(0, n - 2));  // boxes -> box
  if (endsWith("s")) add(word.substr(0, n - 1));              // dogs -> dog, notes -> note
  if (endsWith("es")) add(word.substr(0, n - 2));             // buses -> bus, heroes -> hero
  // A stem that ends consonant, vowel, consonant doubles its last letter before -ed and -ing (hatted, hopping), so
  // "hated" and "hoping" come from hate and hope. "visited" still finds visit: visite is no word.
  // From matcha-reader commit 446d7faf by Eszter Schuffert; the -es order above is ours.
  const auto isVowel = [](const char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; };
  const auto droppedE = [&word, &isVowel](const size_t stemLen) {
    if (stemLen < 3) return false;
    const char last = word[stemLen - 1];
    return !isVowel(last) && last != 'w' && last != 'x' && last != 'y' && isVowel(word[stemLen - 2]) &&
           !isVowel(word[stemLen - 3]);
  };
  if (endsWith("ed")) {
    if (droppedE(n - 2)) add(word.substr(0, n - 1));                       // hated -> hate
    add(word.substr(0, n - 2));                                            // walked -> walk
    add(word.substr(0, n - 1));                                            // loved -> love
    if (n >= 4 && word[n - 3] == word[n - 4]) add(word.substr(0, n - 3));  // stopped -> stop
  }
  if (endsWith("ing")) {
    if (droppedE(n - 3)) add(word.substr(0, n - 3) + "e");                 // hoping -> hope
    add(word.substr(0, n - 3));                                            // walking -> walk
    add(word.substr(0, n - 3) + "e");                                      // making -> make
    if (n >= 5 && word[n - 4] == word[n - 5]) add(word.substr(0, n - 4));  // running -> run
  }
}

bool Dictionary::resolve(const char* word, DictEntries& entriesOut, std::string& matchedHeadwordOut,
                         LookupResult* outResult) {
  const auto setResult = [outResult](LookupResult r) {
    if (outResult) *outResult = r;
  };
  setResult(LookupResult::NotFound);
  entriesOut = {};
  const std::string cleaned = cleanWord(word);
  if (cleaned.empty() || !isOpen()) return false;

  // One set of open handles for the exact-match probe, the synonym probe and
  // every stem variant, scoped so .idx/.qidx (and .syn/.sidx) close before
  // readDefinition() opens the data file.
  DictEntries entries;
  bool searchFailed = false;
  {
    LookupSession session;
    // Couldn't open .idx (or take the scan buffers): the search never reached a
    // verdict, so this is a failure, not a miss.
    if (!openSession(session)) {
      setResult(scanBuf ? LookupResult::ReadError : LookupResult::LowMemory);
      return false;
    }

    // The whole probe for one target: exact, then dictionary-authored synonyms
    // (alternate spellings and irregular forms, which take precedence over the
    // English-only stemmer and are language-agnostic), then stem variants.
    const auto probe = [&](const std::string& target) {
      DictEntries found = locate(session, target.c_str(), matchedHeadwordOut);
      searchFailed = searchFailed || found.location.readError;
      if (!found.location.found && hasSyn) {
        found = locateSynonym(session, target.c_str(), matchedHeadwordOut);
        searchFailed = searchFailed || found.location.readError;
      }
      if (!found.location.found) {
        std::vector<std::string> variants;
        stemVariants(target, variants);
        for (const auto& variant : variants) {
          found = locate(session, variant.c_str(), matchedHeadwordOut);
          searchFailed = searchFailed || found.location.readError;
          if (found.location.found) break;
        }
      }
      return found;
    };

    // cleanWord() lowercases ASCII only, so a sentence-initial or all-caps
    // non-ASCII word ("Über", "STRAẞE", "Привет", "Γεια") misses its lowercase
    // headword. The fully lowercased word is the fallback, never the first try:
    // a dictionary that stores a word capitalised ("Ärzte", "Москва") has to
    // keep its exact hit, and the index cannot fold non-ASCII case in its
    // comparisons, because it is sorted with ASCII-only folding.
    //
    // Based on crosspoint-reader PR #3123 (Esben Sorig, @sorig) and PR #3611
    // (Anton Lijcklama à Nijeholt, @alycklama), reworked onto the shared
    // utf8LowerCodepoint() instead of a German-only fold or a Unicode table.
    const auto probeCased = [&](const std::string& target) {
      DictEntries found = probe(target);
      if (!found.location.found) {
        const std::string lowered = utf8ToLower(target);
        if (lowered != target) found = probe(lowered);
      }
      return found;
    };

    // Pointed Hebrew (niqqud) and vowelled Arabic (harakat) are no headwords in most dictionaries, which list the
    // bare letters. The spelling as written goes first, so a dictionary that does list pointed headwords keeps its
    // exact hit; on a miss the vowel marks go and the whole probe runs again, synonyms included. Stripped from the
    // query only, never from the index: its order is the marked words'. The marks could hide punctuation at an edge
    // ("\u0591“שָׁלוֹם!”"), so the stripped word is cleaned again.
    const auto probeWord = [&](const std::string& target) {
      DictEntries found = probeCased(target);
      if (!found.location.found) {
        const std::string stripped = withoutVowelMarks(target);
        if (!stripped.empty()) {
          const std::string bareLetters = cleanWord(stripped.c_str());
          if (!bareLetters.empty() && bareLetters != target) found = probeCased(bareLetters);
        }
      }
      return found;
    };

    entries = probeWord(cleaned);

    // An elision ("l'histoire", "qu’après", "dell'acqua") is no headword, the word
    // after its apostrophe is; of a contraction ("they're") it is the word before.
    // Tried after the whole word, which some dictionaries carry ("d'accord"). From
    // here on that bare word stands in for the whole one: "d'avant-garde" splits
    // into "avant" and "garde", not into a "d'avant" no probe would find.
    std::string bare;
    if (!entries.location.found) {
      bare = elisionRemainder(cleaned);
      if (bare.empty()) bare = contractionStem(cleaned);
      if (!bare.empty()) entries = probeWord(bare);
    }

    // Still nothing, and the word is a hyphenated compound: look up its parts.
    // The compound itself is tried first and often wins -- "mother-in-law" and
    // "well-being" are headwords -- but "multi-billionaire" usually is not, and
    // returning the definition of "billionaire" beats returning nothing.
    if (!entries.location.found) {
      std::vector<std::string> parts;
      hyphenParts(bare.empty() ? cleaned : bare, parts);
      for (const auto& part : parts) {
        entries = probeWord(part);
        if (entries.location.found) break;
      }
    }
  }
  if (!entries.location.found) {
    // A search that never reached a verdict (couldn't open or seek .idx) is a
    // read failure, not a miss. Otherwise the word is genuinely not in the
    // dictionary.
    if (searchFailed) setResult(LookupResult::ReadError);
    return false;
  }
  entriesOut = entries;
  setResult(LookupResult::Found);  // found in the INDEX; reading it may still fail
  return true;
}

// --- suggestions ("Did you mean") ----------------------------------------------

namespace {

// The longest word, in codepoints, suggest() compares; edit distances stay in a uint8_t.
constexpr int kSuggestMaxCodepoints = 32;

// `word` case-folded codepoint by codepoint into `out`; the count, or -1 when it has more than kSuggestMaxCodepoints.
int foldedCodepoints(const char* word, uint32_t* out) {
  const auto* p = reinterpret_cast<const unsigned char*>(word);
  int count = 0;
  while (*p != 0) {
    if (count == kSuggestMaxCodepoints) return -1;
    out[count++] = utf8LowerCodepoint(utf8NextCodepoint(&p));
  }
  return count;
}

// Whether a and b are one word but for case, folded codepoint by codepoint as foldedCodepoints() folds them.
bool sameFoldedWord(const char* a, const char* b) {
  const auto* pa = reinterpret_cast<const unsigned char*>(a);
  const auto* pb = reinterpret_cast<const unsigned char*>(b);
  while (*pa != 0 && *pb != 0) {
    if (utf8LowerCodepoint(utf8NextCodepoint(&pa)) != utf8LowerCodepoint(utf8NextCodepoint(&pb))) return false;
  }
  return *pa == 0 && *pb == 0;
}

// Edits between a and b: letters added, dropped or changed, and two neighbours swapped (optimal string alignment).
// limit + 1 as soon as it must be more than `limit`: two rows in a row above it, since a swap reaches back two rows.
int editDistance(const uint32_t* a, const int aLen, const uint32_t* b, const int bLen, const int limit) {
  if (aLen - bLen > limit || bLen - aLen > limit) return limit + 1;
  uint8_t rows[3][kSuggestMaxCodepoints + 1];
  uint8_t* beforePrevious = rows[0];
  uint8_t* previous = rows[1];
  uint8_t* current = rows[2];
  for (int j = 0; j <= bLen; ++j) previous[j] = static_cast<uint8_t>(j);
  int previousLow = 0;
  for (int i = 1; i <= aLen; ++i) {
    current[0] = static_cast<uint8_t>(i);
    int rowLow = current[0];
    for (int j = 1; j <= bLen; ++j) {
      int best = std::min(previous[j], current[j - 1]) + 1;
      best = std::min(best, previous[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
        best = std::min(best, beforePrevious[j - 2] + 1);
      current[j] = static_cast<uint8_t>(best);
      rowLow = std::min(rowLow, best);
    }
    if (rowLow > limit && previousLow > limit) return limit + 1;
    previousLow = rowLow;
    uint8_t* const freed = beforePrevious;
    beforePrevious = previous;
    previous = current;
    current = freed;
  }
  return previous[bLen];
}

// How a kept headword ranks: smaller is better, compared field by field.
struct SuggestionRank {
  uint8_t kind = 0;          // 0: the word in a case the lookup did not try; 1: a stem of it; 2: within the edit limit
  uint8_t distance = 0;      // a stem: the letters the word adds to it; otherwise the edits
  uint8_t rearranged = 1;    // 0: the word's own letters in another order, the likeliest misprint; 1: other letters
  uint8_t otherInitial = 0;  // 1: it does not start with the word's first letter, a less likely misprint
  uint8_t lengthGap = 0;
  uint16_t order = 0;  // index order, so equal ranks keep the dictionary's order

  bool operator<(const SuggestionRank& other) const {
    if (kind != other.kind) return kind < other.kind;
    if (distance != other.distance) return distance < other.distance;
    if (rearranged != other.rearranged) return rearranged < other.rearranged;
    if (otherInitial != other.otherInitial) return otherInitial < other.otherInitial;
    if (lengthGap != other.lengthGap) return lengthGap < other.lengthGap;
    return order < other.order;
  }
};

// True when a and b hold the same codepoints, in any order. Each of a's is matched to an unused one of b's: at most
// 32 x 32 comparisons, and no sort to instantiate.
bool sameLetters(const uint32_t* a, const uint32_t* b, const int length) {
  bool used[kSuggestMaxCodepoints] = {};
  for (int i = 0; i < length; ++i) {
    int j = 0;
    while (j < length && (used[j] || b[j] != a[i])) ++j;
    if (j == length) return false;
    used[j] = true;
  }
  return true;
}

}  // namespace

bool Dictionary::suggest(const char* word, DictSuggestions& out, LookupResult* outResult) {
  const auto setResult = [outResult](const LookupResult r) {
    if (outResult) *outResult = r;
  };
  out = DictSuggestions{};
  setResult(LookupResult::NotFound);
  const std::string cleaned = cleanWord(word);
  if (cleaned.empty() || !isOpen()) return false;
  uint32_t target[kSuggestMaxCodepoints];
  const int targetLen = foldedCodepoints(cleaned.c_str(), target);
  if (targetLen <= 0) return false;
  const int editLimit = targetLen <= 4 ? 1 : targetLen <= 8 ? 2 : 3;
  // The two spellings the lookup tried (resolve()): as written, and in lower case. Its index compares ASCII letters
  // without case, so a headword that differs from one of them in ASCII case alone was tried as well.
  const std::string lowered = utf8ToLower(cleaned);
  const auto triedByLookup = [&](const char* headword) {
    return StringUtils::asciiCaseCmp(headword, cleaned.c_str()) == 0 ||
           StringUtils::asciiCaseCmp(headword, lowered.c_str()) == 0;
  };

  LookupSession session;
  if (!openSession(session)) {
    setResult(scanBuf ? LookupResult::ReadError : LookupResult::LowMemory);
    return false;
  }
  if (session.sampleCount == 0) {
    LOG_INF("DICT", "No suggestions for '%s': the index has no sidecar", cleaned.c_str());
    return false;
  }
  // The window the word sorts into, and the one before it: a stem sorts before the word, often a window back.
  uint32_t sample = 0;
  bisectSamples(session.qidx, session.idxScan, session.sampleCount, cleaned.c_str(), nullptr, false, &sample);
  uint32_t startByte = 0;
  if (!readSample(session.qidx, sample > 0 ? sample - 1 : 0, &startByte) || !session.idxScan.seekSet(startByte)) {
    setResult(LookupResult::ReadError);
    return false;
  }

  SuggestionRank ranks[DictSuggestions::MAX];
  // Keeps `headword` at `rank` when it beats the last of a full list and is not there already.
  const auto offer = [&](const char* headword, const size_t length, const SuggestionRank& rank) {
    uint8_t at = out.count;
    while (at > 0 && rank < ranks[at - 1]) --at;
    if (at >= DictSuggestions::MAX) return;
    // A case variant of one already kept ("Bill", "bill"; "Öl", "öl") adds nothing: the lookup finds either. Folded
    // per codepoint, as the edits are counted: compared by ASCII case alone, both "Öl" and "öl" were listed.
    for (uint8_t k = 0; k < out.count; ++k) {
      if (sameFoldedWord(out.words[k], headword)) return;
    }
    // Looked up again, a headword with punctuation at an edge ("a.m.") would be cleaned to another word and miss.
    if (StringUtils::asciiCaseCmp(cleanWord(headword).c_str(), headword) != 0) return;

    const uint8_t last = out.count < DictSuggestions::MAX ? out.count : DictSuggestions::MAX - 1;
    for (uint8_t k = last; k > at; --k) {
      ranks[k] = ranks[k - 1];
      memcpy(out.words[k], out.words[k - 1], DictSuggestions::WORD_BYTES);
    }
    ranks[at] = rank;
    memcpy(out.words[at], headword, length + 1);
    if (out.count < DictSuggestions::MAX) ++out.count;
  };

  uint32_t candidate[kSuggestMaxCodepoints];
  // From the start of the window before the word's to past the window after it, whatever the word's place in its own.
  constexpr uint32_t kScanLimit = 3 * SAMPLE_INTERVAL;
  while (out.scanned < kScanLimit && session.idxScan.position() < session.idxSize) {
    const int length = session.idxScan.readWord(wordBuf, sizeof(wordBuf));
    uint8_t suffix[8];
    if (length < 0 || !session.idxScan.readBytes(suffix, sizeof(suffix))) break;
    const auto order = out.scanned++;
    if (length == 0 || static_cast<size_t>(length) >= DictSuggestions::WORD_BYTES) continue;
    const int candidateLen = foldedCodepoints(wordBuf, candidate);
    if (candidateLen <= 0) continue;

    SuggestionRank rank;
    rank.order = order;
    rank.lengthGap = static_cast<uint8_t>(std::abs(targetLen - candidateLen));
    const bool isStem = candidateLen < targetLen && candidateLen >= 3 && 2 * candidateLen >= targetLen &&
                        std::equal(candidate, candidate + candidateLen, target);
    if (isStem) {
      rank.kind = 1;
      rank.distance = static_cast<uint8_t>(targetLen - candidateLen);
    } else {
      const int edits = editDistance(target, targetLen, candidate, candidateLen, editLimit);
      if (edits > editLimit) continue;
      if (edits == 0) {
        // The word itself in another case. One the lookup tried is no suggestion; any other is the likeliest there is:
        // "Москва" for "МОСКВА", which the lookup tried as written and as "москва" and never in title case.
        if (triedByLookup(wordBuf)) continue;
        rank.kind = 0;
        offer(wordBuf, static_cast<size_t>(length), rank);
        continue;
      }
      rank.kind = 2;
      rank.distance = static_cast<uint8_t>(edits);
      rank.rearranged = candidateLen == targetLen && sameLetters(candidate, target, targetLen) ? 0 : 1;
      rank.otherInitial = candidate[0] != target[0] ? 1 : 0;
    }
    offer(wordBuf, static_cast<size_t>(length), rank);
  }

  // Two letters swapped at the start ("teh" for "the") move the word far from the windows read: the first or the
  // second letter decides where it sorts. Those two spellings are looked up directly, two index searches at most.
  // A swap further in keeps the word's opening, and its headword sorts close by.
  for (int at = 0; at < 2 && at + 1 < targetLen; ++at) {
    if (target[at] == target[at + 1]) continue;
    std::string swapped;
    for (int k = 0; k < targetLen; ++k) {
      utf8AppendCodepoint(swapped, target[k == at ? at + 1 : k == at + 1 ? at : k]);
    }
    std::string headword;
    const DictEntries found = locate(session, swapped.c_str(), headword);
    if (!found.location.found || headword.size() >= DictSuggestions::WORD_BYTES) continue;
    SuggestionRank rank;
    rank.kind = 2;
    rank.distance = 1;
    rank.rearranged = 0;
    rank.otherInitial = at == 0 ? 1 : 0;
    offer(headword.c_str(), headword.size(), rank);
  }

  // The word in title case ("Москва" for "москва"), which the lookup does not try: a capital sorts far from its small
  // letter, outside the windows read whenever the word was typed in lower case. Looked up directly, one index search.
  {
    const auto* rest = reinterpret_cast<const unsigned char*>(lowered.c_str());
    const uint32_t first = utf8NextCodepoint(&rest);
    std::string titled;
    utf8AppendCodepoint(titled, utf8UpperCodepoint(first));
    titled.append(reinterpret_cast<const char*>(rest));
    if (!triedByLookup(titled.c_str())) {
      std::string headword;
      const DictEntries found = locate(session, titled.c_str(), headword);
      if (found.location.found && headword.size() < DictSuggestions::WORD_BYTES) {
        SuggestionRank rank;
        rank.kind = 0;
        offer(headword.c_str(), headword.size(), rank);
      }
    }
  }
  LOG_DBG("DICT", "Suggestions for '%s': %u of %u headwords", cleaned.c_str(), static_cast<unsigned>(out.count),
          static_cast<unsigned>(out.scanned));
  if (out.count == 0) return false;
  setResult(LookupResult::Found);
  return true;
}

// --- prefix search (spec 5.2) ------------------------------------------------

struct Dictionary::PrefixSearch {
  const char* run = nullptr;
  uint8_t runBytes = 0;  // of `run` searched, at most MAX_PREFIX_RUN_BYTES
  AbortCheck abortCheck = nullptr;
  const DictPrefixMatch* indexHits = nullptr;  // the .idx hits, while the .syn is searched
  uint8_t probes = 0;
  bool aborted = false;
  bool failed = false;  // a probe could not read what it needed: a miss is no verdict

  // Before each probe: counts it, or sets `aborted` and returns false when it is not the first
  // and abortCheck says to give up.
  bool beginProbe() {
    if (probes > 0 && abortCheck && abortCheck()) {
      aborted = true;
      return false;
    }
    probes++;
    return true;
  }
};

// Longest first, one per length. Following a .syn hit reads its headword, location and entries
// from the .idx, so until then it is only the run bytes it covers and the entry it names.
struct Dictionary::SynonymHits {
  struct Hit {
    uint8_t runBytes = 0;
    uint32_t ordinal = 0;   // the .idx entry the synonym's first record points at
    uint32_t synStart = 0;  // DictEntries::synStart, synCount and synOpensWindow
    uint8_t synCount = 0;
    bool synOpensWindow = false;
  };
  Hit hits[DictPrefixMatch::MAX_HITS];
  uint8_t count = 0;
};

// Every hit lists at most MAX_ENTRIES_PER_HIT entries, and a run has at least one.
struct Dictionary::EntryPlan {
  struct Run {
    uint32_t idxStart = 0;
    uint8_t entries = 0;
  };
  static constexpr uint8_t MAX_RUNS = DictPrefixMatch::MAX_HITS * DictPrefixMatch::MAX_ENTRIES_PER_HIT;
  Run runs[MAX_RUNS];  // 192 bytes, on the stack of one read
  uint8_t count = 0;

  // False when the run is already listed, or there is no room for it.
  bool add(const uint32_t idxStart, const uint8_t entries) {
    if (count == MAX_RUNS) return false;
    for (uint8_t i = 0; i < count; i++) {
      if (runs[i].idxStart == idxStart) return false;
    }
    runs[count].idxStart = idxStart;
    runs[count].entries = entries;
    count++;
    return true;
  }
};

namespace {

// Byte compares, ASCII-folded as asciiCaseCmp orders the index.
unsigned char foldAsciiCase(const char c) {
  const auto u = static_cast<unsigned char>(c);
  return u >= 'A' && u <= 'Z' ? static_cast<unsigned char>(u + ('a' - 'A')) : u;
}

bool isContinuationByte(const char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// `bytes` cut back to the start of the codepoint of `run` it falls inside; `run` is NUL-terminated
// and at least `bytes` long.
size_t codepointFloor(const char* run, size_t bytes) {
  while (bytes > 0 && isContinuationByte(run[bytes])) bytes--;
  return bytes;
}

// True when the `wordLen` bytes of `word` are the first bytes of `run` and end on one of its
// codepoint boundaries.
bool isRunPrefix(const char* word, const size_t wordLen, const char* run, const size_t runBytes) {
  if (wordLen == 0 || wordLen > runBytes) return false;
  for (size_t i = 0; i < wordLen; i++) {
    if (foldAsciiCase(word[i]) != foldAsciiCase(run[i])) return false;
  }
  return wordLen == runBytes || !isContinuationByte(run[wordLen]);
}

// Bytes of the first `runBytes` of `run` that NUL-terminated `word` starts with.
size_t commonPrefixLen(const char* run, const size_t runBytes, const char* word) {
  size_t n = 0;
  while (n < runBytes && word[n] != '\0' && foldAsciiCase(word[n]) == foldAsciiCase(run[n])) n++;
  return n;
}

// True when a .syn hit of at most `maxBytes` of `run` could be kept beside the .idx hits `idx`:
// one that ends on a codepoint, of a length no .idx hit has (the .idx hit wins a tie), and not
// shorter than all of a full list.
bool synonymCouldBeKept(const char* run, const size_t runBytes, const DictPrefixMatch& idx, const size_t maxBytes) {
  for (size_t len = 1; len <= maxBytes; len++) {
    if (len < runBytes && isContinuationByte(run[len])) continue;
    if (idx.count == DictPrefixMatch::MAX_HITS && len < idx.hits[DictPrefixMatch::MAX_HITS - 1].runBytes) continue;
    bool tied = false;
    for (uint8_t k = 0; k < idx.count; k++) tied = tied || idx.hits[k].runBytes == len;
    if (!tied) return true;
  }
  return false;
}

// FNV-1a over a headword: tells it from the one before it without keeping that one.
uint32_t wordHash(const char* word, const size_t len) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < len; i++) hash = (hash ^ static_cast<unsigned char>(word[i])) * 16777619u;
  return hash;
}

// Hits name the same run (or, from two headwords, the same definition) by their first entry.
bool sameLocation(const DictLocation& a, const DictLocation& b) { return a.offset == b.offset && a.size == b.size; }

void clearHit(DictPrefixHit& hit) {
  static_cast<DictEntries&>(hit) = DictEntries{};
  hit.runBytes = 0;
  hit.headword.clear();
}

void clearHits(DictPrefixMatch& match) {
  for (DictPrefixHit& hit : match.hits) clearHit(hit);
  match.count = 0;
}

// Opens the slot for a hit of `runBytes` in hits[0, count), which is longest first with one hit
// per length, keeping the MAX_HITS longest: the shorter hits move down a slot and the shortest
// falls off a full list. Sets the slot's runBytes; the caller fills the rest. nullptr when that
// length is taken or all MAX_HITS hits are longer.
template <typename Hit>
Hit* openHitSlot(Hit (&hits)[DictPrefixMatch::MAX_HITS], uint8_t& count, const uint8_t runBytes) {
  uint8_t at = 0;
  while (at < count && hits[at].runBytes > runBytes) at++;
  if (at == DictPrefixMatch::MAX_HITS || (at < count && hits[at].runBytes == runBytes)) return nullptr;
  if (count < DictPrefixMatch::MAX_HITS) count++;
  for (uint8_t i = count - 1; i > at; i--) hits[i] = std::move(hits[i - 1]);
  hits[at].runBytes = runBytes;
  return &hits[at];
}

// Removes match.hits[at]; the shorter hits move up a slot.
void removeHit(DictPrefixMatch& match, const uint8_t at) {
  for (uint8_t i = at; i + 1 < match.count; i++) match.hits[i] = std::move(match.hits[i + 1]);
  match.count--;
  clearHit(match.hits[match.count]);
}

// One hit per first entry: the longest keeps it.
void keepLongestPerEntry(DictPrefixMatch& match) {
  for (uint8_t i = 1; i < match.count;) {
    bool listed = false;
    for (uint8_t k = 0; k < i; k++) listed = listed || sameLocation(match.hits[k].location, match.hits[i].location);
    if (listed) {
      removeHit(match, i);
    } else {
      i++;
    }
  }
}

// Adds a followed .syn hit of a length no hit has: it gives way to a longer hit with the same first
// entry and takes the place of a shorter one. Offered one at a time, the hits end up as the batch
// rule (longest first, then one per first entry, then MAX_HITS) would leave them, because a hit
// that falls off a full list can never come back.
void offerHit(DictPrefixMatch& match, DictPrefixHit& hit) {
  for (uint8_t k = 0; k < match.count; k++) {
    if (!sameLocation(match.hits[k].location, hit.location)) continue;
    if (match.hits[k].runBytes > hit.runBytes) return;
    removeHit(match, k);
    break;
  }
  if (DictPrefixHit* slot = openHitSlot(match.hits, match.count, hit.runBytes)) *slot = std::move(hit);
}

}  // namespace

template <typename Hits>
void Dictionary::collectPrefixes(LookupSession& session, PrefixSearch& search, Hits& out) {
  constexpr bool synonyms = std::is_same<Hits, SynonymHits>::value;
  HalFile& sidecar = synonyms ? session.sidx : session.qidx;
  ScanReader& scan = synonyms ? session.synScan : session.idxScan;
  const uint32_t sampleCount = synonyms ? session.synSampleCount : session.sampleCount;
  const uint32_t fileSize = synonyms ? session.synSize : session.idxSize;
  const size_t suffixBytes = synonyms ? 4 : 8;  // .syn: BE32 ordinal; .idx: BE32 offset, BE32 size

  char target[MAX_PREFIX_RUN_BYTES + 1];
  size_t targetBytes = search.runBytes;
  uint8_t probesInFile = 0;
  uint32_t window = 0;  // sample index of the last probe's window
  for (;;) {
    if (!search.beginProbe()) return;
    memcpy(target, search.run, targetBytes);
    target[targetBytes] = '\0';
    // No window record: its bounds would cost a sample read and two refills, and no later target
    // falls inside the window. The scan's first entry is the window's first headword (w0).
    // A later target sorts before the last window's first headword, often just before it.
    const uint32_t start = probesInFile == 0
                               ? bisectSamples(sidecar, scan, sampleCount, target, nullptr, false, &window)
                               : gallopSamples(sidecar, scan, sampleCount, window, target, window);
    if (!scan.seekSet(start)) {
      search.failed = true;
      return;
    }
    bool haveW0 = false;
    size_t w0Common = 0;  // bytes of the run w0 starts with

    // The scan stops at the target rather than at the window's end, so no window is scanned twice.
    // Prefixes of the run sort by length, so a later hit of a scan is a longer one.
    int last = -1;                            // the latest hit while its byte-equal entries follow, or none
    char lastWord[MAX_PREFIX_RUN_BYTES + 1];  // its word: a hit's is a prefix of the run
    while (scan.position() < fileSize) {
      const uint32_t entryStart = scan.position();
      const int wordLen = scan.readWord(wordBuf, sizeof(wordBuf));
      if (wordLen < 0) break;
      if (!haveW0) {
        haveW0 = true;
        w0Common = commonPrefixLen(search.run, search.runBytes, wordBuf);
      }
      uint8_t suffix[8];
      if (!scan.readBytes(suffix, suffixBytes)) break;
      if (StringUtils::asciiCaseCmp(wordBuf, target) > 0) break;

      const auto len = static_cast<size_t>(wordLen);
      auto* hit = isRunPrefix(wordBuf, len, search.run, search.runBytes)
                      ? openHitSlot(out.hits, out.count, static_cast<uint8_t>(len))
                      : nullptr;
      if (hit) {
        if constexpr (synonyms) {
          hit->ordinal = readBe32(suffix);
          hit->synStart = entryStart;
          hit->synCount = 1;
          hit->synOpensWindow = start != 0 && entryStart == start;
        } else {
          hit->entryCount = 1;
          hit->headword.assign(wordBuf, len);
          hit->idxStart = entryStart;
          hit->location = idxEntryLocation(suffix);
        }
        last = static_cast<int>(hit - out.hits);
        memcpy(lastWord, wordBuf, len + 1);
      } else if (last >= 0 && strcmp(wordBuf, lastWord) == 0) {
        // Same-headword entries sit next to each other in StarDict's order.
        uint8_t* count = nullptr;
        if constexpr (synonyms) {
          count = &out.hits[last].synCount;
        } else {
          count = &out.hits[last].entryCount;
        }
        if (*count < DictPrefixMatch::MAX_ENTRIES_PER_HIT) (*count)++;
      } else {
        last = -1;  // the run's entries are only those next to each other
      }
    }
    probesInFile++;

    if constexpr (!synonyms) {
      // A run of same-headword entries can begin before `start` only when its headword is w0:
      // every entry before `start` sorts below w0, so none is byte-equal to a later headword.
      if (start != 0) {
        for (uint8_t i = 0; i < out.count; i++) {
          if (out.hits[i].idxStart != start) continue;
          if (!search.beginProbe()) return;
          // On a read error the hit keeps what its window holds.
          locateRun(session, out.hits[i].headword.c_str(), out.hits[i]);
        }
      }
    }

    if (out.count == DictPrefixMatch::MAX_HITS) return;
    if (out.count > 0 && probesInFile >= PREFIX_PROBES_PER_FILE) return;
    if (start == 0) return;  // nothing sorts before the window
    // The next target is cut from w0; a window whose first entry could not be read ends the search.
    if (!haveW0) {
      search.failed = true;
      return;
    }

    // Spec 5.2: every prefix of the run that sorts before w0 is a prefix of w0, and shorter than
    // every hit already seen.
    size_t limit = w0Common;
    if (out.count > 0) limit = std::min<size_t>(limit, out.hits[out.count - 1].runBytes - 1);
    limit = codepointFloor(search.run, limit);
    if (limit == 0 || limit >= targetBytes) return;  // strictly shorter every time, so it ends
    if constexpr (synonyms) {
      // The merge would drop every hit the next probe could find.
      if (!synonymCouldBeKept(search.run, search.runBytes, *search.indexHits, limit)) return;
    }
    targetBytes = limit;
  }
}

bool Dictionary::findRun(HalFile& sidecar, ScanReader& scan, const uint32_t sampleCount, const uint32_t fileSize,
                         const size_t suffixBytes, const char* const word, uint32_t& startOut, uint8_t& countOut,
                         uint8_t* const firstSuffix) {
  const uint32_t start = bisectSamples(sidecar, scan, sampleCount, word, nullptr, /*strictlyBelow=*/true);
  if (!scan.seekSet(start)) return false;

  uint8_t count = 0;
  uint32_t firstStart = 0;
  while (count < DictPrefixMatch::MAX_ENTRIES_PER_HIT && scan.position() < fileSize) {
    const uint32_t entryStart = scan.position();
    if (scan.readWord(wordBuf, sizeof(wordBuf)) < 0) break;
    uint8_t suffix[8];
    if (!scan.readBytes(suffix, suffixBytes)) break;
    if (strcmp(wordBuf, word) == 0) {
      if (count == 0) {
        memcpy(firstSuffix, suffix, suffixBytes);
        firstStart = entryStart;
      }
      count++;
    } else if (count > 0 || StringUtils::asciiCaseCmp(wordBuf, word) > 0) {
      break;  // past the run, or past where it would be
    }
  }
  if (count == 0) return false;
  startOut = firstStart;
  countOut = count;
  return true;
}

bool Dictionary::locateRun(LookupSession& session, const char* const headword, DictEntries& entries) {
  uint32_t start = 0;
  uint8_t count = 0;
  uint8_t suffix[8];
  if (!findRun(session.qidx, session.idxScan, session.sampleCount, session.idxSize, sizeof(suffix), headword, start,
               count, suffix)) {
    return false;
  }
  entries.location = idxEntryLocation(suffix);
  entries.idxStart = start;
  entries.entryCount = count;
  return true;
}

bool Dictionary::followSynonym(LookupSession& session, const uint32_t ordinal, DictEntries& entries,
                               std::string& headword) {
  // The .qidx samples are taken at fixed entry-count boundaries (every SAMPLE_INTERVAL entries), so
  // sample (ordinal / SAMPLE_INTERVAL) lands on entry (ordinal / SAMPLE_INTERVAL) * SAMPLE_INTERVAL.
  // Without a usable sidecar, count entries from byte 0.
  uint32_t startByte = 0;
  uint32_t startOrdinal = 0;
  if (session.sampleCount > 0) {
    if (session.entryCount != 0 && ordinal >= session.entryCount) return false;  // out of range
    const uint32_t sampleIndex = std::min(ordinal / SAMPLE_INTERVAL, session.sampleCount - 1);
    if (readSample(session.qidx, sampleIndex, &startByte)) {
      startOrdinal = sampleIndex * SAMPLE_INTERVAL;
    } else {
      startByte = 0;
    }
  }
  if (!session.idxScan.seekSet(startByte)) return false;

  // Forward to the entry, keeping where the run of byte-equal headwords it belongs to starts: a
  // headword of another length or hash than the one before it starts a new run. A headword cut
  // off by wordBuf always does.
  uint32_t runStart = startByte;
  uint32_t runOrdinal = startOrdinal;
  DictLocation runFirst;
  uint32_t prevHash = 0;
  int prevLen = -1;
  uint8_t suffix[8];
  for (uint32_t e = startOrdinal;; e++) {
    if (session.idxScan.position() >= session.idxSize) return false;  // ordinal past the last entry
    const uint32_t entryStart = session.idxScan.position();
    const int len = session.idxScan.readWord(wordBuf, sizeof(wordBuf));
    if (len < 0 || !session.idxScan.readBytes(suffix, 8)) return false;
    const uint32_t hash = wordHash(wordBuf, static_cast<size_t>(len));
    if (len != prevLen || hash != prevHash || static_cast<size_t>(len) >= sizeof(wordBuf) - 1) {
      runStart = entryStart;
      runOrdinal = e;
      runFirst = idxEntryLocation(suffix);
    }
    prevLen = len;
    prevHash = hash;
    if (e == ordinal) break;
  }
  headword = wordBuf;

  // A run that opens the window may begin in the one before it.
  if (runOrdinal == startOrdinal && startOrdinal > 0) return locateRun(session, headword.c_str(), entries);

  // The run's entries up to this one, then those after it.
  uint32_t count = ordinal - runOrdinal + 1;
  while (count < DictPrefixMatch::MAX_ENTRIES_PER_HIT && session.idxScan.position() < session.idxSize) {
    if (session.idxScan.readWord(wordBuf, sizeof(wordBuf)) < 0 || !session.idxScan.readBytes(suffix, 8)) break;
    if (strcmp(wordBuf, headword.c_str()) != 0) break;
    count++;
  }
  // Equal hashes are no proof: the run's first entry must be the headword byte for byte. The index
  // is sorted, so every entry between that one and this one then is too.
  if (runOrdinal != ordinal) {
    if (!session.idxScan.seekSet(runStart) || session.idxScan.readWord(wordBuf, sizeof(wordBuf)) < 0) return false;
    if (strcmp(wordBuf, headword.c_str()) != 0) return locateRun(session, headword.c_str(), entries);
  }
  entries.location = runFirst;
  entries.idxStart = runStart;
  entries.entryCount = static_cast<uint8_t>(std::min<uint32_t>(count, DictPrefixMatch::MAX_ENTRIES_PER_HIT));
  return true;
}

void Dictionary::planEntries(LookupSession& session, const DictEntries& entries, EntryPlan& plan) {
  if ((entries.synCount <= 1 && !entries.synOpensWindow) || !openSynonyms(session)) {
    plan.add(entries.idxStart, entries.entryCount);
    return;
  }

  uint32_t record = entries.synStart;
  uint8_t records = entries.synCount;
  // The search followed the first record it saw. A word's records may begin further back than that,
  // and then they are all followed, so they list in .syn order wherever a sample falls.
  bool firstFollowed = true;
  if (entries.synOpensWindow && session.synScan.seekSet(record) &&
      session.synScan.readWord(wordBuf, sizeof(wordBuf)) >= 0) {
    const std::string word = wordBuf;
    uint8_t firstOrdinal[4];
    uint32_t runStart = 0;
    uint8_t runRecords = 0;
    if (findRun(session.sidx, session.synScan, session.synSampleCount, session.synSize, sizeof(firstOrdinal),
                word.c_str(), runStart, runRecords, firstOrdinal)) {
      firstFollowed = runStart == record;
      record = runStart;
      records = runRecords;
    }
  }

  uint8_t room = DictPrefixMatch::MAX_ENTRIES_PER_HIT;
  if (firstFollowed && plan.add(entries.idxStart, entries.entryCount)) room -= entries.entryCount;
  std::string headword;
  for (uint8_t i = 0; i < records && room > 0; i++) {
    uint8_t ordinalBytes[4];
    if (!session.synScan.seekSet(record) || session.synScan.readWord(wordBuf, sizeof(wordBuf)) < 0 ||
        !session.synScan.readBytes(ordinalBytes, sizeof(ordinalBytes))) {
      break;
    }
    record = session.synScan.position();
    if (i == 0 && firstFollowed) continue;
    DictEntries followed;
    if (!followSynonym(session, readBe32(ordinalBytes), followed, headword)) continue;
    const uint8_t taken = std::min(followed.entryCount, room);
    if (plan.add(followed.idxStart, taken)) room -= taken;
  }
  // The search's own run stays listed whatever became of the records around it.
  if (!firstFollowed && room > 0) plan.add(entries.idxStart, std::min(entries.entryCount, room));
}

void Dictionary::mergeSynonymHits(LookupSession& session, PrefixSearch& search, SynonymHits& syn,
                                  DictPrefixMatch& matchOut) {
  // The .idx hit wins a tie, so a .syn hit of a length the .idx found is never followed. Ties go
  // before the .idx hits lose their duplicates, as the batch rule has them.
  uint8_t untied = 0;
  for (uint8_t i = 0; i < syn.count; i++) {
    bool tied = false;
    for (uint8_t k = 0; k < matchOut.count; k++) tied = tied || matchOut.hits[k].runBytes == syn.hits[i].runBytes;
    if (!tied) syn.hits[untied++] = syn.hits[i];
  }
  syn.count = untied;
  keepLongestPerEntry(matchOut);

  DictPrefixHit followed;
  for (uint8_t i = 0; i < syn.count; i++) {
    // A full list keeps nothing shorter than its shortest hit, whatever its first entry.
    if (matchOut.count == DictPrefixMatch::MAX_HITS &&
        syn.hits[i].runBytes < matchOut.hits[DictPrefixMatch::MAX_HITS - 1].runBytes) {
      break;
    }
    if (!search.beginProbe()) return;
    followed.runBytes = syn.hits[i].runBytes;
    if (!followSynonym(session, syn.hits[i].ordinal, followed, followed.headword)) {
      search.failed = true;
      continue;
    }
    followed.synStart = syn.hits[i].synStart;
    followed.synCount = syn.hits[i].synCount;
    followed.synOpensWindow = syn.hits[i].synOpensWindow;
    offerHit(matchOut, followed);
  }
}

bool Dictionary::resolvePrefixes(const char* run, DictPrefixMatch& matchOut, LookupResult* outResult,
                                 const AbortCheck abortCheck) {
  const auto setResult = [outResult](LookupResult r) {
    if (outResult) *outResult = r;
  };
  setResult(LookupResult::NotFound);
  clearHits(matchOut);
  matchOut.aborted = false;
  matchOut.probes = 0;
  matchOut.reads = 0;
  if (!run || !isOpen()) return false;

  PrefixSearch search;
  search.run = run;
  search.runBytes = static_cast<uint8_t>(codepointFloor(run, strnlen(run, MAX_PREFIX_RUN_BYTES)));
  search.abortCheck = abortCheck;
  if (search.runBytes == 0) return false;

  sampleReads = 0;
  {
    LookupSession session;
    if (!openSession(session)) {
      setResult(scanBuf ? LookupResult::ReadError : LookupResult::LowMemory);
      return false;
    }
    // The sidecar samples are read in blocks, in whichever scan buffer is idle: the .syn one while
    // the .idx is searched, the .idx one while the .syn is.
    SampleBlock block;
    block.buf = scanBuf->syn;
    sampleBlock = &block;
    // The .idx hits go straight into matchOut; the .syn hits are merged into them.
    collectPrefixes(session, search, matchOut);
    SynonymHits syn;
    // Only a longer match could change the answer.
    if (!search.aborted && hasSyn && (matchOut.count == 0 || matchOut.hits[0].runBytes < search.runBytes)) {
      search.indexHits = &matchOut;
      // A press during the .idx probe should not also wait for the .syn open.
      if (abortCheck && abortCheck()) {
        search.aborted = true;
      } else if (openSynonyms(session)) {
        block = SampleBlock{};
        block.buf = scanBuf->idx;
        session.idxScan.forget();
        collectPrefixes(session, search, syn);
        // The follows scan the .idx again; the .syn is done with.
        block = SampleBlock{};
        block.buf = scanBuf->syn;
        session.synScan.forget();
      } else if (session.synFailed) {
        search.failed = true;
      }
    }
    if (!search.aborted) mergeSynonymHits(session, search, syn, matchOut);
    sampleBlock = nullptr;
    const uint32_t reads = sampleReads + session.idxScan.reads() + session.synScan.reads();
    matchOut.reads = static_cast<uint16_t>(std::min<uint32_t>(reads, UINT16_MAX));
  }
  matchOut.probes = search.probes;
  if (search.aborted) {
    clearHits(matchOut);
    matchOut.aborted = true;
    return false;
  }

  if (matchOut.count == 0) {
    if (search.failed) setResult(LookupResult::ReadError);
    return false;
  }
  setResult(LookupResult::Found);
  return true;
}

namespace {

// What readPrefixDefinitions() writes before an entry's definition: the headword on its own line,
// or, for HTML, the headword in bold with & < > escaped.
constexpr char HTML_HEAD_OPEN[] = "<p><b>";
constexpr char HTML_HEAD_CLOSE[] = "</b></p>";
constexpr char ENTRY_SEPARATOR[] = "\n\n";

const char* htmlEscape(const char c) {
  switch (c) {
    case '&':
      return "&amp;";
    case '<':
      return "&lt;";
    case '>':
      return "&gt;";
    default:
      return nullptr;
  }
}

uint32_t headingBytes(const char* headword, const bool html) {
  if (!html) return static_cast<uint32_t>(strlen(headword)) + 1;
  uint32_t bytes = sizeof(HTML_HEAD_OPEN) - 1 + sizeof(HTML_HEAD_CLOSE) - 1;
  for (const char* c = headword; *c; c++) bytes += htmlEscape(*c) ? static_cast<uint32_t>(strlen(htmlEscape(*c))) : 1;
  return bytes;
}

// Writes the heading at dst; returns the bytes written (headingBytes()).
uint32_t writeHeading(char* dst, const char* headword, const bool html) {
  char* p = dst;
  if (html) {
    memcpy(p, HTML_HEAD_OPEN, sizeof(HTML_HEAD_OPEN) - 1);
    p += sizeof(HTML_HEAD_OPEN) - 1;
    for (const char* c = headword; *c; c++) {
      const char* escaped = htmlEscape(*c);
      if (escaped) {
        const size_t n = strlen(escaped);
        memcpy(p, escaped, n);
        p += n;
      } else {
        *p++ = *c;
      }
    }
    memcpy(p, HTML_HEAD_CLOSE, sizeof(HTML_HEAD_CLOSE) - 1);
    p += sizeof(HTML_HEAD_CLOSE) - 1;
  } else {
    const size_t n = strlen(headword);
    memcpy(p, headword, n);
    p += n;
    *p++ = '\n';
  }
  return static_cast<uint32_t>(p - dst);
}

}  // namespace

bool Dictionary::nextPlannedEntry(LookupSession& session, const EntryPlan& plan, uint8_t& run, uint8_t& entry,
                                  DictLocation& locationOut, bool& ioError) {
  if (run < plan.count && entry >= plan.runs[run].entries) {
    run++;
    entry = 0;
  }
  if (run >= plan.count) return false;
  if (entry == 0 && !session.idxScan.seekSet(plan.runs[run].idxStart)) {
    ioError = true;
    return false;
  }
  uint8_t suffix[8];
  if (session.idxScan.readWord(wordBuf, sizeof(wordBuf)) < 0 || !session.idxScan.readBytes(suffix, sizeof(suffix))) {
    ioError = true;
    return false;
  }
  entry++;
  locationOut = idxEntryLocation(suffix);
  return true;
}

bool Dictionary::readPrefixDefinitions(const DictPrefixMatch& match, std::string& definitionOut,
                                       LookupResult* outResult) {
  const auto fail = [&](LookupResult r) {
    definitionOut.clear();
    if (outResult) *outResult = r;
    return false;
  };
  definitionOut.clear();
  if (match.count == 0) return fail(LookupResult::NotFound);

  LookupSession session;
  if (!openSession(session)) return fail(scanBuf ? LookupResult::ReadError : LookupResult::LowMemory);

  EntryPlan plan;
  for (uint8_t i = 0; i < match.count; i++) planEntries(session, match.hits[i], plan);

  // Entries that name their own types may differ, and each heading is written before its entry is
  // read, so they read together as plain text.
  if (inlineTypes) htmlDefinitions = false;

  // The inflate window before the buffer, as readDefinition does: it is the larger of the two.
  if (!hasPlainDict && !ensureInflateScratch()) {
    LOG_INF("DICT", "Low heap for the dictzip inflate window");
    return fail(LookupResult::LowMemory);
  }
  // What the joined text may take. A word with several entries must not end up with none where one
  // alone would have been read, so an entry past this is left out, as one past the cap is.
  const uint32_t maxAlloc = ESP.getMaxAllocHeap();
  const uint32_t room = maxAlloc > DEFINITION_HEAP_HEADROOM_BYTES ? maxAlloc - DEFINITION_HEAP_HEADROOM_BYTES : 0;
  const uint32_t budget = std::min(MAX_DEFINITION_BYTES, room);

  // Pass 1: which entries fit, and how many bytes they take. The first entry's definition is cut
  // to what is left of the cap; a later entry is taken whole or not at all, and the first that
  // does not fit ends the list.
  const bool html = htmlDefinitions;
  uint32_t total = 0;
  uint32_t taken = 0;
  {
    uint8_t run = 0;
    uint8_t entry = 0;
    bool ioError = false;
    DictLocation location;
    while (nextPlannedEntry(session, plan, run, entry, location, ioError)) {
      // The headword as the .idx has it, which nextPlannedEntry() left in wordBuf.
      const uint32_t heading = headingBytes(wordBuf, html);
      const uint32_t separator = (taken > 0 && !html) ? sizeof(ENTRY_SEPARATOR) - 1 : 0;
      uint32_t definition = location.size;
      if (taken == 0) {
        definition = std::min(definition, MAX_DEFINITION_BYTES - std::min(heading, MAX_DEFINITION_BYTES));
      } else if (static_cast<uint64_t>(total) + separator + heading + definition > budget) {
        break;
      }
      total += separator + heading + definition;
      taken++;
    }
    if (ioError) return fail(LookupResult::ReadError);
  }
  if (taken == 0) return fail(LookupResult::ReadError);

  if (total > room) {
    LOG_INF("DICT", "Low heap for %lu bytes of definitions", static_cast<unsigned long>(total));
    return fail(LookupResult::LowMemory);
  }
  definitionOut.assign(total, '\0');

  // Pass 2: the same entries, read in place.
  uint8_t run = 0;
  uint8_t entry = 0;
  bool ioError = false;
  DictLocation location;
  uint32_t pos = 0;
  for (uint32_t i = 0; i < taken; i++) {
    if (!nextPlannedEntry(session, plan, run, entry, location, ioError)) return fail(LookupResult::ReadError);
    char* const out = &definitionOut[0];
    const uint32_t entryStart = pos;
    const uint32_t separator = (pos > 0 && !html) ? sizeof(ENTRY_SEPARATOR) - 1 : 0;
    const uint32_t heading = headingBytes(wordBuf, html);
    uint32_t definition = location.size;
    if (i == 0) definition = std::min(definition, MAX_DEFINITION_BYTES - std::min(heading, MAX_DEFINITION_BYTES));
    // The .idx can change between the passes: check the whole entry before writing any of it.
    if (static_cast<uint64_t>(pos) + separator + heading + definition > total) return fail(LookupResult::ReadError);
    if (separator > 0) {
      memcpy(out + pos, ENTRY_SEPARATOR, separator);
      pos += separator;
    }
    pos += writeHeading(out + pos, wordBuf, html);
    if (definition > 0) {
      LookupResult r = LookupResult::ReadError;
      if (!readEntryInto(location, definition, out + pos, &r)) return fail(r);
      if (inlineTypes) {
        bool entryHtml = false;
        definition = decodeInlineEntry(out + pos, definition, location.size > definition, entryHtml);
        if (definition == 0) {
          pos = entryStart;  // no text under its heading: nothing to show of it
          continue;
        }
      }
      pos += definition;
    }
  }
  if (pos == 0) return fail(LookupResult::NotFound);
  // Entries that came out smaller than in pass 1 leave the tail of the buffer unwritten.
  definitionOut.resize(pos);
  if (outResult) *outResult = LookupResult::Found;
  return true;
}

bool Dictionary::readResolved(const DictEntries& entries, std::string& definitionOut, LookupResult* outResult) {
  if (entries.hasSeveral()) {
    DictPrefixMatch match;
    match.count = 1;
    static_cast<DictEntries&>(match.hits[0]) = entries;
    LookupResult result = LookupResult::ReadError;
    if (readPrefixDefinitions(match, definitionOut, &result)) {
      if (outResult) *outResult = result;
      return true;
    }
    if (result != LookupResult::LowMemory) {
      if (outResult) *outResult = result;
      return false;
    }
  }
  // Propagates the precise failure reason from readDefinition (decompression /
  // low memory / read error) so the caller can name it.
  if (readDefinition(entries.location, definitionOut, outResult)) {
    if (outResult) *outResult = LookupResult::Found;
    return true;
  }
  return false;
}

bool Dictionary::lookup(const char* word, std::string& definitionOut, std::string& matchedHeadwordOut,
                        LookupResult* outResult) {
  DictEntries entries;
  if (!resolve(word, entries, matchedHeadwordOut, outResult)) return false;
  return readResolved(entries, definitionOut, outResult);
}

const char* Dictionary::resultName(const LookupResult result) {
  switch (result) {
    case LookupResult::Found:
      return "found";
    case LookupResult::NotFound:
      return "not_found";
    case LookupResult::LowMemory:
      return "low_memory";
    case LookupResult::Decompress:
      return "decompress_error";
    case LookupResult::ReadError:
      return "read_error";
  }
  return "?";
}

void Dictionary::logLookup(const char* dictionaryName, const char* word, const char* outcome, const char* headword) {
  LOG_INF("DICT", "Lookup dict=%s word=\"%s\": %s%s%s", dictionaryName, word, outcome, headword ? " headword=" : "",
          headword ? headword : "");
}
