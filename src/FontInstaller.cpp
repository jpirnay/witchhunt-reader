#include "FontInstaller.h"

#include <FileReplace.h>
#include <FolderReplace.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <esp_rom_crc.h>

#include <cctype>
#include <cstring>

#include "CrossPointSettings.h"
#include "HyphenationPacks.h"
#include "util/FontDownloadRules.h"

FontInstaller::FontInstaller(SdCardFontRegistry& registry) : registry_(registry) {}

bool FontInstaller::isValidFamilyName(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;

  const size_t nameLen = strlen(name);
  if (nameLen == 0 || nameLen > MAX_FAMILY_NAME_LEN) return false;

  if (strstr(name, "..") != nullptr) return false;
  if (strchr(name, '/') != nullptr) return false;
  if (strchr(name, '\\') != nullptr) return false;

  for (const char* p = name; *p != '\0'; ++p) {
    char c = *p;
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') {
      return false;
    }
  }
  return true;
}

bool FontInstaller::isValidFontFileName(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  // The SD-side path buffer is 128 bytes including the family prefix, so 60 leaves plenty of headroom.
  static constexpr size_t MAX_FONT_FILE_NAME_LEN = 60;
  const size_t nameLen = strlen(name);
  if (nameLen > MAX_FONT_FILE_NAME_LEN) return false;
  if (name[0] == '/') return false;
  if (strchr(name, '\\') != nullptr) return false;
  if (strstr(name, "..") != nullptr) return false;
  // Reject multiple slashes or trailing slash to limit directory depth
  int slashCount = 0;
  for (const char* p = name; *p; ++p) {
    if (*p == '/') {
      ++slashCount;
      if (slashCount > 1 || *(p + 1) == '\0' || *(p + 1) == '/') return false;
    }
  }
  return true;
}

bool FontInstaller::recoverFamily(const char* familyName) {
  char live[128];
  char backup[128];
  snprintf(live, sizeof(live), "%s/%s", SdCardFontRegistry::FONTS_DIR, familyName);
  buildBackupDirPath(familyName, backup, sizeof(backup));
  return FolderReplace::recover(live, backup);
}

bool FontInstaller::ensureFamilyDir(const char* familyName) {
  if (!isValidFamilyName(familyName)) {
    LOG_ERR("FONT", "Invalid family name: %s", familyName ? familyName : "<null>");
    return false;
  }

  const size_t baseLen = strlen(SdCardFontRegistry::FONTS_DIR);
  const size_t familyLen = strlen(familyName);
  const size_t neededLen = baseLen + 1 + familyLen + 1;  // "/" + NUL
  if (neededLen > 128) {
    LOG_ERR("FONT", "Family dir path too long: %s", familyName);
    return false;
  }

  if (!Storage.exists(SdCardFontRegistry::FONTS_DIR)) {
    if (!Storage.mkdir(SdCardFontRegistry::FONTS_DIR)) {
      LOG_ERR("FONT", "Failed to create fonts dir: %s", SdCardFontRegistry::FONTS_DIR);
      return false;
    }
  }

  char dirPath[128];
  snprintf(dirPath, sizeof(dirPath), "%s/%s", SdCardFontRegistry::FONTS_DIR, familyName);

  recoverFamily(familyName);
  if (!Storage.exists(dirPath)) {
    char backupPath[128];
    buildBackupDirPath(familyName, backupPath, sizeof(backupPath));
    if (Storage.lookUp(backupPath) != HalStorage::Found::No) {
      LOG_ERR("FONT", "Not making %s: the family set aside could not be put back", dirPath);
      return false;
    }
    if (!Storage.mkdir(dirPath)) {
      LOG_ERR("FONT", "Failed to create family dir: %s", dirPath);
      return false;
    }
  }
  return true;
}

