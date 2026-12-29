#include "SdCardFontRegistry.h"

#include <FolderReplace.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>
#include <Memory.h>
#include <ttf/TtfFamily.h>

#include <algorithm>
#include <bitset>
#include <cstring>

#include "CjkUiPacks.h"

// --- SdCardFontFamilyInfo helpers ---

const SdCardFontFileInfo* SdCardFontFamilyInfo::findFile(uint8_t size, uint8_t style) const {
  for (const auto& f : files) {
    if (f.pointSize == size && f.style == style) return &f;
  }
  return nullptr;
}

uint32_t SdCardFontFamilyInfo::filesKey() const {
  uint32_t key = glyphstore::fnv1a(name.c_str(), name.size() + 1);
  for (const auto& f : files) key = glyphstore::fnv1a(f.path.c_str(), f.path.size() + 1, key);
  return key;
}

bool SdCardFontFamilyInfo::hasSize(uint8_t size) const {
  for (const auto& f : files) {
    if (f.pointSize == size) return true;
  }
  return false;
}

std::vector<uint8_t> SdCardFontFamilyInfo::availableSizes() const {
  std::vector<uint8_t> sizes;
  if (ttf()) return sizes;  // drawn at any size, from one file per style
  for (const auto& f : files) {
    bool found = false;
    for (uint8_t s : sizes) {
      if (s == f.pointSize) {
        found = true;
        break;
      }
    }
    if (!found) sizes.push_back(f.pointSize);
  }
  std::sort(sizes.begin(), sizes.end());
  return sizes;
}

const SdCardFontFileInfo* SdCardFontFamilyInfo::pickClosestSize(uint8_t targetPtSize) const {
  if (ttf()) return nullptr;
  const SdCardFontFileInfo* selected = nullptr;
  int bestDiff = INT32_MAX;
  for (const auto& f : files) {
    int diff = std::abs(static_cast<int>(f.pointSize) - static_cast<int>(targetPtSize));
    // Strict < ensures the first scan wins on ties; then tie-break by smaller
    // pointSize to make the choice independent of filesystem enumeration order.
    if (diff < bestDiff || (diff == bestDiff && selected && f.pointSize < selected->pointSize)) {
      bestDiff = diff;
      selected = &f;
    }
  }
  return selected;
}

// --- SdCardFontRegistry ---

bool SdCardFontRegistry::parseFilename(const char* filename, uint8_t& size, uint8_t& style) {
  // V4 naming: <name>_<size>.cpfont (e.g. Bookerly-SD_14.cpfont)
  // Use an ends-with check rather than strstr() so that in-progress downloads
  // like "Foo_14.cpfont.tmp" or backups like "Foo_14.cpfont~" aren't accepted.
  static constexpr char kExt[] = ".cpfont";
  static constexpr size_t kExtLen = sizeof(kExt) - 1;
  const size_t nameLen = strlen(filename);
  if (nameLen <= kExtLen) return false;
  if (strcmp(filename + nameLen - kExtLen, kExt) != 0) return false;
  const char* ext = filename + nameLen - kExtLen;

  size_t baseLen = ext - filename;
  if (baseLen == 0 || baseLen > 127) return false;

  char base[128];
  memcpy(base, filename, baseLen);
  base[baseLen] = '\0';

  char* lastUnderscore = strrchr(base, '_');
  if (!lastUnderscore || lastUnderscore == base) return false;

  const char* sizeStr = lastUnderscore + 1;
  char* endPtr;
  long sizeVal = strtol(sizeStr, &endPtr, 10);
  if (endPtr == sizeStr || *endPtr != '\0' || sizeVal < 1 || sizeVal > 255) return false;
  size = static_cast<uint8_t>(sizeVal);
  style = 0;
  return true;
}

