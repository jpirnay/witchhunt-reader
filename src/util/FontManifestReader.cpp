#include "FontManifestReader.h"

#include <FontManifestParser.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>

#include "FontDownloadRules.h"

// The reader's working state, on the heap while forEachFamily() runs and freed on return: the parser (its
// 512-byte token buffer, the base URL and one file name), the two passes' builders, the open family's
// name and first bad file name, which wait for the family to close, and the read block (one SD sector
// per read). About 1.9 KB plus the format fields, too much for the stack.
struct FontManifestReader::Work {
  explicit Work(const FontManifestCallbacks& callbacks) : parser(callbacks) {}

  FontManifestParser parser;
  // Pass 1 counts what the families that pass their checks hold, all of them; pass 2 builds one after the other in
  // `one`, for which `largest` has room, and counts what it hands over, which must come to the same.
  // FontManifestReader::builder points at the builder of the pass that runs.
  FontCatalog::Builder counter;
  FontCatalog::Size counted;  // up to the open family
  FontCatalog::Size largest;
  FontCatalog one;
  FontCatalog::Builder filler;
  FontCatalog::Size built;
  // Pass 2: why no more families are handed over.
  bool outOfMemory = false;
  bool changed = false;
  char familyName[FAMILY_NAME_BUF_SIZE] = {};
  size_t familyNameLen = 0;
  bool familyNameOverflow = false;
  bool badFile = false;
  char badFileName[FontManifestParser::FILE_NAME_BUF_SIZE] = {};
  // The family's format (Unknown for one this reader does not know), its name for the log, and a bit per FileKind of
  // the files it names: the format may follow the files, so the two are compared when the family closes.
  FontDownloadRules::FileKind format = FontDownloadRules::FileKind::Cpfont;
  char formatName[16] = {};
  uint8_t fileKinds = 0;
  char block[512] = {};
};

namespace {

// Copies what fits, NUL-terminated, and returns how much that was.
size_t copyBounded(char* dst, const size_t dstSize, const char* src, const size_t srcLen) {
  const size_t n = srcLen < dstSize - 1 ? srcLen : dstSize - 1;
  memcpy(dst, src, n);
  dst[n] = '\0';
  return n;
}

}  // namespace

FontManifestCallbacks FontManifestReader::parserCallbacks(FontManifestReader* reader) {
  FontManifestCallbacks callbacks{};
  callbacks.ctx = reader;
  callbacks.onFamilyBegin = [](void* ctx) { static_cast<FontManifestReader*>(ctx)->familyBegin(); };
  callbacks.onFamilyName = [](void* ctx, const char* v, size_t n) {
    static_cast<FontManifestReader*>(ctx)->familyName(v, n);
  };
  callbacks.onFamilyDescription = [](void* ctx, const char* v, size_t n) {
    static_cast<FontManifestReader*>(ctx)->familyDescription(v, n);
  };
  callbacks.onFile = [](void* ctx, const FontManifestFile& f) { static_cast<FontManifestReader*>(ctx)->fileEntry(f); };
  callbacks.onFamilyEnd = [](void* ctx) { static_cast<FontManifestReader*>(ctx)->familyEnd(); };
  callbacks.onFamilyFormat = [](void* ctx, const char* v, size_t n) {
    static_cast<FontManifestReader*>(ctx)->familyFormat(v, n);
  };
  callbacks.onFamilyInDownloadAll = [](void* ctx, const bool v) {
    static_cast<FontManifestReader*>(ctx)->familyInDownloadAll(v);
  };
  return callbacks;
}

