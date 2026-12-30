#include "HostedFonts.h"

#include <HalStorage.h>
#include <Logging.h>

#include "FontInstaller.h"
#include "HttpDownloader.h"

namespace hosted_fonts {
namespace {

constexpr char kManifestPath[] = "/fonts_manifest.tmp";

}  // namespace

Result forEachFamily(const char* const logTag, const FontManifestReader::FamilyVisitor& visitor, std::string& baseUrl) {
  baseUrl.clear();
  // The manifest goes however this ends.
  struct Cleanup {
    ~Cleanup() { Storage.remove(kManifestPath); }
  } cleanup;
  if (HttpDownloader::downloadToFile(FONT_MANIFEST_URL, kManifestPath, nullptr, "", "",
                                     HttpDownloader::TlsPolicy::Verified) != HttpDownloader::OK) {
    LOG_ERR(logTag, "Failed to fetch the font manifest from %s", FONT_MANIFEST_URL);
    return Result::NotDownloaded;
  }
  HalFile file;
  if (!Storage.openFileForRead(logTag, kManifestPath, file)) {
    LOG_ERR(logTag, "Failed to open the font manifest");
    return Result::CardError;
  }
  FontManifestReader reader(logTag, FontInstaller::isValidFamilyName, FontInstaller::isValidFontFileName,
                            /*takesPacks=*/true);
  const FontManifestStatus status = reader.forEachFamily(file, visitor, baseUrl);
  file.close();  // before it is removed
  switch (status) {
    case FontManifestStatus::Ok:
      return Result::Ok;
    case FontManifestStatus::Invalid:
      LOG_ERR(logTag, "Font manifest: %s", reader.failure());
      return Result::NotAManifest;
    case FontManifestStatus::UnsupportedVersion:
      LOG_ERR(logTag, "Font manifest: unsupported version %d", reader.version());
      return Result::UnsupportedVersion;
    case FontManifestStatus::OutOfMemory:
      LOG_ERR(logTag, "Font manifest: %s", reader.failure());
      return Result::LowMemory;
  }
  return Result::NotAManifest;
}

}  // namespace hosted_fonts