// One .ttf or .otf file of a family folder: its style and weight come from its head and OS/2 tables, a style bit they
// leave out from its name (ttf::fileNameStyle). False when the card gave an error, and the file may be a font.
static bool offerOutlineFile(const char* const dirPath, const char* const name, const uint32_t bytes,
                             ttf::StyleCandidates& candidates) {
  const std::string path = std::string(dirPath) + "/" + name;
  HalFile file;
  if (!Storage.openFileForRead("SDREG", path.c_str(), file)) return false;
  // The probe says the same of a file that is no font and of one it could not read.
  struct Watched {
    ttf::FileSource file;
    bool readFailed;
  } watched{ttf::fileSource(file, bytes), false};
  ttf::FileProbe probe = ttf::probeFile({bytes,
                                         [](void* ctx, const uint32_t offset, void* dst, const uint32_t len) {
                                           Watched& watched = *static_cast<Watched*>(ctx);
                                           const bool read = watched.file.read(watched.file.ctx, offset, dst, len);
                                           if (!read) watched.readFailed = true;
                                           return read;
                                         },
                                         &watched});
  if (probe.style < 0) {
    LOG_DBG("SDREG", "%s: %s", watched.readFailed ? "Not read" : "Not an outline font the reader draws", path.c_str());
    return !watched.readFailed;
  }
  // A style bit the file's tables leave out, its name may give: an Italic that declares itself regular would
  // otherwise tie with the Regular and, sorting first, serve as the body text's face.
  const int named = probe.style | ttf::fileNameStyle(name);
  if (named != probe.style) {
    LOG_DBG("SDREG", "Style %d of %s from its name (its tables say %d)", named, path.c_str(), probe.style);
    probe.style = named;
  }
  candidates.offer(name, bytes, probe);
  return true;
}

// A directory of .ttf and .otf files: the file of each style nearest the regular or bold weight serves it
// (ttf::assignStyles; without a regular file, its nearest style serves as the regular). Only a directory with a file
// the engine draws becomes a family.
void SdCardFontRegistry::addTtfFiles(const char* dirPath, const ttf::StyleCandidates& candidates,
                                     SdCardFontFamilyInfo& family) const {
  const ttf::StyleCandidates::File* chosen[4];
  if (!candidates.assign(chosen)) {
    LOG_DBG("SDREG", "No outline-font style the engine draws in %s", dirPath);
    return;
  }
  uint32_t fileBytes[4];
  uint32_t sdBytes[4];
  uint8_t styleCount = 0;
  for (const auto* const file : chosen) {
    if (file == nullptr) continue;
    // Flash mode copies the file and writes a shaping font's CPac behind it: the block, not the file, is what must fit.
    fileBytes[styleCount] = file->probe.flashBytes;
    sdBytes[styleCount++] = file->probe.sdBytes;
  }
  if (ttfFits_ && !ttfFits_(fileBytes, sdBytes, styleCount)) {
    LOG_INF("SDREG", "TTF family in %s does not fit the flash area, or there is none; not listed", dirPath);
    return;
  }
  for (uint8_t style = 0; style < 4; ++style) {
    if (chosen[style] == nullptr) continue;
    SdCardFontFileInfo info;
    info.path = std::string(dirPath) + "/" + chosen[style]->name;
    info.pointSize = 0;
    info.style = style;
    info.fileBytes = chosen[style]->bytes;
    family.files.push_back(std::move(info));
  }
}

namespace {

// Calls `visit(ctx, name, bytes)` for each file of the folder `dirPath` that discovery reads: no folder, no hidden file
// ('.') or macOS resource fork ('_'). A function, not a template: one walk in flash for every caller. False when the
// folder did not open or the card gave an error before its end.
bool forEachFontFile(const char* dirPath, void (*visit)(void* ctx, const char* name, uint32_t bytes), void* ctx) {
  FsFile dir = Storage.open(dirPath);
  if (!dir || !dir.isDirectory()) return false;
  char nameBuffer[128];
  while (true) {
    FsFile entry = dir.openNextFile();
    if (!entry) break;
    if (entry.isDirectory()) {
      entry.close();
      continue;
    }
    entry.getName(nameBuffer, sizeof(nameBuffer));
    const auto entryBytes = static_cast<uint32_t>(entry.fileSize());
    entry.close();
    if (nameBuffer[0] == '.' || nameBuffer[0] == '_') continue;
    visit(ctx, nameBuffer, entryBytes);
  }
  const bool whole = !dir.listingCut();
  dir.close();
  return whole;
}

}  // namespace