FontManifestStatus FontManifestReader::forEachFamily(HalFile& file, const FamilyVisitor& familyVisitor,
                                                     std::string& baseUrl) {
  baseUrl.clear();
  failureReason = nullptr;
  manifestVersion = 0;

  const auto state = makeUniqueNoThrow<Work>(parserCallbacks(this));
  if (!state) {
    LOG_ERR(logTag, "OOM: font manifest parser (%u bytes)", static_cast<unsigned>(sizeof(Work)));
    failureReason = "out of memory";
    return FontManifestStatus::OutOfMemory;
  }
  // work, builder and visitor point into this call's own state: nothing may hold them after it.
  struct Detach {
    FontManifestReader& reader;
    ~Detach() {
      reader.work = nullptr;
      reader.builder = nullptr;
      reader.visitor = nullptr;
    }
  } detach{*this};
  work = state.get();

  // Pass 1: is this a manifest we read, and how much does its largest family hold?
  builder = &work->counter;
  if (!feedFile(file)) return FontManifestStatus::Invalid;
  manifestVersion = work->parser.version();
  // v1 (legacy, no crc32), v2 (with crc32) and v3 (each family's format) are all read; the crc check is skipped per
  // file when the field is absent. See upstream PR #1904 and scripts/generate-font-manifest.py.
  if (manifestVersion < 1 || manifestVersion > 3) return FontManifestStatus::UnsupportedVersion;
  if (!FontCatalog::fits(work->largest)) {
    LOG_ERR(logTag, "Font family too large: %u files, %u string bytes", static_cast<unsigned>(work->largest.files),
            static_cast<unsigned>(work->largest.stringBytes));
    failureReason = "font family too large";
    return FontManifestStatus::OutOfMemory;
  }

  // Pass 2: the same events again, each family into a block of its own, handed over as it closes.
  visitor = &familyVisitor;
  builder = &work->filler;
  work->parser.reset();
  if (visitor->checked) visitor->checked(visitor->ctx, FontCatalog::blockBytesFor(work->largest));
  if (!feedFile(file)) return FontManifestStatus::Invalid;
  if (work->outOfMemory) {
    failureReason = "out of memory";
    return FontManifestStatus::OutOfMemory;
  }
  if (work->changed || !(work->built == work->counter.size())) {
    failureReason = "changed between passes";
    return FontManifestStatus::Invalid;
  }
  baseUrl = work->parser.baseUrl();
  return FontManifestStatus::Ok;
}

// The whole file, from its start. False, with the reason set, when it cannot be read or is not a
// complete manifest document.
bool FontManifestReader::feedFile(HalFile& file) {
  FontManifestParser& parser = work->parser;
  if (!file.seekSet(0)) return fail("read error");
  for (;;) {
    const int n = file.read(work->block, sizeof(work->block));
    if (n < 0) return fail("read error");
    if (n == 0) break;
    parser.feed(work->block, static_cast<size_t>(n));
  }
  if (parser.hasError()) return fail("not valid JSON");
  if (!parser.complete()) return fail("incomplete document");
  // A cut base URL would send every download to the wrong place.
  if (parser.baseUrlOverflow()) return fail("baseUrl too long");
  return true;
}

void FontManifestReader::familyBegin() {
  if (visitor) {
    // Without a block the family still runs through its checks; nothing is handed over any more.
    if (!work->outOfMemory && !work->one.allocate({1, work->largest.files, work->largest.stringBytes})) {
      LOG_ERR(logTag, "OOM: one font family (%u bytes)",
              static_cast<unsigned>(FontCatalog::blockBytesFor(work->largest)));
      work->outOfMemory = true;
    }
    work->filler = FontCatalog::Builder(work->one);
  } else {
    work->counted = work->counter.size();
  }
  builder->beginFamily();
  work->familyName[0] = '\0';
  work->familyNameLen = 0;
  work->familyNameOverflow = false;
  work->badFile = false;
  work->badFileName[0] = '\0';
  work->format = FontDownloadRules::FileKind::Cpfont;
  work->formatName[0] = '\0';
  work->fileKinds = 0;
}

// The last one given wins.
void FontManifestReader::familyName(const char* value, const size_t len) {
  work->familyNameLen = copyBounded(work->familyName, sizeof(work->familyName), value, len);
  work->familyNameOverflow = work->familyNameLen < len;
}

void FontManifestReader::familyDescription(const char* value, const size_t len) { builder->description(value, len); }