bool FontInstaller::validateFontFile(const char* path) {
  const FontDownloadRules::FileKind kind = FontDownloadRules::kindOf(path);
  if (kind == FontDownloadRules::FileKind::Unknown) {
    LOG_ERR("FONT", "Not a font file the reader installs: %s", path);
    return false;
  }
  FsFile file;
  if (!Storage.openFileForRead("FONT", path, file)) {
    LOG_ERR("FONT", "Cannot open for validation: %s", path);
    return false;
  }

  uint8_t head[FontDownloadRules::kHeadBytes];
  // Signed: a failed read (-1) as a size_t passed the size check and left `head` uninitialised.
  const int bytesRead = file.read(head, sizeof head);
  file.close();

  if (bytesRead < static_cast<int>(sizeof head)) {
    LOG_ERR("FONT", "File too small or unreadable: %s (%d bytes)", path, bytesRead);
    return false;
  }

  if (!FontDownloadRules::headOk(kind, head, sizeof head)) {
    const char* kindName = kind == FontDownloadRules::FileKind::Cpfont            ? ".cpfont"
                           : kind == FontDownloadRules::FileKind::TrueType        ? "TrueType"
                           : kind == FontDownloadRules::FileKind::OpenTypeCff     ? "OpenType CFF"
                           : kind == FontDownloadRules::FileKind::HyphenationPack ? "hyphenation pack"
                                                                                  : "language pack";
    LOG_ERR("FONT", "Not a %s file: %s", kindName, path);
    return false;
  }

  return true;
}

bool FontInstaller::hasRoomFor(const uint64_t bytes, uint64_t* freeBytes) {
  const uint64_t available = Storage.sdFreeBytes();
  if (freeBytes) *freeBytes = available;
  const bool fits = FontDownloadRules::fits(available, bytes);
  if (!fits) {
    LOG_ERR("FONT", "No room for %llu B on the card: %llu B free", static_cast<unsigned long long>(bytes),
            static_cast<unsigned long long>(available));
  }
  return fits;
}

void FontInstaller::buildFontPath(const char* family, const char* filename, char* outBuf, size_t outBufSize) {
  snprintf(outBuf, outBufSize, "%s/%s/%s", SdCardFontRegistry::FONTS_DIR, family, filename);
}

void FontInstaller::buildStagingDirPath(const char* family, char* outBuf, size_t outBufSize) {
  snprintf(outBuf, outBufSize, "%s/%s__staging", SdCardFontRegistry::FONTS_DIR, family);
}

void FontInstaller::buildBackupDirPath(const char* family, char* outBuf, size_t outBufSize) {
  snprintf(outBuf, outBufSize, "%s/%s%s", SdCardFontRegistry::FONTS_DIR, family, SdCardFontRegistry::BACKUP_SUFFIX);
}

bool FontInstaller::computeFileCrc32(const char* path, uint32_t& outCrc) {
  FsFile f;
  if (!Storage.openFileForRead("FONT", path, f)) {
    return false;
  }
  // 1 KB a read, eight times fewer card reads than the 128 bytes it took before: German's hyphenation pack (206 KB) is
  // 202 of them. On the stack, not the heap: every caller (the Font Manager, the web font API) runs on the loop task,
  // whose stack is 16 KB, and nothing below this call but the card read takes more of it.
  uint8_t buf[1024];
  uint32_t crc = 0;
  while (f.available()) {
    const int n = f.read(buf, sizeof buf);
    if (n <= 0) {
      // available() said there was more: a card error, not the end. What was read has a CRC too, one that calls a good
      // file damaged.
      LOG_ERR("FONT", "Reading %s for its CRC failed at %u", path, static_cast<unsigned>(f.position()));
      return false;
    }
    crc = esp_rom_crc32_le(crc, buf, static_cast<uint32_t>(n));
  }
  f.close();
  outCrc = crc;
  return true;
}