bool SdCardFontRegistry::scanDirectory(const char* dirPath, SdCardFontFamilyInfo& family) const {
  struct Scan {
    const char* dirPath;
    SdCardFontFamilyInfo& family;
    std::unique_ptr<ttf::StyleCandidates> outlines;  // from the first .ttf or .otf file on
    bool outlinesRead;                               // every one of them, or there was no need
  } scan{dirPath, family, nullptr, true};
  const bool listed = forEachFontFile(
      dirPath,
      [](void* ctx, const char* name, const uint32_t entryBytes) {
        Scan& scan = *static_cast<Scan*>(ctx);
        uint8_t size, style;
        if (!parseFilename(name, size, style)) {
          // Outline files beside a .cpfont are not read: the folder is a .cpfont family.
          if (!ttf::isOutlineFontFileName(name) || !scan.family.files.empty()) return;
          if (!scan.outlines) scan.outlines = makeUniqueNoThrow<ttf::StyleCandidates>();
          if (!scan.outlines || !offerOutlineFile(scan.dirPath, name, entryBytes, *scan.outlines)) {
            scan.outlinesRead = false;
          }
          return;
        }
        // A size is served by the first file that has it, whatever other names the folder holds.
        if (scan.family.findFile(size, style) != nullptr) return;

        SdCardFontFileInfo info;
        info.path = std::string(scan.dirPath) + "/" + name;
        info.pointSize = size;
        info.style = style;
        info.fileBytes = entryBytes;
        scan.family.files.push_back(std::move(info));
      },
      &scan);
  // A .cpfont family, whatever its outline files are.
  if (!family.files.empty()) return listed;
  if (scan.outlines) addTtfFiles(dirPath, *scan.outlines, family);
  return listed && scan.outlinesRead;
}

SdCardFontRegistry::FolderFonts SdCardFontRegistry::folderFonts(const char* dirPath) {
  FolderFonts held;
  forEachFontFile(
      dirPath,
      [](void* ctx, const char* name, uint32_t) {
        FolderFonts& held = *static_cast<FolderFonts*>(ctx);
        uint8_t size, style;
        if (parseFilename(name, size, style)) {
          held.cpfont = true;
        } else if (ttf::isOutlineFontFileName(name)) {
          held.outline = true;
        }
      },
      &held);
  return held;
}

bool SdCardFontRegistry::drawsOutlineFile(const char* path) {
  HalFile file;
  if (!Storage.openFileForRead("SDREG", path, file)) return false;
  const ttf::FileProbe probe = ttf::probeFile(ttf::fileSource(file, static_cast<uint32_t>(file.fileSize())));
  file.close();
  return probe.style >= 0;
}

