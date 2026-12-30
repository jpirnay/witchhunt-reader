#pragma once

#include <HalStorage.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "FontFamilyNames.h"

namespace ttf {
class StyleCandidates;  // ttf/TtfFamily.h
}

struct SdCardFontFileInfo {
  std::string path;   // v4 on-disk naming: "/.crosspoint/fonts/<Family>/<Family>_<size>.cpfont"
                      // e.g. "/.crosspoint/fonts/NotoSansCJK/NotoSansCJK_14.cpfont"
  uint8_t pointSize;  // parsed from filename: 14; 0 for a TTF file, which serves every size
  uint8_t style;      // always 0 in v4 (all 4 styles bundled in one file);
                      // a TTF file's head.macStyle: EpdFontFamily::Style
  // Byte count, read from the directory entry during discovery. Free here and
  // it saves an open() everywhere a caller only needs to tell whether the file
  // changed -- the font preview cache keys on it.
  uint32_t fileBytes = 0;
};

struct SdCardFontFamilyInfo {
  std::string name;  // directory name, e.g. "NotoSansCJK"
  std::vector<SdCardFontFileInfo> files;
  // A TrueType or OpenType CFF family: one .ttf or .otf file per style, regular among them, every size drawn from
  // them on the device (TtfFont). A directory with any .cpfont file is a .cpfont family, whatever else it holds.
  // Derived, not stored: a TTF file is listed with pointSize 0, which no .cpfont name can give.
  bool ttf() const { return !files.empty() && files.front().pointSize == 0; }
  // Which family this is: FNV-1a over its name and its files' paths. A book's family is named as the book declares
  // it, so two books' families can share a name; their files, in each book's cache, tell them apart.
  uint32_t filesKey() const;

  const SdCardFontFileInfo* findFile(uint8_t size, uint8_t style = 0) const;
  bool hasSize(uint8_t size) const;
  std::vector<uint8_t> availableSizes() const;

  // Pick the file whose pointSize is closest to targetPtSize. On ties (equal
  // distance) prefers the smaller pointSize so behaviour is deterministic
  // across SD card layouts. Returns nullptr when files is empty, and for a TTF
  // family, which has no per-size files (callers that need one skip it).
  const SdCardFontFileInfo* pickClosestSize(uint8_t targetPtSize) const;
};

// The font families of the card, however many: somebody copies a whole collection. Every read goes through the folders
// one family at a time, and all it keeps are the names in alphabetical order (name(), what the menus and settings
// offer), a page of them in memory and the rest on the card (FontFamilyNames). A family with its files is read when it
// is asked for, by its name (findOnCard()), and belongs to the caller. A list of them took ~0.5 KB a family of the X3's
// heap.
class SdCardFontRegistry {
 public:
  // Primary (writable) location. All installs/downloads/deletes target this root.
  static constexpr const char* FONTS_DIR = "/.crosspoint/fonts";
  // "<family>__backup" in FONTS_DIR: the installed family while an update takes its place (FontInstaller). After a
  // power cut in between it is the only copy, and a read of the names or of that family puts it back.
  static constexpr const char* BACKUP_SUFFIX = "__backup";
  // Read-only fallback roots for upstream crosspoint-reader compatibility.
  // Upstream uses "/.fonts" (preferred, hidden) and "/fonts" (visible). Both are
  // scanned after the primary; primary wins on family-name conflicts.
  static constexpr const char* FONTS_DIR_UPSTREAM_HIDDEN = "/.fonts";
  static constexpr const char* FONTS_DIR_UPSTREAM_VISIBLE = "/fonts";
  static constexpr const char* const kRoots[] = {FONTS_DIR, FONTS_DIR_UPSTREAM_HIDDEN, FONTS_DIR_UPSTREAM_VISIBLE};
  // The names that no longer fit in memory (FontFamilyNames).
  static constexpr const char* NAMES_FILE = "/.crosspoint/font_names.bin";

  // Reads its families from `roots`, in that order: the card's three by default, a folder of their own in host tests.
  explicit SdCardFontRegistry(const char* const* roots = kRoots, uint8_t rootCount = 3,
                              const char* namesFile = NAMES_FILE)
      : roots_(roots), rootCount_(rootCount), names_(namesFile) {}
  SdCardFontRegistry(const SdCardFontRegistry&) = delete;
  SdCardFontRegistry& operator=(const SdCardFontRegistry&) = delete;