// The last one given wins; a family that gives none is a .cpfont family.
void FontManifestReader::familyFormat(const char* value, const size_t len) {
  copyBounded(work->formatName, sizeof(work->formatName), value, len);
  work->format = FontDownloadRules::kindOfFormat(value, len);
}

void FontManifestReader::familyInDownloadAll(const bool value) { builder->inDownloadAll(value); }

// Each file is checked as it comes, in both passes: the first must leave out what the second will leave out.
void FontManifestReader::fileEntry(const FontManifestFile& f) {
  // Past a bad file the family is left out whole; only the first is reported.
  if (work->badFile) return;
  if (f.nameOverflow || !fileNameOk(f.name)) {
    work->badFile = true;
    copyBounded(work->badFileName, sizeof(work->badFileName), f.name, f.nameLen);
    return;
  }
  work->fileKinds |= static_cast<uint8_t>(1u << static_cast<uint8_t>(FontDownloadRules::kindOf(f.name)));
  builder->addFile(f.name, f.nameLen, f.size, f.crc32, f.hasCrc32);
}

void FontManifestReader::familyEnd() {
  if (!keepOrDrop()) return;
  if (visitor) {
    familyBuilt();
  } else {
    familyCounted();
  }
}

// Pass 1: a family that passed its checks.
void FontManifestReader::familyCounted() {
  const FontCatalog::Size& all = work->counter.size();
  FontCatalog::Size& largest = work->largest;
  largest.families = 1;
  largest.files = std::max(largest.files, all.files - work->counted.files);
  largest.stringBytes = std::max(largest.stringBytes, all.stringBytes - work->counted.stringBytes);
}

// Pass 2: the family that passed its checks, handed over in the block it was built in.
void FontManifestReader::familyBuilt() {
  if (work->outOfMemory || work->changed) return;
  if (work->filler.overflowed()) {
    work->changed = true;
    return;
  }
  const FontCatalog::Size kept = work->filler.size();
  work->one.trim(kept);
  work->built.families += kept.families;
  work->built.files += kept.files;
  work->built.stringBytes += kept.stringBytes;
  if (visitor->family) visitor->family(visitor->ctx, work->one);
}

// The checks made as a family closes: true when it is kept.
bool FontManifestReader::keepOrDrop() {
  const Work& w = *work;
  if (w.familyNameOverflow || !familyNameOk(w.familyName)) {
    if (visitor) {
      LOG_ERR(logTag, "Manifest entry rejected, invalid family name: %s", w.familyName);
    }
    builder->dropFamily();
    return false;
  }
  if (w.badFile) {
    if (visitor) {
      LOG_ERR(logTag, "Manifest entry rejected, invalid file name in %s: %s", w.familyName, w.badFileName);
    }
    builder->dropFamily();
    return false;
  }
  const bool isPack =
      w.format == FontDownloadRules::FileKind::HyphenationPack || w.format == FontDownloadRules::FileKind::LanguagePack;
  if (w.format == FontDownloadRules::FileKind::Unknown || (isPack && !takesPacks)) {
    // A format newer than this reader: not an error, the family is for firmware that knows it.
    if (visitor) LOG_INF(logTag, "Manifest entry %s left out: format %s", w.familyName, w.formatName);
    builder->dropFamily();
    return false;
  }
  if (w.fileKinds & ~static_cast<uint8_t>(1u << static_cast<uint8_t>(w.format))) {
    if (visitor) {
      LOG_ERR(logTag, "Manifest entry rejected, a file of %s is not of its format %s", w.familyName, w.formatName);
    }
    builder->dropFamily();
    return false;
  }
  builder->outline(w.format == FontDownloadRules::FileKind::TrueType ||
                   w.format == FontDownloadRules::FileKind::OpenTypeCff);
  builder->hyphenation(w.format == FontDownloadRules::FileKind::HyphenationPack);
  builder->languagePack(w.format == FontDownloadRules::FileKind::LanguagePack);
  builder->keepFamily(w.familyName, w.familyNameLen);
  return true;
}