namespace {

bool endsWith(const char* name, const char* suffix) {
  const size_t length = strlen(name);
  const size_t suffixLength = strlen(suffix);
  return length > suffixLength && strcmp(name + length - suffixLength, suffix) == 0;
}

// Whether the folder `name` in a fonts root is read as a family.
bool readsAsFamilyFolder(const char* name) {
  // Hidden and system folders (macOS ._*, .Trashes, ...).
  if (name[0] == '\0' || name[0] == '.' || name[0] == '_') return false;
  // The CJK UI packs draw the interface's CJK (src/CjkUiPack.cpp): no reading fonts.
  if (cjk_ui_pack::isFamily(name)) return false;
  // In-flight install and rollback folders (Bookerly__staging, Bookerly__backup, ...) may hold valid-looking .cpfont
  // files during a resumable download, but must not be offered as families.
  return !endsWith(name, "__staging") && !endsWith(name, SdCardFontRegistry::BACKUP_SUFFIX);
}

enum class Walk : uint8_t {
  Whole,    // every folder, or there is no such root
  Stopped,  // by the visitor
  Unread,   // the card gave an error, or there was no heap: folders may be missing
};

// Calls `visit(ctx, name)` for each folder of the root `rootPath` read as a family, until it returns false.
// A missing root is logged by the read of the list only: a book's lookups would log it at every open. `metAside` is set
// when one of the folders passed over is a family that an update set aside.
Walk forEachFolderIn(const char* rootPath, bool (*visit)(void* ctx, const char* name), void* ctx,
                     const bool logMissing = false, bool* metAside = nullptr) {
  FsFile root = Storage.open(rootPath);
  if (!root) {
    if (Storage.lookUp(rootPath) != HalStorage::Found::No) {
      LOG_ERR("SDREG", "Fonts directory could not be read: %s", rootPath);
      return Walk::Unread;
    }
    if (logMissing) {
      LOG_DBG("SDREG", "Fonts directory not found: %s", rootPath);
    }
    return Walk::Whole;
  }
  if (!root.isDirectory()) {
    LOG_ERR("SDREG", "Fonts path is not a directory: %s", rootPath);
    root.close();
    return Walk::Whole;
  }
  char nameBuffer[128];
  bool more = true;
  while (more) {
    FsFile entry = root.openNextFile();
    if (!entry) break;
    const bool isDirectory = entry.isDirectory();
    if (isDirectory) entry.getName(nameBuffer, sizeof(nameBuffer));
    entry.close();
    if (!isDirectory) continue;
    if (readsAsFamilyFolder(nameBuffer)) {
      more = visit(ctx, nameBuffer);
    } else if (metAside && endsWith(nameBuffer, SdCardFontRegistry::BACKUP_SUFFIX)) {
      *metAside = true;
    }
  }
  const bool cut = more && root.listingCut();
  root.close();
  if (cut) LOG_ERR("SDREG", "Fonts directory read in part: %s", rootPath);
  return cut ? Walk::Unread : more ? Walk::Whole : Walk::Stopped;
}

}  // namespace

size_t SdCardFontRegistry::Names::placeOf(const char* const name) const {
  const auto place = std::lower_bound(starts.begin(), starts.end(), name, [this](const uint16_t start, const char* n) {
    return strcmp(text.c_str() + (start & ~kOutline), n) < 0;
  });
  return static_cast<size_t>(place - starts.begin());
}

bool SdCardFontRegistry::Names::holds(const char* const name) const {
  const size_t place = placeOf(name);
  return place < starts.size() && strcmp(at(place), name) == 0;
}

bool SdCardFontRegistry::Names::takes(const char* const name) const {
  return starts.size() < limit || (!starts.empty() && strcmp(name, at(starts.size() - 1)) < 0);
}

void SdCardFontRegistry::Names::removeLast() {
  const uint16_t gone = starts.back() & ~kOutline;
  const auto length = static_cast<uint16_t>(strlen(text.c_str() + gone) + 1);
  starts.pop_back();
  text.erase(gone, length);
  for (uint16_t& start : starts) {
    if ((start & ~kOutline) > gone) start = static_cast<uint16_t>(start - length);
  }
}

bool SdCardFontRegistry::Names::insert(const char* const name, const bool outline) {
  const size_t length = strlen(name) + 1;
  bool allKept = true;
  // At the limit, or where the heap has no room, the last names give way: what is kept is always the first of them.
  while (starts.size() >= limit || !heapReserveFor(text, length) || !heapReserveFor(starts, 1)) {
    allKept = false;
    limit = std::min(limit, starts.size());
    if (!takes(name)) return false;
    removeLast();
  }
  const auto place = static_cast<std::ptrdiff_t>(placeOf(name));
  const auto start = static_cast<uint16_t>(text.size());
  text.append(name, length);
  starts.insert(starts.begin() + place, static_cast<uint16_t>(start | (outline ? kOutline : 0)));
  return allKept;
}

// What the list leaves free. On the X3 the font picker had ~31 KB free with 23 families listed (2026-10-07), and a
// preview is made in the lent framebuffer.
static constexpr size_t kListHeapFloor = 16 * 1024;