  // Reads the names again, as after an install. True if the card holds any family.
  bool discover();
  // At an activity change, under the render lock with no other task at the names: those of a read the card cut short
  // are read again when they are next asked for.
  void forgetCutNames();
  // Rises at each discover(), the read an install or a removal asks for: a family read from the card before a rise may
  // be out of date. The read on first use leaves it.
  uint32_t generation() const { return generation_.load(std::memory_order_acquire); }
  // The family `name` with its files, read from its folder alone: the first root with a family of that name, by the
  // rules the names are read by. No when there is none of that name. Unknown when a card error, or too little heap,
  // kept that from being told, twice in a row: taking it for No drew books in a built-in font until a restart.
  // `family` is emptied in both cases.
  HalStorage::Found findOnCard(const char* name, SdCardFontFamilyInfo& family) const;
  // Calls `visit(ctx, name)` for each folder read as a family, until it returns false, and reads no file: a folder
  // that holds no font the reader draws is visited too. A name more than one root holds comes once per root.
  void forEachFamilyFolder(bool (*visit)(void* ctx, const char* name), void* ctx) const;
  // Family `i` (name()) with its files, read from the folder it was named from: findOnCard() asks every root for its
  // name first. False past the end, and when the folder gives no font now.
  bool readFamily(uint16_t i, SdCardFontFamilyInfo& family) const;
  // Calls `visit(ctx, family)` for each named family (name()) with its files, one read and held at a time, in the order
  // of the names: for an answer written as it is read.
  void forEachFamily(void (*visit)(void* ctx, const SdCardFontFamilyInfo& family), void* ctx) const;

  // Asked at discovery whether a TTF family with these styles can be installed, from their file sizes and their
  // SD-mode blocks' (ttf::FileProbe::sdBytes); one that cannot is not listed, since picking it would only fall back to
  // a built-in font. Unset (host tests): every family is listed.
  using TtfFits = bool (*)(const uint32_t* fileBytes, const uint32_t* sdBytes, uint8_t count);
  void setTtfFits(const TtfFits fits) { ttfFits_ = fits; }

  // One family directory outside the fonts roots (a book's embedded fonts, see BookFonts), read as discover()
  // reads one; `family.name` is left to the caller. False when it holds no family the reader can draw.
  bool scanFamily(const char* dirPath, SdCardFontFamilyInfo& family) const {
    family.files.clear();
    scanDirectory(dirPath, family);
    return !family.files.empty();
  }

  // What the family folder `dirPath` holds as discovery reads it: a .cpfont font (`cpfont`), a .ttf or .otf file
  // (`outline`). The web upload asks before a file joins it (FontDownloadRules::joinsFolder()).
  struct FolderFonts {
    bool cpfont = false;
    bool outline = false;
  };
  static FolderFonts folderFonts(const char* dirPath);

  // Whether the .ttf or .otf file at `path` is one discovery lists: ttf::probeFile() reads it as a font the engine
  // draws. The web upload asks before an uploaded file replaces one.
  static bool drawsOutlineFile(const char* path);

  // The families' names, sorted, read from the card when first asked for and kept until discover(): the settings rows,
  // the reader menu and the reader bars count and label their font options by them alone. A page of them is held, about
  // 40; a name past it costs a read of the card, 512 B.
  uint16_t nameCount() const;
  // Family `i`'s name, "" past the end or when the card did not give it (mayLackNames()).
  std::string name(uint16_t i) const;
  // The index of the family called `name`, -1 when there is none.
  int nameIndex(const char* name) const;
  // The card took no file for the names (it is full, or gives errors), so that they end with the first page of them: a
  // list of them says so. A family chosen before is still found by its name (findOnCard()).
  bool leavesOut() const;
  // The card may hold families that have no name here: leavesOut(), or it gave an error while they or the page asked
  // for were read. After an error the names serve until forgetCutNames(), at the next screen, and are then read again.
  bool mayLackNames() const;
  // Family `i` is a TrueType or OpenType one (SdCardFontFamilyInfo::ttf()): told without reading it.
  bool outline(uint16_t i) const;
  // The TrueType and OpenType families among them, in the same order, for a list that
  // offers only those: how many, the name of the `i`th, "" past the end, and the index of `name` or -1.
  uint16_t outlineCount() const;
  std::string outlineName(uint16_t i) const;
  int outlineIndex(const char* name) const;

 private:
  const char* const* roots_;
  uint8_t rootCount_;
  std::atomic<uint32_t> generation_{0};
  // The names, from the loop or the render task: a lookup can bring in another page of them.
  mutable std::mutex mutex_;
  // Read on first use, so mutable: the names are what the card holds, whoever asks first.
  mutable FontFamilyNames names_;
  mutable bool named_ = false;
  mutable bool namesCut_ = false;  // names_ come from a read the card or the heap cut short

  // With mutex_ held, all three.
  FontFamilyNames& names() const {
    if (!named_) readNames();
    return names_;
  }
  void readNames() const;
  bool addNames(bool withFile) const;  // false when the card did not take their file
  struct Reading;
  bool addFamily(Reading& reading, const char* name) const;
  HalStorage::Found readFromCard(const char* name, SdCardFontFamilyInfo& family) const;
  static bool parseFilename(const char* filename, uint8_t& size, uint8_t& style);
  // False when the folder or a file in it could not be read: `family` may lack files then.
  bool scanDirectory(const char* dirPath, SdCardFontFamilyInfo& family) const;
  void addTtfFiles(const char* dirPath, const ttf::StyleCandidates& candidates, SdCardFontFamilyInfo& family) const;
  TtfFits ttfFits_ = nullptr;
};