FontInstaller::Error FontInstaller::deleteFamily(const char* familyName) {
  if (!isValidFamilyName(familyName)) {
    return Error::INVALID_FAMILY_NAME;
  }

  const size_t baseLen = strlen(SdCardFontRegistry::FONTS_DIR);
  const size_t familyLen = strlen(familyName);
  if (baseLen + 1 + familyLen + 1 > 128) {
    LOG_ERR("FONT", "Family dir path too long: %s", familyName);
    return Error::INVALID_FAMILY_NAME;
  }

  char dirPath[128];
  snprintf(dirPath, sizeof(dirPath), "%s/%s", SdCardFontRegistry::FONTS_DIR, familyName);

  // First what its last update could not clear away: the next read of the list would bring the family back from it.
  char backupPath[128];
  buildBackupDirPath(familyName, backupPath, sizeof(backupPath));
  if (Storage.exists(backupPath) && !Storage.removeDir(backupPath)) {
    LOG_ERR("FONT", "Failed to remove %s", backupPath);
    return Error::SD_WRITE_ERROR;
  }

  if (!Storage.exists(dirPath)) {
    LOG_DBG("FONT", "Family dir does not exist: %s", dirPath);
    return Error::OK;
  }

  if (!Storage.removeDir(dirPath)) {
    LOG_ERR("FONT", "Failed to remove family dir: %s", dirPath);
    return Error::SD_WRITE_ERROR;
  }

  bool chosen = false;
  for (char* const name : {SETTINGS.sdFontFamilyName, SETTINGS.backupFontFamilyName}) {
    if (strcmp(name, familyName) != 0) continue;
    name[0] = '\0';
    chosen = true;
  }
  if (chosen) {
    SETTINGS.saveToFile();
    LOG_DBG("FONT", "Cleared active SD font (deleted family: %s)", familyName);
  }

  return Error::OK;
}

void FontInstaller::refreshRegistry() { registry_.discover(); }

bool FontInstaller::isFamilyInstalled(const char* familyName) const {
  if (registry_.nameIndex(familyName) >= 0) return true;
  SdCardFontFamilyInfo family;
  return registry_.mayLackNames() && registry_.findOnCard(familyName, family) == HalStorage::Found::Yes;
}

bool FontInstaller::isFamilyOnCard(const char* familyName, const bool outline) const {
  const int index = registry_.nameIndex(familyName);
  if (index >= 0 && (!outline || registry_.outline(static_cast<uint16_t>(index)))) return true;
  if (!isValidFamilyName(familyName)) return false;
  char dirPath[128];
  snprintf(dirPath, sizeof(dirPath), "%s/%s", SdCardFontRegistry::FONTS_DIR, familyName);
  return Storage.exists(dirPath);
}

bool FontInstaller::isOnCard(const FontCatalog& families, const size_t family) const {
  if (!families.pack(family)) return isFamilyOnCard(families.name(family), families.outline(family));
  if (families.fileCount(family) == 0) return false;
  for (size_t j = 0; j < families.fileCount(family); j++) {
    // Where the reader finds a language's hyphenation pack: our folder or CrossInk's. Any other file is looked for
    // where the install puts it.
    const char* localName = families.fileLocalName(family, j);
    char code[3];
    if (families.hyphenation(family) && HyphenationPacks::codeOfPackFile(localName, code)) {
      if (!HyphenationPacks::packOnCard(code)) return false;
      continue;
    }
    char path[128];
    buildPackPath(families, family, localName, path, sizeof(path));
    if (!Storage.exists(path)) return false;
  }
  return true;
}

namespace {

const char* packDir(const FontCatalog& families, const size_t family) {
  return families.languagePack(family) ? I18n::PACK_DIR : HyphenationPacks::DIR;
}

}  // namespace

void FontInstaller::buildPackPath(const FontCatalog& families, const size_t family, const char* localName, char* outBuf,
                                  const size_t outBufSize) {
  snprintf(outBuf, outBufSize, "%s/%s", packDir(families, family), localName);
}

namespace {

// Tells HyphenationPacks that the pack files of `family` were installed, or removed. A UI language pack is read at
// the next start.
void tellPacks(const FontCatalog& families, const size_t family, const bool installed) {
  if (!families.hyphenation(family)) return;
  for (size_t j = 0; j < families.fileCount(family); j++) {
    char code[3];
    if (!HyphenationPacks::codeOfPackFile(families.fileLocalName(family, j), code)) continue;
    if (installed) {
      HyphenationPacks::packInstalled(code);
    } else {
      HyphenationPacks::packRemoved(code);
    }
  }
}

}  // namespace