// One read of the fonts roots.
struct SdCardFontRegistry::Reading {
  const SdCardFontRegistry& registry;
  bool keep;     // the records are wanted
  Names* names;  // where the names go; null: they are known
  bool leavesOut = false;
  bool cut = false;  // the card or the heap kept a family from being read
  size_t recordLimit = MAX_SD_FAMILIES;
  const char* rootPath = nullptr;
};

// The folder `name` of the root being read: as a family into the names and the list, or passed over unread when neither
// takes it.
void SdCardFontRegistry::readFamily(Reading& reading, const char* const name) const {
  const auto place =
      std::lower_bound(families_.begin(), families_.end(), name,
                       [](const SdCardFontFamilyInfo& f, const char* n) { return f.name.compare(n) < 0; });
  // Primary wins: a family an earlier root holds is not read again.
  if ((place != families_.end() && place->name == name) || (reading.names && reading.names->holds(name))) {
    LOG_DBG("SDREG", "Skipping duplicate family %s in %s (primary wins)", name, reading.rootPath);
    return;
  }
  const std::string dirPath = std::string(reading.rootPath) + "/" + name;
  const bool named = reading.names && reading.names->takes(name);
  const bool recorded = reading.keep && (families_.size() < reading.recordLimit || place != families_.end());
  if (!named && !recorded) {
    if (reading.names && !reading.leavesOut) {
      const FolderFonts held = folderFonts(dirPath.c_str());
      reading.leavesOut = held.cpfont || held.outline;
    }
    return;
  }
  SdCardFontFamilyInfo family;
  family.name = name;
  if (!scanDirectory(dirPath.c_str(), family)) {
    LOG_ERR("SDREG", "Family %s could not be read", dirPath.c_str());
    reading.cut = true;
    return;
  }
  if (family.files.empty()) return;
  LOG_DBG("SDREG", "Found %s family: %s (%d files) in %s", family.ttf() ? "TTF" : ".cpfont", name,
          static_cast<int>(family.files.size()), reading.rootPath);
  if (named && !reading.names->insert(name, family.ttf())) reading.leavesOut = true;
  if (recorded) addRecord(reading, std::move(family));
}

