#pragma once

#include <SdCardFontRegistry.h>

#include <cstddef>
#include <cstdint>

#include "util/FontCatalog.h"

/// Shared utility for font installation (device download + browser upload).
/// Handles directory creation, file validation, deletion, and registry refresh.
class FontInstaller {
 public:
  enum class Error {
    OK,
    INVALID_FAMILY_NAME,
    INVALID_FILE,
    SD_WRITE_ERROR,
    MAX_FAMILIES_REACHED,
  };

  explicit FontInstaller(SdCardFontRegistry& registry);

  // Must fit CrossPointSettings::sdFontFamilyName[32] including NUL.
  static constexpr size_t MAX_FAMILY_NAME_LEN = 31;

  /// Validate a family name: alphanumeric + hyphen + underscore only, no path traversal.
  static bool isValidFamilyName(const char* name);

  /// Validate a font file name as it appears in a manifest entry: non-empty, length-bounded,
  /// no absolute paths, no backslashes, no traversal components. Slashes are allowed for
  /// "<family>/<file>"-style entries.
  static bool isValidFontFileName(const char* name);

  /// Puts back the family `familyName` (a CJK UI pack too) that an update set aside, when a power cut left it there
  /// alone. For whoever looks for its folder without reading the font list, which does this itself. True when it went
  /// back.
  static bool recoverFamily(const char* familyName);

  /// Ensure /.crosspoint/fonts/<family>/ directory exists, after recoverFamily(): a folder made beside the one set
  /// aside would pass for the complete new family. False when that one could not be put back.
  bool ensureFamilyDir(const char* familyName);

  /// Validate a downloaded font file on disk by its kind (FontDownloadRules::kindOf and headOk): a .cpfont's magic, a
  /// .ttf's TrueType outlines, an .otf's CFF outlines. A file of another kind fails.
  bool validateFontFile(const char* path);

  /// Whether the card has room for a download of `bytes` (FontDownloadRules::fits); `freeBytes`, when given, gets
  /// what is free. Scans the FAT once per 20 s (SDCardManager caches it), so ask once per download, not per file.
  static bool hasRoomFor(uint64_t bytes, uint64_t* freeBytes = nullptr);

  /// Compute CRC32 of a file (esp_rom_crc32_le accumulator, matches
  /// zlib.crc32 used by scripts/generate-font-manifest.py), reading it 1 KB at a time. Returns false if
  /// the file cannot be opened or read to its end. Mirrors the upstream PR #1904 approach so
  /// our manifests stay binary-compatible.
  static bool computeFileCrc32(const char* path, uint32_t& outCrc);

  /// Build the full SD path for a font file.
  /// Writes "/.crosspoint/fonts/<family>/<filename>" to outBuf.
  static void buildFontPath(const char* family, const char* filename, char* outBuf, size_t outBufSize);

  /// Build the staging-dir path "<FONTS_DIR>/<family>__staging".
  static void buildStagingDirPath(const char* family, char* outBuf, size_t outBufSize);
  /// Build the backup-dir path "<FONTS_DIR>/<family>__backup".
  static void buildBackupDirPath(const char* family, char* outBuf, size_t outBufSize);

  /// Delete a family directory and all .cpfont files in it.
  /// If the deleted family is the active reader font, clears the setting.
  Error deleteFamily(const char* familyName);

  /// Re-run registry discovery to pick up new/removed fonts.
  void refreshRegistry();

  /// The registry names the family, or would if the card gave it all the names
  /// (SdCardFontRegistry::mayLackNames()).
  bool isFamilyInstalled(const char* familyName) const;

  /// The family is on the card: the registry lists it, or its folder is there. An outline family the glyph store
  /// cannot hold is installed but not listed; the Font Manager must not offer it again. `outline`: a TrueType or
  /// OpenType family is meant, and a .cpfont family of that name in one of CrossPoint's folders is not it: CrossPoint
  /// names its .cpfont families of the Indic scripts as ours are named, and only ours shape them.
  bool isFamilyOnCard(const char* familyName, bool outline) const;

  /// The family of `families` is on the card: a font family as isFamilyOnCard() says, a pack when the reader finds
  /// each of its files: a hyphenation pack's in /.crosspoint/hyphenation/ or CrossInk's /.crossink/hyphenation/
  /// (HyphenationPacks::packOnCard()), a UI language pack's in /.crosspoint/lang/.
  bool isOnCard(const FontCatalog& families, size_t family) const;

  /// Where a file of the pack `family` lives: "/.crosspoint/hyphenation/<file name>" for a hyphenation pack,
  /// "/.crosspoint/lang/<file name>" for a UI language pack (I18n::PACK_DIR).
  static void buildPackPath(const FontCatalog& families, size_t family, const char* localName, char* outBuf,
                            size_t outBufSize);

  /// Moves the downloaded files of the pack `family` from `stagingDir` into its folder, each replacing the file there,
  /// then removes `stagingDir` and tells HyphenationPacks of a hyphenation pack. False when a file could not be moved:
  /// the file it would have replaced is put back. A UI language pack is read at the next start (the Font Manager
  /// restarts on exit).
  static bool installStagedPack(const FontCatalog& families, size_t family, const char* stagingDir);

  /// Puts the downloaded family in `stagingDir` in the place of the installed `family`, which waits as
  /// buildBackupDirPath() until then. False leaves the installed family, and `stagingDir` for the caller.
  static bool installStagedFamily(const char* family, const char* stagingDir);

  /// Deletes the files of the pack `family` and tells HyphenationPacks of a hyphenation pack.
  static Error deletePack(const FontCatalog& families, size_t family);

  /// Whether downloading `family` of `families` would update what the card holds: counts its files that are there as
  /// the manifest lists them, there but changed, or missing, and asks FontDownloadRules::isUpdate. A pack's file at the
  /// manifest's size has changed when its CRC is not the manifest's; a font's file goes by its size alone.
  static bool hasUpdate(const FontCatalog& families, size_t family);

  /// Whether the folder of `family` holds none of the manifest's files (not at their size, not at another): a family
  /// of the reader's own under a hosted name. Asked of an installed family; installing over it replaces its files.
  static bool holdsOwnFiles(const FontCatalog& families, size_t family);

  /// Sets the installed and update flags of `family` as the card holds it. On the card, listed or not: a family too
  /// large for the glyph store is installed, and is not offered again.
  void markOnCard(FontCatalog& families, size_t family) const;

  /// An outline family just installed that the registry will not list: the glyph store cannot hold it. Read from its
  /// folder, so it needs no refreshRegistry() before it.
  bool installedButNotListed(const FontCatalog& families, size_t family) const;

 private:
  struct FileCounts {
    size_t same = 0;     // on the card at the manifest's size (a pack's also with its CRC, when the manifest gives one)
    size_t changed = 0;  // on the card at another size, or a pack's at its size with another CRC
    size_t absent = 0;   // missing
  };
  static FileCounts countFiles(const FontCatalog& families, size_t family);

  SdCardFontRegistry& registry_;
};