bool FontInstaller::installStagedPack(const FontCatalog& families, const size_t family, const char* stagingDir) {
  const char* dir = packDir(families, family);
  if (!Storage.exists(dir) && !Storage.mkdir(dir)) {
    LOG_ERR("FONT", "Failed to create %s", dir);
    return false;
  }
  for (size_t j = 0; j < families.fileCount(family); j++) {
    const char* localName = families.fileLocalName(family, j);
    char staged[128];
    char live[128];
    snprintf(staged, sizeof(staged), "%s/%s", stagingDir, localName);
    buildPackPath(families, family, localName, live, sizeof(live));
    if (!FileReplace::replaceOwn(staged, live)) {
      LOG_ERR("FONT", "Failed to move %s into place", staged);
      return false;
    }
  }
  Storage.removeDir(stagingDir);
  tellPacks(families, family, true);
  return true;
}

bool FontInstaller::installStagedFamily(const char* family, const char* stagingDir) {
  char live[128];
  char backup[128];
  snprintf(live, sizeof(live), "%s/%s", SdCardFontRegistry::FONTS_DIR, family);
  buildBackupDirPath(family, backup, sizeof(backup));
  return FolderReplace::replace(stagingDir, live, backup);
}

FontInstaller::Error FontInstaller::deletePack(const FontCatalog& families, const size_t family) {
  Error result = Error::OK;
  for (size_t j = 0; j < families.fileCount(family); j++) {
    char path[128];
    buildPackPath(families, family, families.fileLocalName(family, j), path, sizeof(path));
    if (Storage.exists(path) && !Storage.remove(path)) {
      LOG_ERR("FONT", "Failed to remove %s", path);
      result = Error::SD_WRITE_ERROR;
    }
  }
  tellPacks(families, family, false);
  return result;
}

FontInstaller::FileCounts FontInstaller::countFiles(const FontCatalog& families, const size_t family) {
  FileCounts counts;
  const char* familyName = families.name(family);
  const bool pack = families.pack(family);
  for (size_t j = 0; j < families.fileCount(family); j++) {
    char path[128];
    if (pack) {
      buildPackPath(families, family, families.fileLocalName(family, j), path, sizeof(path));
    } else {
      buildFontPath(familyName, families.fileLocalName(family, j), path, sizeof(path));
    }
    FsFile f;
    if (!Storage.openFileForRead("FONT", path, f)) {
      ++counts.absent;
      continue;
    }
    const size_t actual = f.fileSize();
    f.close();
    const uint32_t listed = families.fileSize(family, j);
    if (actual != listed) {
      if (pack) {
        LOG_DBG("FONT", "%s: %u B, the manifest lists %u B", path, unsigned(actual), unsigned(listed));
      }
      ++counts.changed;
      continue;
    }
    // At the manifest's size a pack's file is read for its CRC too, when the manifest gives one: a pack rebuilt at the
    // same size is an update all the same. Packs are small (German's hyphenation, the largest, is 206 KB). A font's
    // file goes by its size alone: a family runs to megabytes, and its files would be read whole each time the Font
    // Manager or the web font API loads the list. A pack's file that cannot be read counts as changed: downloading it
    // again is what helps.
    if (pack && families.fileHasCrc32(family, j)) {
      uint32_t crc = 0;
      const uint32_t listedCrc = families.fileCrc32(family, j);
      if (!computeFileCrc32(path, crc) || crc != listedCrc) {
        LOG_DBG("FONT", "%s: CRC %08x, the manifest lists %08x", path, unsigned(crc), unsigned(listedCrc));
        ++counts.changed;
        continue;
      }
    }
    ++counts.same;
  }
  return counts;
}

bool FontInstaller::hasUpdate(const FontCatalog& families, const size_t family) {
  const FileCounts counts = countFiles(families, family);
  return FontDownloadRules::isUpdate(counts.same, counts.changed, counts.absent);
}

bool FontInstaller::holdsOwnFiles(const FontCatalog& families, const size_t family) {
  if (families.fileCount(family) == 0) return false;
  const FileCounts counts = countFiles(families, family);
  return counts.same == 0 && counts.changed == 0;
}

void FontInstaller::markOnCard(FontCatalog& families, const size_t family) const {
  const bool installed = isOnCard(families, family);
  families.setInstalled(family, installed);
  families.setHasUpdate(family, installed && hasUpdate(families, family));
}

bool FontInstaller::installedButNotListed(const FontCatalog& families, const size_t family) const {
  if (!families.outline(family)) return false;
  SdCardFontFamilyInfo info;
  return registry_.findOnCard(families.name(family), info) == HalStorage::Found::No;
}
