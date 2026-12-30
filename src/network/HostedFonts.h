#pragma once

#include <cstdint>
#include <string>

#include "util/FontManifestReader.h"

// The families this fork hosts, as FONT_MANIFEST_URL lists them: for the Font Manager, Check for updates and the web
// font API, each of which says in its own words what went wrong.
namespace hosted_fonts {

// The list while it is in use (FontCatalogFile). One screen or one web request has it at a time.
constexpr char kCatalogPath[] = "/fonts_families.bin";

enum class Result : uint8_t {
  Ok,
  NotDownloaded,
  CardError,
  NotAManifest,
  UnsupportedVersion,
  LowMemory,
};

// Downloads the manifest over a TLS session of its own, verified, since its checksums are what protects the files. The
// session is closed before the manifest is read and its families handed to `visitor` one at a time
// (FontManifestReader::forEachFamily()). `baseUrl` is what their file names follow. The reason for any other result is
// logged under `logTag`; after LowMemory, NotAManifest and CardError `visitor` may have been called.
Result forEachFamily(const char* logTag, const FontManifestReader::FamilyVisitor& visitor, std::string& baseUrl);

}  // namespace hosted_fonts