// Into the list at its place in the alphabet. Where the heap gets low the list has reached its length: a family that
// comes before its last one takes that one's room, so it stays the start of the names.
void SdCardFontRegistry::addRecord(Reading& reading, SdCardFontFamilyInfo&& family) const {
  if (!heapHasFree(kListHeapFloor) || !heapReserveFor(families_, 1)) {
    if (families_.size() < reading.recordLimit) {
      LOG_INF("SDREG", "Family list ends at %u families, %u bytes free", static_cast<unsigned>(families_.size()),
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
    }
    // Records differ in size: with half the floor gone, more than one makes room.
    while (!heapHasFree(kListHeapFloor / 2) && families_.size() > 1) families_.pop_back();
    reading.recordLimit = std::min(reading.recordLimit, families_.size());
  }
  if (families_.size() >= reading.recordLimit) {
    if (families_.empty() || !(family.name < families_.back().name)) return;
    families_.pop_back();
  }
  const auto place =
      std::lower_bound(families_.begin(), families_.end(), family,
                       [](const SdCardFontFamilyInfo& a, const SdCardFontFamilyInfo& b) { return a.name < b.name; });
  families_.insert(place, std::move(family));
}

void SdCardFontRegistry::readList(const bool keep, const bool rename) const {
  listed_.store(false, std::memory_order_release);
  std::vector<SdCardFontFamilyInfo>().swap(families_);
  Names names;
  const bool wantNames = rename || !named_.load(std::memory_order_relaxed);
  Reading reading{*this, keep, wantNames ? &names : nullptr};
  // True when it met a family that an update set aside.
  const auto readRoot = [&reading](const char* const rootPath) {
    reading.rootPath = rootPath;
    bool metAside = false;
    const Walk walk = forEachFolderIn(
        rootPath,
        [](void* ctx, const char* name) {
          auto& reading = *static_cast<Reading*>(ctx);
          reading.registry.readFamily(reading, name);
          return true;
        },
        &reading, /*logMissing=*/true, &metAside);
    if (walk == Walk::Unread) reading.cut = true;
    return metAside;
  };

  // Primary first so it wins on family-name conflicts; the upstream roots are
  // read-only fallbacks — installers/deleters always target only the primary.
  for (uint8_t r = 0; r < rootCount_; ++r) {
    if (!readRoot(roots_[r]) || r != 0) continue;
    // A power cut stopped an update: its family goes back, or, with the new one in place, goes. Then all is read anew.
    FolderReplace::recoverAll(roots_[r], BACKUP_SUFFIX);
    families_.clear();
    names = {};
    reading.leavesOut = false;
    reading.cut = false;
    reading.recordLimit = MAX_SD_FAMILIES;
    readRoot(roots_[r]);
  }

  // Kept otherwise: a name() handed out stays valid across a read on first use. Written in place, into the room
  // reserveNames() took at boot. More names than that holds go over in the blocks they were read into: a copy would
  // take a second one, which nobody asked the heap for.
  if (wantNames) {
    if (names.text.size() <= names_.text.capacity() && names.starts.size() <= names_.starts.capacity()) {
      names_.text.assign(names.text);
      names_.starts.assign(names.starts.begin(), names.starts.end());
    } else {
      names_.text.swap(names.text);
      names_.starts.swap(names.starts);
    }
    leavesOut_ = reading.leavesOut;
    namesCut_ = reading.cut;
    named_.store(true, std::memory_order_release);
  }

  LOG_DBG("SDREG", "Discovery complete: %d families%s%s", static_cast<int>(names_.starts.size()),
          leavesOut_ ? ", more on the card" : "", keep ? "" : ", names kept");
  if (keep) listed_.store(true, std::memory_order_release);
}

bool SdCardFontRegistry::discover() {
  const std::lock_guard<std::mutex> guard(mutex_);
  readList(/*keep=*/false, /*rename=*/true);
  generation_.fetch_add(1, std::memory_order_acq_rel);
  return !names_.starts.empty();
}

void SdCardFontRegistry::ensureListed() const {
  if (listed()) return;
  const std::lock_guard<std::mutex> guard(mutex_);
  if (!listed()) readList(/*keep=*/true, /*rename=*/false);
}

void SdCardFontRegistry::readNames() const {
  const std::lock_guard<std::mutex> guard(mutex_);
  if (!named_.load(std::memory_order_relaxed)) readList(/*keep=*/listed(), /*rename=*/true);
}

void SdCardFontRegistry::release() {
  const std::lock_guard<std::mutex> guard(mutex_);
  if (namesCut_) named_.store(false, std::memory_order_release);  // the next screen that asks reads them again
  if (!listed()) return;
  listed_.store(false, std::memory_order_release);
  std::vector<SdCardFontFamilyInfo>().swap(families_);  // shrink_to_fit() frees nothing under -fno-exceptions
  LOG_DBG("SDREG", "Family list released");
}

HalStorage::Found SdCardFontRegistry::findOnCard(const char* name, SdCardFontFamilyInfo& family) const {
  using Found = HalStorage::Found;
  family.name.clear();
  std::vector<SdCardFontFileInfo>().swap(family.files);
  if (!name || !readsAsFamilyFolder(name)) return Found::No;
  for (uint8_t r = 0; r < rootCount_; ++r) {
    // The root's own entry for the name, as the list reads it: an open by path would also take a folder whose name
    // differs in case, which the list, comparing names exactly, never offers.
    struct Find {
      const char* name;
      bool found;
    } find{name, false};
    const Walk walk = forEachFolderIn(
        roots_[r],
        [](void* ctx, const char* folder) {
          Find& find = *static_cast<Find*>(ctx);
          find.found = strcmp(folder, find.name) == 0;
          return !find.found;
        },
        &find);
    // Not the next root's family of that name either: this one's has precedence, and is another font.
    if (walk == Walk::Unread) return Found::Unknown;
    const std::string dir = std::string(roots_[r]) + "/" + name;
    if (!find.found && r == 0) find.found = FolderReplace::recover(dir.c_str(), (dir + BACKUP_SUFFIX).c_str());
    if (!find.found) continue;
    if (!scanDirectory(dir.c_str(), family)) {
      LOG_ERR("SDREG", "Family %s could not be read", dir.c_str());
      std::vector<SdCardFontFileInfo>().swap(family.files);  // a size or a style of it may be missing
      return Found::Unknown;
    }
    if (!family.files.empty()) {
      family.name = name;
      return Found::Yes;
    }
  }
  return Found::No;
}

void SdCardFontRegistry::forEachFamilyFolder(bool (*visit)(void* ctx, const char* name), void* ctx) const {
  for (uint8_t r = 0; r < rootCount_; ++r) {
    if (forEachFolderIn(roots_[r], visit, ctx) == Walk::Stopped) return;
  }
}

void SdCardFontRegistry::forEachFamily(void (*visit)(void* ctx, const SdCardFontFamilyInfo& family),
                                       void* const ctx) const {
  struct Walk {
    const SdCardFontRegistry& registry;
    void (*visit)(void* ctx, const SdCardFontFamilyInfo& family);
    void* ctx;
    const char* rootPath;
    std::bitset<MAX_SD_FAMILIES> visited;  // by name: the first root with the family has it
  } walk{*this, visit, ctx, nullptr, {}};
  for (uint8_t r = 0; r < rootCount_; ++r) {
    walk.rootPath = roots_[r];
    forEachFolderIn(
        roots_[r],
        [](void* walkCtx, const char* name) {
          Walk& walk = *static_cast<Walk*>(walkCtx);
          const int index = walk.registry.nameIndex(name);
          if (index < 0 || walk.visited[static_cast<size_t>(index)]) return true;
          SdCardFontFamilyInfo family;
          const std::string dirPath = std::string(walk.rootPath) + "/" + name;
          walk.registry.scanDirectory(dirPath.c_str(), family);
          if (family.files.empty()) return true;
          family.name = name;
          walk.visited.set(static_cast<size_t>(index));
          walk.visit(walk.ctx, family);
          return true;
        },
        &walk);
  }
}

const SdCardFontFamilyInfo* SdCardFontRegistry::findFamily(const std::string& name) const {
  for (const auto& f : getFamilies()) {
    if (f.name == name) return &f;
  }
  return nullptr;
}

int SdCardFontRegistry::nameIndex(const char* const name) const {
  if (!name) return -1;
  const uint8_t count = nameCount();
  for (uint8_t i = 0; i < count; ++i) {
    if (strcmp(nameAt(i), name) == 0) return i;
  }
  return -1;
}

uint8_t SdCardFontRegistry::outlineCount() const {
  ensureNamed();
  return static_cast<uint8_t>(std::count_if(names_.starts.begin(), names_.starts.end(),
                                            [](const uint16_t offset) { return (offset & kOutline) != 0; }));
}

const char* SdCardFontRegistry::outlineName(uint8_t i) const {
  const uint8_t count = nameCount();
  for (uint8_t n = 0; n < count; ++n) {
    if ((names_.starts[n] & kOutline) != 0 && i-- == 0) return nameAt(n);
  }
  return "";
}

int SdCardFontRegistry::outlineIndex(const char* const name) const {
  if (!name) return -1;
  int index = 0;
  const uint8_t count = nameCount();
  for (uint8_t n = 0; n < count; ++n) {
    if ((names_.starts[n] & kOutline) == 0) continue;
    if (strcmp(nameAt(n), name) == 0) return index;
    ++index;
  }
  return -1;
}

int SdCardFontRegistry::getFamilyIndex(const std::string& name) const {
  const auto& families = getFamilies();
  for (int i = 0; i < static_cast<int>(families.size()); i++) {
    if (families[i].name == name) return i;
  }
  return -1;
}
